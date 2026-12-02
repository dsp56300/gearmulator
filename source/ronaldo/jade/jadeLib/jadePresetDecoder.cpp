#include "jadePresetDecoder.h"

#include "jadeSysex.h"

#include <algorithm>

namespace jadeLib
{
	namespace
	{
		struct BankInfo
		{
			uint32_t base;					// ROM offset of record 0
			uint32_t stride;				// bytes per record
			const ExtractRule* table;
		};

		// Firmware ROM layout (normalized / byte-swapped image; validated against
		// the firmware's own RQ1 output). Internal patches = dense §1B bank; the
		// preset/perf pools are bit-packed.
		const BankInfo g_patchBanks[static_cast<int>(PresetBank::Count)] =
		{
			{0x17A20, 0x1E6, g_internalPatchTable},	// Internal patches (dense)
			{0x706B1, 0x17B, g_presetPatchTable},	// Preset A patches
			{0x780D1, 0x17B, g_presetPatchTable},	// Preset B patches
			{0x106B1, 0x17B, g_presetPatchTable},	// Demo patches (§1A pool)
		};

		const BankInfo g_perfBanks[static_cast<int>(PresetBank::Count)] =
		{
			{0x5DC3E, 0x6B, g_presetPerfTable},		// Internal performances
			{0x70000, 0x6B, g_presetPerfTable},		// Preset A performances
			{0x77A20, 0x6B, g_presetPerfTable},		// Preset B performances
			{0x10000, 0x6B, g_presetPerfTable},		// Demo performances (§1A pool)
		};

		// Emit a temp-area DT1 dump for a decoded record, split on the firmware's
		// sub-block bases so the device applies it as the live sound.
		synthLib::SysexBuffer emitDump(uint32_t _area, const uint8_t* _rec, const uint32_t* _offs, const uint32_t* _lens, uint32_t _n)
		{
			const uint32_t base = sysex::makeAddress(static_cast<uint8_t>(_area), 0, 0, 0);
			synthLib::SysexBuffer dump;
			for (uint32_t i = 0; i < _n; ++i)
			{
				const auto dt1 = sysex::buildDT1(base + _offs[i], _rec + _offs[i], _lens[i]);
				dump.insert(dump.end(), dt1.begin(), dt1.end());
			}
			return dump;
		}
	}

	void decodeRecord(const uint8_t* _src, const ExtractRule* _table, uint8_t* _out, const uint32_t _size)
	{
		for (uint32_t p = 0; p < _size; ++p)
		{
			const ExtractRule& r = _table[p];

			if (r.srcOffset == ComputedRule)
			{
				_out[p] = 0;
				continue;
			}

			auto v = static_cast<uint8_t>(_src[r.srcOffset] + r.bias);
			if (r.mask)
			{
				v &= r.mask;
				v = static_cast<uint8_t>(v >> r.shift);
			}

			// 14-bit field: this rule supplies the high bits, the next one the
			// low byte (raw). Both public bytes are written here and the loop
			// skips the second rule.
			if (r.pair && p + 1 < _size && _table[p + 1].srcOffset != ComputedRule)
			{
				const uint8_t low = _src[_table[p + 1].srcOffset];
				_out[p]     = static_cast<uint8_t>((v << 1) | (low >> 7));
				_out[p + 1] = static_cast<uint8_t>(low & 0x7f);
				++p;
				continue;
			}

			_out[p] = v;
		}
	}

	synthLib::SysexBuffer decodePresetPatch(const std::vector<uint8_t>& _rom, const PresetBank _bank, const uint32_t _index)
	{
		if (_bank >= PresetBank::Count || _index >= PresetPatchesPerBank)
			return {};
		const BankInfo& b = g_patchBanks[static_cast<int>(_bank)];
		const uint32_t recOff = b.base + _index * b.stride;
		if (static_cast<size_t>(recOff) + b.stride > _rom.size())
			return {};

		uint8_t pub[sysex::PatchSize];
		decodeRecord(_rom.data() + recOff, b.table, pub, sysex::PatchSize);

		// The byte before a compressed preset holds the layer mask in the high nibble and the active tone in the low nibble.
		// The dense Internal bank stores both fields inside the record.
		if (b.table == g_presetPatchTable && recOff >= 1)
		{
			const uint8_t la = _rom[recOff - 1];
			pub[0x18] = la >> 4;
			pub[0x19] = la & 0x0F;
		}

		static const uint32_t offs[5] = {0x00, 0x76, 0xD2, 0x12E, 0x18A};
		static const uint32_t lens[5] = {0x76, 0x5C, 0x5C, 0x5C, 0x5C};
		return emitDump(sysex::AreaTempPatch, pub, offs, lens, 5);
	}

	namespace
	{
		// Where the firmware's rhythm loader finds each setup. The addresses are
		// the ones it indexes itself (page 5, word bases at 0x6F3C / page bytes
		// at 0x6F68); banks 0/1/4/7 of that table point at battery SRAM and the
		// card, so only the four ROM-resident ones are exposed here.
		const uint32_t g_rhythmBankOffsets[static_cast<int>(RhythmBank::Count)] =
		{
			0x05E2EE,	// Internal, what a factory reset installs
			0x076570,	// Preset A
			0x07DF90,	// Preset B
			0x016570,	// Demo
		};
	}

	void decodeRhythmRecord(const uint8_t* _packed, uint8_t* _out)
	{
		decodeRecord(_packed, g_rhythmCommonTable, _out, RhythmCommonSize);

		for (uint32_t k = 0; k < RhythmKeyCount; ++k)
		{
			// The firmware unpacks each key into its own 105-byte SRAM slot and
			// the public form is a permutation of that slot, so decode into a
			// scratch block and scatter it.
			uint8_t sram[RhythmKeySramSize];
			decodeRecord(_packed + RhythmPackedCommon + RhythmPackedKeySize * k,
				g_rhythmKeyTable, sram, RhythmKeySramSize);

			uint8_t* key = _out + RhythmCommonSize + RhythmKeyPublicSize * k;
			for (uint32_t j = 0; j < RhythmKeyPublicSize; ++j)
			{
				const auto s = g_rhythmKeyPerm[j];
				key[j] = s == RhythmKeyNoSource ? 0 : sram[s];
			}
		}
	}

	synthLib::SysexBuffer decodePresetRhythm(const std::vector<uint8_t>& _rom, const RhythmBank _bank)
	{
		if (_bank >= RhythmBank::Count)
			return {};

		const auto off = g_rhythmBankOffsets[static_cast<int>(_bank)];
		constexpr uint32_t packedSize = RhythmPackedCommon + RhythmPackedKeySize * RhythmKeyCount;
		if (static_cast<size_t>(off) + packedSize > _rom.size())
			return {};

		std::vector<uint8_t> pub(sysex::RhythmSize);
		decodeRhythmRecord(_rom.data() + off, pub.data());

		// 6.5 KiB does not fit one DT1, so chunk it the way the firmware answers
		// an RQ1 (sysex::MaxDumpChunk per message).
		const uint32_t base = sysex::makeAddress(sysex::AreaTempRhythm, 0, 0, 0);
		synthLib::SysexBuffer dump;
		for (uint32_t o = 0; o < sysex::RhythmSize; o += sysex::MaxDumpChunk)
		{
			const auto len = std::min(sysex::MaxDumpChunk, sysex::RhythmSize - o);
			const auto dt1 = sysex::buildDT1(base + o, pub.data() + o, len);
			dump.insert(dump.end(), dt1.begin(), dt1.end());
		}
		return dump;
	}

	synthLib::SysexBuffer decodePresetPerformance(const std::vector<uint8_t>& _rom, const PresetBank _bank, const uint32_t _index)
	{
		if (_bank >= PresetBank::Count || _index >= PresetPerfsPerBank)
			return {};
		const BankInfo& b = g_perfBanks[static_cast<int>(_bank)];
		const uint32_t recOff = b.base + _index * b.stride;
		if (static_cast<size_t>(recOff) + b.stride > _rom.size())
			return {};

		uint8_t pub[sysex::PerfSize];
		decodeRecord(_rom.data() + recOff, b.table, pub, sysex::PerfSize);

		// Performance: common (0x30) + eight 0x0C part blocks.
		uint32_t offs[9], lens[9];
		offs[0] = 0; lens[0] = 0x30;
		for (uint32_t i = 0; i < 8; ++i) { offs[1 + i] = 0x30 + i * 0x0C; lens[1 + i] = 0x0C; }
		return emitDump(sysex::AreaTempPerf, pub, offs, lens, 9);
	}
}
