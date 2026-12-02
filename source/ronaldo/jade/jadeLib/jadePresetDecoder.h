#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "synthLib/midiTypes.h"

// Decode factory banks from firmware v1.05 into public SysEx. Internal records use a byte permutation.
// Preset A, Preset B and Demo records pack fields at bit offsets. The compressed patch records keep
// the layer mask and active tone in the preceding byte. Only the built-in demo selects the Demo bank.
namespace jadeLib
{
	// Bump when decoded factory or expansion patch data changes to invalidate the patch browser cache.
	constexpr uint32_t RomDataVersion = 3;

	// One public byte, as the firmware's own unpacker (ROM 02:7A3A) produces it:
	//
	//     v = src[srcOffset]
	//     if (bias)  v += bias
	//     if (mask) { v &= mask; if (shift) v >>= shift; }
	//
	// mask 0 passes the source byte through untouched — that is how the firmware
	// spells "whole byte", and it is NOT the same as mask 0xff.
	//
	// `pair` marks the first half of a 14-bit field: it and the rule that follows
	// produce TWO public bytes from two source bytes, the second of which is
	// taken raw:  out[0] = (v << 1) | (next >> 7),  out[1] = next & 0x7f.
	// (The patch delay taps and the tone wave number are packed that way.)
	struct ExtractRule
	{
		uint16_t srcOffset;	// byte offset into the packed/record source (ComputedRule = firmware-computed)
		uint8_t  shift;
		uint8_t  mask;
		uint8_t  bias = 0;
		uint8_t  pair = 0;
	};

	static constexpr uint16_t ComputedRule = 0xFFFF;

	// Decode tables (defined in the generated jadePresetTables.cpp). Declared
	// extern so the const arrays get external linkage across translation units.
	extern const ExtractRule g_internalPatchTable[486];
	extern const ExtractRule g_presetPatchTable[486];
	extern const ExtractRule g_presetPerfTable[144];

	// ===== Rhythm setups =====
	// A packed rhythm record is a 47-byte common block followed by 61 keys of
	// 86 bytes (firmware 02:87FB). It unpacks to the public 6524-byte form as
	// 58 common bytes + 61 keys of 106 — one more per key than the 105 the
	// firmware stores, because public key byte 19 has no packed source at all
	// (g_rhythmKeyPerm marks it RhythmKeyNoSource and it reads back as 0).
	static constexpr uint32_t RhythmKeyCount      = 61;
	static constexpr uint32_t RhythmCommonSize    = 58;		// public == packed-descriptor count
	static constexpr uint32_t RhythmKeyPublicSize = 106;
	static constexpr uint32_t RhythmKeySramSize   = 105;
	static constexpr uint32_t RhythmPackedCommon  = 47;
	static constexpr uint32_t RhythmPackedKeySize = 86;
	static constexpr uint8_t  RhythmKeyNoSource   = 0xff;

	extern const ExtractRule g_rhythmCommonTable[RhythmCommonSize];
	extern const ExtractRule g_rhythmKeyTable[RhythmKeySramSize];
	extern const uint8_t     g_rhythmKeyPerm[RhythmKeyPublicSize];

	enum class PresetBank : uint8_t { Internal, PresetA, PresetB, Demo, Count };

	static constexpr uint32_t PresetPatchesPerBank = 64;
	static constexpr uint32_t PresetPerfsPerBank   = 16;
	// The Demo bank only has 8 named performances; slots 8..15 are blank templates.
	static constexpr uint32_t DemoPerfCount        = 8;

	// Decode one public record from a packed source record via a table.
	void decodeRecord(const uint8_t* _src, const ExtractRule* _table, uint8_t* _out, uint32_t _size);

	// Decode patch (64/bank) or performance (16/bank) _index of _bank from the
	// (normalized) firmware ROM into a temporary-area DT1 dump ready to hand to
	// the patch manager / send to the device. Empty on out-of-range / short ROM.
	synthLib::SysexBuffer decodePresetPatch(const std::vector<uint8_t>& _rom, PresetBank _bank, uint32_t _index);
	synthLib::SysexBuffer decodePresetPerformance(const std::vector<uint8_t>& _rom, PresetBank _bank, uint32_t _index);

	// The four rhythm setups the firmware ships. Unlike patches there is one
	// per bank, not 64, and the Internal one is what a factory reset installs.
	enum class RhythmBank : uint8_t { Internal, PresetA, PresetB, Demo, Count };

	// Unpack a packed rhythm record into the public 6524-byte form.
	// _packed points at the record's first byte (the common block).
	void decodeRhythmRecord(const uint8_t* _packed, uint8_t* _out);

	// Factory rhythm setup _bank from the (normalized) firmware ROM, as a
	// temporary-rhythm-area DT1 dump. Empty on out-of-range / short ROM.
	synthLib::SysexBuffer decodePresetRhythm(const std::vector<uint8_t>& _rom, RhythmBank _bank);
}
