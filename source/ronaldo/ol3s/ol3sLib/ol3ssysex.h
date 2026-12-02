#pragma once

#include "ol3smiditypes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// SE-70 SysEx encoder / decoder.
//
// Mirrors the layout of sxxLib/srv330sysex.h. All builders return a freshly
// allocated buffer holding a complete `F0 .. F7` message ready to be handed to
// synthLib::SMidiEvent::sysex (or any MIDI sender). All parsers operate on raw
// byte ranges and never own memory.
//
// The SE-70 firmware accepts data writes only in specific operating states
// (Bulk-Load standby for patch memory / system function / program mapping;
// Play Mode or Bulk-Load standby for the temporary buffer). This file does
// not attempt to track those states — it is the caller's responsibility to
// send writes only when the device will accept them.

namespace boss
{
namespace ol3s
{
	using Buffer = std::vector<uint8_t>;

	// ================================================================
	// Low-level encoding utilities
	// ================================================================

	// Roland 7-bit checksum — returns the byte that zeroes the low 7 bits of
	// the summed address+data bytes. Feed it only the checksum-covered region
	// (everything between the command byte and the checksum byte itself).
	uint8_t checksum(const uint8_t* _data, std::size_t _size);

	// Split / merge a 21-bit address (3 × 7-bit bytes, MSB first).
	void packAddress(uint32_t _addr, uint8_t _out[3]);
	uint32_t unpackAddress(const uint8_t _in[3]);

	// Encode / decode a 14-bit value as 2 × 7-bit bytes (MSB first). Used by
	// every "two-byte" SE-70 parameter — Reverb Time, Delay Time, Pitch Shift
	// pitch (signed cents), Metronome Tempo, Number Up/Down limits, etc.
	void packTwoByte(uint16_t _value, uint8_t _out[2]);
	uint16_t unpackTwoByte(const uint8_t _in[2]);

	// Pack a patch / temp-buffer name. Output is exactly kPatchNameMaxChars
	// bytes; ASCII chars 0x20..0x7F only. Shorter names are space-padded.
	void packPatchName(std::string_view _name, uint8_t _out[kPatchNameMaxChars]);
	std::string unpackPatchName(const uint8_t _in[kPatchNameMaxChars]);

	// Human-readable name for one of the 45 algorithms. Returns "Unknown" if
	// _algo is out of range.
	std::string_view algorithmName(Algorithm _algo);

	// Linear base address of an internal patch (0-based index, 0..99).
	uint32_t patchBaseAddress(uint8_t _patchIndex);

	// ================================================================
	// SysEx framing validation
	// ================================================================

	bool isValidMessage(const uint8_t* _buf, std::size_t _size);
	bool isValidMessage(const Buffer& _buf);

	// ================================================================
	// Raw RQ1 / DT1 builders
	// ================================================================

	// Build a Request Data 1 (RQ1) message reading `_sizeAddr` linear bytes
	// starting at `_address` (both are 21-bit 3-byte values).
	Buffer buildRequest(uint8_t _deviceId, uint32_t _address, uint32_t _sizeAddr);

	// Build a single Data Set 1 (DT1) message. `_size` must be ≤
	// kDt1SegmentPayloadMax; use buildDataSetSegments() for larger blocks.
	Buffer buildDataSet(uint8_t _deviceId, uint32_t _address,
	                    const uint8_t* _data, std::size_t _size);

	// Split a long data block into consecutive DT1 messages of at most
	// `_segmentSize` data bytes. The caller must space these by at least
	// kDt1SegmentDelayMsMin milliseconds.
	std::vector<Buffer> buildDataSetSegments(uint8_t _deviceId, uint32_t _baseAddress,
	                                         const uint8_t* _data, std::size_t _size,
	                                         uint32_t _segmentSize = kDt1SegmentPayloadMax);

	// ================================================================
	// High-level request builders
	// (The SE-70 firmware does not transmit RQ1 itself — these are for hosts.)
	// ================================================================

	// Read the active temporary-buffer patch (up to 256 bytes; the largest
	// algorithm payload is 143 bytes).
	Buffer requestTemporaryBuffer(uint8_t _deviceId);

	// Read the System Function block (Tuner / Metronome / Effect Control / ...).
	Buffer requestSystemFunction(uint8_t _deviceId);

	// ================================================================
	// High-level data-set builders
	// ================================================================

	// -------- Temporary buffer (live edit; no need for Bulk-Load standby) --------

	// Send a SOUND CHANGE REQUEST (SCR) to the temp buffer. `_scrOffset` is
	// the SCR address of the algorithm currently held in the *stored* temp
	// record (last byte of that algorithm's parameter block — see Tables 1–45
	// in the protocol doc). Firmware v1.01 IGNORES the value byte: the apply
	// always uses the stored record's algorithm, so an SCR alone never
	// switches algorithms — it (re-)applies the stored record to the live
	// patch (CSP upload + LCD repaint). Write the algorithm byte (or a full
	// payload) first, then send the SCR.
	Buffer setTemporarySoundChangeRequest(uint8_t _deviceId, uint32_t _scrOffset, Algorithm _newAlgo);

	// Write a single byte (any 0..0x7F value) at a given offset within the
	// temp buffer. Used for Master Level, Effect On/Off, simple parameters.
	Buffer setTemporaryByte(uint8_t _deviceId, uint32_t _offset, uint8_t _value);

	// Write a 14-bit (2-byte) value at a given offset within the temp buffer.
	// MSB is written first as raw 7-bit bytes (no nibble splitting).
	Buffer setTemporaryTwoByte(uint8_t _deviceId, uint32_t _offset, uint16_t _value);

	// Write the patch name (12 ASCII chars) into the temp buffer at the given
	// offset (the name's offset varies per algorithm — see §5 in the protocol
	// doc for the per-algorithm name location).
	Buffer setTemporaryName(uint8_t _deviceId, uint32_t _nameOffset, std::string_view _name);

	// Write a contiguous chunk of patch data into the temp buffer. Useful for
	// dumping a complete pre-built block in one go (≤ kDt1SegmentPayloadMax
	// bytes). For larger blocks, splice into multiple buildDataSet() calls.
	Buffer setTemporaryBlock(uint8_t _deviceId, uint32_t _offset,
	                         const uint8_t* _data, std::size_t _size);

	// -------- Patch memory (requires Bulk-Load standby on the device) --------

	Buffer setPatchName(uint8_t _deviceId, uint8_t _patchIndex, uint32_t _nameOffset, std::string_view _name);

	// -------- System Function (requires Bulk-Load standby) --------

	Buffer setLcdContrast       (uint8_t _deviceId, uint8_t _value);    // 0..15

	// -------- System Program Mapping (requires Bulk-Load standby) --------

	// ================================================================
	// Parsing
	// ================================================================

	struct ParsedMessage
	{
		enum class Kind : uint8_t
		{
			Unknown,
			RequestData1,
			DataSet1,
		};

		Kind     kind     = Kind::Unknown;
		uint8_t  deviceId = 0;
		uint32_t address  = 0;

		// RQ1: requested region size, in 21-bit address units (linear bytes).
		uint32_t sizeAddr = 0;

		// DT1: non-owning view of the data region inside the source buffer.
		const uint8_t* data     = nullptr;
		std::size_t    dataSize = 0;
	};

	// Parse exactly one SE-70 SysEx message. Returns nullopt unless the buffer
	// is a syntactically valid RQ1/DT1 with correct checksum and Roland/SE-70
	// identifiers.
	std::optional<ParsedMessage> parse(const uint8_t* _buf, std::size_t _size);
	std::optional<ParsedMessage> parse(const Buffer& _buf);
} // namespace ol3s
} // namespace boss
