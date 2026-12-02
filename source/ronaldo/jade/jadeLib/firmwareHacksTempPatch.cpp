#include "firmwareHacks.h"

#include "jadePresetDecoder.h"
#include "jadeSysex.h"

// Firmware v1.05 stores the 118-byte common block at 0xCD90 and four 92-byte tones at 0xCE06.
// Each tone uses the same permutation. Every stored byte maps directly to one 7-bit SysEx value,
// including the name. A set high bit indicates an invalid snapshot.
namespace jadeLib::fw
{
	namespace
	{
		// Public common byte i is stored at TempPatchSramBase + g_commonPerm[i].
		constexpr uint8_t g_commonPerm[TempPatchCommonSize] =
		{
			0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
			0x10, 0x11, 0x12, 0x25, 0x13, 0x14, 0x15, 0x16, 0x26, 0x27, 0x21, 0x22, 0x23, 0x24, 0x1e, 0x1f,
			0x20, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
			0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3f, 0x40,
			0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f, 0x50,
			0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f, 0x60,
			0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f, 0x70,
			0x71, 0x72, 0x73, 0x74, 0x75, 0x3e,
		};

		// Public tone byte j (of any of the 4 tones) is stored at
		// TempPatchToneSramBase + tone*TempPatchToneSize + g_tonePerm[j].
		constexpr uint8_t g_tonePerm[TempPatchToneSize] =
		{
			0x00, 0x01, 0x02, 0x03, 0x04, 0x5b, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0e, 0x0f, 0x10,
			0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x20, 0x21, 0x22,
			0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x33, 0x34,
			0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x49, 0x4a, 0x40, 0x3d, 0x3e, 0x3f, 0x41, 0x42,
			0x0c, 0x1e, 0x31, 0x46, 0x43, 0x44, 0x45, 0x47, 0x48, 0x0d, 0x1f, 0x32, 0x4b, 0x4c, 0x4d, 0x4e,
			0x4f, 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a,
		};
	}

	uint16_t tempPatchSramOffset(const uint32_t _publicIndex)
	{
		if (_publicIndex < TempPatchCommonSize)
			return static_cast<uint16_t>(TempPatchSramBase + g_commonPerm[_publicIndex]);

		const uint32_t t = _publicIndex - TempPatchCommonSize;
		const uint32_t tone = t / TempPatchToneSize;
		const uint32_t j    = t % TempPatchToneSize;
		return static_cast<uint16_t>(TempPatchToneSramBase + tone * TempPatchToneSize + g_tonePerm[j]);
	}

	int32_t tempPatchPublicIndex(const uint16_t _sramOffset)
	{
		if (_sramOffset < TempPatchSramBase || _sramOffset >= TempPatchSramBase + TempPatchSize)
			return -1;
		for (uint32_t i = 0; i < TempPatchSize; ++i)
			if (tempPatchSramOffset(i) == _sramOffset)
				return static_cast<int32_t>(i);
		return -1;
	}

	bool readTempPatch(const std::vector<uint8_t>& _sram, std::vector<uint8_t>& _out)
	{
		if (_sram.size() < TempPatchSramBase + TempPatchSize)
			return false;

		// Validity gate: a firmware-written record is always 7-bit clean (see
		// the header comment); any set bit 7 means the snapshot is torn or the
		// record is not initialized yet.
		for (uint32_t i = 0; i < TempPatchSize; ++i)
		{
			if (_sram[TempPatchSramBase + i] & 0x80)
				return false;
		}

		_out.resize(TempPatchSize);
		for (uint32_t i = 0; i < TempPatchSize; ++i)
			_out[i] = _sram[tempPatchSramOffset(i)] & 0x7f;

		return true;
	}
}

// The rhythm common block is stored in SysEx order at 0xDADA. All 61 keys use the same permutation and a 105-byte stride.
namespace jadeLib::fw
{
	bool readTempRhythm(const std::vector<uint8_t>& _sram, std::vector<uint8_t>& _out)
	{
		constexpr uint32_t keysEnd = TempRhythmKeysSramBase + RhythmKeyCount * RhythmKeySramSize;
		if (_sram.size() < keysEnd)
			return false;

		// Validity gate, as for the patch: a firmware-written record is 7-bit
		// clean, so a set bit 7 means a torn snapshot or an uninitialised area.
		for (uint32_t i = TempRhythmSramBase; i < keysEnd; ++i)
		{
			if (_sram[i] & 0x80)
				return false;
		}

		_out.assign(sysex::RhythmSize, 0);

		for (uint32_t i = 0; i < RhythmCommonSize; ++i)
			_out[i] = _sram[TempRhythmSramBase + i] & 0x7f;

		for (uint32_t k = 0; k < RhythmKeyCount; ++k)
		{
			const uint32_t src = TempRhythmKeysSramBase + k * RhythmKeySramSize;
			uint8_t* dst = _out.data() + RhythmCommonSize + k * RhythmKeyPublicSize;

			for (uint32_t j = 0; j < RhythmKeyPublicSize; ++j)
			{
				const auto o = g_rhythmKeyPerm[j];
				dst[j] = o == RhythmKeyNoSource ? 0 : (_sram[src + o] & 0x7f);
			}
		}
		return true;
	}
}
