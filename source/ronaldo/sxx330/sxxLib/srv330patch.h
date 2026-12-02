#pragma once

#include "srv330miditypes.h"
#include "srv330sysex.h"
#include "types.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sxxLib
{
namespace srv330
{
	static constexpr std::size_t kRomPatchSize      = 0x1A9;	// 425 bytes, SRV-330
	static constexpr std::size_t kRomNameSize       = 17;
	static constexpr std::size_t kRomAlgorithmByte  = 18;		// byte 17 and 19 are reserved (always 0)
	static constexpr std::size_t kRomHeaderSize     = 20;		// name + reserved + algorithm + reserved
	static constexpr std::size_t kRomSlotSize       = 3;
	static constexpr std::size_t kRomSlotCount      = kProgramParamSlotCount;

	// A decoded SRV-330 program (patch) block as described in Table-2.2.
	// Each block occupies kProgramBlockStride (0x800) address units in sysex
	// form; this structure is the logical view of the contents.
	struct ProgramBlock
	{
		struct Slot
		{
			ParamNumber number = ParamNumber::EndOfParameterList;
			int16_t     value  = 0;
		};

		std::string              name;			// up to kProgramNameMaxChars (17)
		Algorithm                algorithm = Algorithm::Reverb1A;
		std::vector<Slot>        slots;			// terminated implicitly — EndOfParameterList is NOT stored

		// Length of the ROM patch this block came from, so encodeRomPatch can write
		// it back at the device's own size. Only decodeRomPatch sets it; blocks that
		// arrive over sysex keep the SRV-330 default and are never written to RAM.
		std::size_t              romSize = kRomPatchSize;

		// Convenience accessor for the current value of a given parameter.
		// Returns std::nullopt if the parameter is not present in this program.
		std::optional<int16_t> valueOf(ParamNumber _p) const;

		// Replace (or append) the value for a given parameter. Returns true if
		// the slot was updated, false if a new slot was appended.
		bool setValue(ParamNumber _p, int16_t _value);
	};

	// Decode a 0x800-byte sysex program block into a ProgramBlock. Returns
	// std::nullopt if the buffer is too small or clearly malformed. Assumes
	// the caller has already stitched the DT1 segments together into a
	// contiguous address-space image starting at programBase+0.
	std::optional<ProgramBlock> decodeProgramBlock(const uint8_t* _data, std::size_t _size);

	// Encode a ProgramBlock back into the 0x800 sysex form. Unused slots are
	// filled with EndOfParameterList. The returned vector is exactly
	// kProgramBlockStride bytes long.
	std::vector<uint8_t> encodeProgramBlock(const ProgramBlock& _block);

	// Build the stream of DT1 segments that writes _block to user bank slot
	// _programIndex (0..kProgramCount-1). The caller is responsible for
	// spacing segments by at least kDt1SegmentDelayMsMin ms.
	std::vector<Buffer> buildProgramWrite(uint8_t _deviceId, uint8_t _programIndex,
	                                       const ProgramBlock& _block);

	// Build the DT1 segment stream that loads _block into the firmware's live edit
	// buffer via the plugin-internal kAddrActiveEditBuffer address. The V55 device
	// wrapper intercepts it and performs the reliable raw-RAM scratch-slot load + PC
	// (the same mechanism setState uses on project restore), which switches algorithm
	// and works for ANY patch. This is the write counterpart to requestActiveEditBuffer
	// and the way to load a patch without a DT1 slot write (corrupts the slot) or a
	// bare Program Change (can't reach programs past PC 127 without the PC-map).
	std::vector<Buffer> writeActiveEditBuffer(uint8_t _deviceId, const ProgramBlock& _block);

	// ================================================================
	// ROM (internal) patch format
	//
	//   [0..16]  17-char ASCII name, null- or space-padded
	//   [17]     reserved (always 0)
	//   [18]     Algorithm number (0..57, matches sysex Table-2.2.1)
	//   [19]     reserved (always 0)
	//   [20..]   135 slots × 3 bytes: (u8 number, i16 little-endian value)
	//   [...]    optional early terminator slot with number = 0xFF
	//   [rest]   zero padding
	// ================================================================

	// Factory records have a 20-byte header and three bytes per parameter slot.
	// SRV-330 has 135 slots, SDE-330 has 67 and SDX-330 has 84.
	std::size_t romPatchSize(DeviceType _type);

	// How many user program slots the device addresses before its factory presets
	// start. Each firmware's own program-pointer routine draws the line here: the
	// SRV-330 sends 0..99 to user RAM and 100..399 to its preset table, the SDE-330
	// and SDX-330 send 0..199 to RAM and 200..299 to theirs.
	std::size_t userProgramCount(DeviceType _type);

	// Decode a ROM patch into a ProgramBlock. _size is the device's patch length
	// (see romPatchSize) and determines how many slots are read; it is remembered
	// in the block so encodeRomPatch round-trips to the same length. Returns
	// nullopt when the buffer is too small to hold the header.
	std::optional<ProgramBlock> decodeRomPatch(const uint8_t* _rom, std::size_t _size);

	// Encode a ProgramBlock into the fixed-size ROM format, zero-padded to the
	// block's own romSize.
	std::vector<uint8_t> encodeRomPatch(const ProgramBlock& _block);
} // namespace srv330
} // namespace sxxLib
