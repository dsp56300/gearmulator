#pragma once

#include "srv330miditypes.h"
#include "types.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sxxLib
{
namespace srv330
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

	// Encode a signed 16-bit value as 4 × 4-bit nibble-bytes (LSB first).
	void packNibble16(int16_t _value, uint8_t _out[4]);
	int16_t unpackNibble16(const uint8_t _in[4]);

	// Encode an 8-bit value as 2 × 4-bit nibble-bytes (LSB first).
	void packNibble8(uint8_t _value, uint8_t _out[2]);
	uint8_t unpackNibble8(const uint8_t _in[2]);

	// Pack an ASCII program name into the 36-byte nibble-encoded block.
	// Up to kProgramNameMaxChars characters are used; the remainder is
	// zero-filled so byte 0x23 stays at its required fixed-zero value.
	void packProgramName(std::string_view _name, uint8_t _out[36]);
	std::string unpackProgramName(const uint8_t _in[36]);

	// Human-readable name for one of the 58 algorithms (Table-2.2.1).
	// Returns "Unknown" if _algo is out of range.
	std::string_view algorithmName(Algorithm _algo);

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
	// _modelId selects the device in the family; it defaults to the SRV-330.
	Buffer buildDataSet(uint8_t _deviceId, uint32_t _address,
	                    const uint8_t* _data, std::size_t _size, uint8_t _modelId = kModelId);

	// Split a long data block into consecutive DT1 messages of at most
	// `_segmentSize` data bytes. The caller must space these by at least
	// kDt1SegmentDelayMsMin milliseconds.
	std::vector<Buffer> buildDataSetSegments(uint8_t _deviceId, uint32_t _baseAddress,
	                                         const uint8_t* _data, std::size_t _size,
	                                         uint32_t _segmentSize = kDt1SegmentPayloadMax);

	// ================================================================
	// High-level request builders
	// (The SRV-330 itself does not transmit RQ1 — these are for hosts.)
	// ================================================================

	Buffer requestTemporaryBuffer(uint8_t _deviceId);

	// Plugin-internal: requests the V55 device wrapper to dump the firmware's active
	// edit buffer (the live program state, including front-panel edits the firmware
	// itself never transmits) as a regular Roland program-block DT1 stream.
	Buffer requestActiveEditBuffer(uint8_t _deviceId);

	// Plugin-internal: renames the program in the firmware's active edit buffer.
	Buffer writeActiveEditBufferName(uint8_t _deviceId, std::string_view _name);

	// ================================================================
	// High-level data-set builders
	// ================================================================

	Buffer setLcdContrast(uint8_t _deviceId, uint8_t _value);

	// -------- Temporary buffer (edit active parameter without touching memory) --------
	Buffer setTemporaryParameter(uint8_t _deviceId, uint8_t _paramNumber, int16_t _value, uint8_t _modelId = kModelId);
	Buffer setTemporaryParameter(uint8_t _deviceId, ParamNumber _num, int16_t _value, uint8_t _modelId = kModelId);

	// Model ID for a device in the family (SRV/SDE/SDX).
	uint8_t modelIdFor(DeviceType _type);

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

		Kind        kind     = Kind::Unknown;
		uint8_t     deviceId = 0;
		uint32_t    address  = 0;

		// RQ1: requested region size, in 21-bit address units (linear bytes).
		uint32_t    sizeAddr = 0;

		// DT1: non-owning view of the data region inside the source buffer.
		const uint8_t* data     = nullptr;
		std::size_t    dataSize = 0;
	};

	// Parse exactly one SRV-330 SysEx message. Returns nullopt unless the
	// buffer is a syntactically valid RQ1/DT1 with correct checksum and
	// Roland/SRV-330 identifiers.
	std::optional<ParsedMessage> parse(const uint8_t* _buf, std::size_t _size);
	std::optional<ParsedMessage> parse(const Buffer& _buf);
} // namespace srv330
} // namespace sxxLib
