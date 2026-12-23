#pragma once

#include "soniqVxMidiTypes.h"

#include <array>
#include <cstdint>
#include <cstddef>

namespace soniqVxLib::params
{
	// -----------------------------------------------------------------------
	// How to access a parameter value within its bulk dump byte
	// -----------------------------------------------------------------------
	enum class AccessType : uint8_t
	{
		FullByte,       // entire byte
		LoNybble,       // bits 0-3
		HiNybble,       // bits 4-7
		Bit7,           // bit 7 only (0 or 1)
		Low7,           // bits 0-6, beside a switch in bit 7
		Word,           // 16-bit word (2 consecutive bytes, hi then lo)
		Computed,       // special: octave/semitone → byte 42 (PitchRootKey)
	};

	// -----------------------------------------------------------------------
	// Where the parameter lives in the 530-byte program dump
	// -----------------------------------------------------------------------
	enum class Scope : uint8_t
	{
		Voice,          // per-voice: offset is within 83-byte voice block
		ProgramGlobal,  // program-level: offset is absolute in dump (509-518)
		Effect,         // effect block: offset is relative to byte 519
		System,         // pages 0-4: global system settings, NOT in program dump
	};

	// -----------------------------------------------------------------------
	// Descriptor for one parameter (one page/slot combination)
	// -----------------------------------------------------------------------
	struct ParamDef
	{
		uint8_t  page;
		uint8_t  slot;
		Scope    scope;
		AccessType access;
		int16_t  dumpOffset;     // byte offset (voice-relative, absolute, or effect-relative)
		int16_t  sysexMin;       // minimum value for Parameter Change command
		int16_t  sysexMax;       // maximum value for Parameter Change command
		int16_t  displayMin;     // minimum UI display value (often same as sysexMin)
		int16_t  displayMax;     // maximum UI display value (often same as sysexMax)
		const char* name;
	};

	// -----------------------------------------------------------------------
	// Effect parameter set: describes pages 29-31 for one parameter set
	// Up to 18 parameter slots (3 pages × 6 slots)
	// -----------------------------------------------------------------------
	static constexpr size_t kEffectParamSlotsPerSet = 18;  // 3 pages × 6 slots

	struct EffectParamDef
	{
		uint8_t  page;           // 29, 30, or 31
		uint8_t  slot;           // 0-5
		AccessType access;
		int16_t  effectByteIdx;  // 0-10 index into effect block (byte 519+idx in dump)
		int16_t  sysexMin;
		int16_t  sysexMax;
		int16_t  displayMin;
		int16_t  displayMax;
		const char* name;
	};

	struct EffectParamSet
	{
		uint8_t paramSetId;
		const char* name;
		uint8_t paramCount;
		std::array<EffectParamDef, kEffectParamSlotsPerSet> params;
	};

	// -----------------------------------------------------------------------
	// Effect type info: maps effect type 0-26 to parameter set + defaults
	// -----------------------------------------------------------------------
	struct EffectTypeInfo
	{
		uint8_t effectType;
		uint8_t paramSetId;
		const char* name;
		std::array<uint8_t, 10> defaults;  // default values for effect bytes 0-9
	};

	// -----------------------------------------------------------------------
	// Access the static tables (returns pointer + count)
	// -----------------------------------------------------------------------
	const ParamDef*       getVoiceParams(size_t& count);         // pages 6-28 per-voice
	const ParamDef*       getProgramGlobalParams(size_t& count); // page 5 program-level
	const ParamDef*       getSystemParams(size_t& count);        // pages 0-4 system-level
	const EffectParamSet* getEffectParamSets(size_t& count);     // 16 parameter sets
	const EffectTypeInfo* getEffectTypeInfos(size_t& count);     // 27 effect types

	// -----------------------------------------------------------------------
	// Lookup helpers
	// -----------------------------------------------------------------------

	// Waves are contiguous by class. The last entry is the exclusive end.
	inline constexpr std::array<int, 17> waveClassStart = {0,15,23,29,34,47,63,80,103,108,109,126,141,150,161,167,168};

	// Find a voice/program/system param by page and slot. Returns nullptr if not found.
	const ParamDef* findParam(uint8_t page, uint8_t slot);

	// Find the effect parameter set for a given effect type (0-26).
	const EffectParamSet* findEffectParamSet(uint8_t effectType);

	// Find a specific effect parameter within a set by page and slot.
	const EffectParamDef* findEffectParam(uint8_t effectType, uint8_t page, uint8_t slot);

	// Entering LEFT.WET/RIGHT.DRY centers FX2 Mix on the panel. SysEx delays
	// this reset until the next effect edit, so send the mix explicitly.
	bool selectsSplitFx2(uint8_t effectType, uint8_t page, uint8_t slot, int16_t value);
	constexpr int16_t kSplitFx2Mix = 64;

	// Get the effect type info for a given effect type.
	const EffectTypeInfo* findEffectTypeInfo(uint8_t effectType);

	// Values the firmware accepts only as part of a complete program dump.
	bool isLoadOnly(uint8_t page, uint8_t slot, int16_t value);

	// -----------------------------------------------------------------------
	// Bulk dump read/write
	//
	// dump:        pointer to 530-byte decoded program data
	// voiceIndex:  0-5 for per-voice params, ignored for others
	// effectType:  needed for effect params (pages 29-31), ignored otherwise
	// -----------------------------------------------------------------------

	// Compute the absolute byte offset within the 530-byte dump.
	// Returns -1 if the parameter is not stored in the dump (system pages 0-4).
	int getDumpByteOffset(uint8_t page, uint8_t slot, uint8_t voiceIndex = 0,
	                      uint8_t effectType = 0);

	// The envelope release bytes (pages 21/24/27 slot 5) hold -100..99: -100..-1 are the times 00*..99*, the ones the
	// performance Release parameter scales (VFX manual 8-30, 3-6), 0..99 the times it leaves alone. The editor keeps to
	// the latter: a starred release reads as its time, so a release is always 0..99 here.
	bool isReleaseTime(uint8_t page, uint8_t slot);
	int16_t withoutPerformanceRelease(uint8_t page, uint8_t slot, int16_t value);

	// Read a parameter value from a decoded 530-byte dump.
	// For Computed params (octave/semitone), decomposes PitchRootKey.
	int16_t readFromDump(const uint8_t* dump, uint8_t page, uint8_t slot,
	                     uint8_t voiceIndex = 0, uint8_t effectType = 0);

	// Write a parameter value into a decoded 530-byte dump.
	// Returns false if the parameter is not writable to the dump.
	bool writeToDump(uint8_t* dump, uint8_t page, uint8_t slot, int16_t value,
	                 uint8_t voiceIndex = 0, uint8_t effectType = 0);

	// Write a parameter into a decoded 530-byte program the way a Parameter Change addresses it: an effect page takes
	// the program's effect type (byte 529), page 38 (voice status) the voice in slot and keeps only on/off in byte 509,
	// solo counting as on. Returns false if the program does not hold the parameter.
	bool writeToProgram(uint8_t* dump, uint8_t page, uint8_t slot, int16_t value, uint8_t voiceIndex = 0);

	// -----------------------------------------------------------------------
	// Envelope page helpers
	//
	// Pages 20-22 = Env1, 23-25 = Env2, 26-28 = Env3
	// Within each group: +0 = levels, +1 = times, +2 = tracking/mode
	// -----------------------------------------------------------------------
	inline constexpr uint8_t envelopeIndex(uint8_t page)
	{
		return static_cast<uint8_t>((page - 20) / 3);  // 0=Env1, 1=Env2, 2=Env3
	}

	inline constexpr uint8_t envelopeBaseOffset(uint8_t page)
	{
		return static_cast<uint8_t>(envelopeIndex(page) * 14);  // 0, 14, or 28
	}
}
