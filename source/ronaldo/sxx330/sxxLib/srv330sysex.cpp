#include "srv330sysex.h"

#include <algorithm>
#include <array>
#include <cstring>

#include "common/rolandSysex.h"

namespace sxxLib
{
namespace srv330
{
	namespace
	{
		// Manual §6.3 Table-2.2.1 — algorithm numbers in spec order.
		constexpr std::array<std::string_view, static_cast<size_t>(Algorithm::Count)> g_algorithmNames = {
			"Reverb 1 (Type A)", "Reverb 1 (Type B)", "Reverb 1 (Type C)", "Reverb 1 (Type E)",
			"Reverb 2 (Type A, Type B)", "Reverb 2 (Type A, Type C)", "Reverb 2 (Type A, Type E)",
			"Reverb 2 (Type B, Type A)", "Reverb 2 (Type B, Type C)", "Reverb 2 (Type B, Type E)",
			"Reverb 3 (Type A)", "Reverb 3 (Type B)", "Reverb 3 (Type C)", "Reverb 3 (Type E)",
			"Reverb 4 (Type A)", "Reverb 4 (Type B)", "Reverb 4 (Type C)", "Reverb 4 (Type E)",
			"2 \xc3\x97 Reverb (Type C)",
			"Plate (Type A)", "Plate (Type B)",
			"Reverb (Type A) + Plate (Type A)", "Reverb (Type A) + Plate (Type B)",
			"Reverb (Type B) + Plate (Type A)", "Reverb (Type B) + Plate (Type B)",
			"Reverb (Type C) + Plate (Type A)", "Reverb (Type C) + Plate (Type B)",
			"Reverb (Type E) + Plate (Type A)", "Reverb (Type E) + Plate (Type B)",
			"Reverb (Type A) + Delay", "Reverb (Type B) + Delay",
			"Reverb (Type A) + Plate (Type A) + Delay", "Delayed Reverb (Type B)",
			"Chorus Reverb (Type A)", "Chorus Reverb (Type B)", "Chorus Reverb (Type C)",
			"Chorus Reverb (Type E)", "Chorus Reverb (Type D-1)", "Chorus Reverb (Type D-2)",
			"Chorus Reverb (Type D-3)", "2 \xc3\x97 Chorus Reverb (Type C)",
			"Phaser Reverb (Type A)", "Phaser Reverb (Type B)", "Phaser Reverb (Type C)",
			"Phaser Reverb (Type E)", "Direct Mix Chorus Reverb (Type B)",
			"Delay Chorus", "Phaser Delay",
			"3D Early Reflection + Reverb (Type A)", "3D Early Reflection + Reverb (Type B)",
			"3D Early Reflection + Reverb (Type C)", "3D Early Reflection + Reverb (Type E)",
			"3D Early Reflection + Plate (Type A)", "3D Early Reflection + Plate (Type B)",
			"3D Ambience", "3D Non-linear", "3D Non-linear Reverb (Type B)",
			"Reverb (Type B) 3D Non-linear",
		};
		Buffer beginMessage(uint8_t _deviceId, uint8_t _cmd, uint8_t _modelId = kModelId)
		{
			Buffer b;
			b.reserve(32);
			rLib::sysex::appendHeader(b, {{_modelId}, 1, 3}, static_cast<uint8_t>(_deviceId & 0x7F), _cmd);
			return b;
		}

		void finalize(Buffer& _b, std::size_t _checksumBeginOffset)
		{
			rLib::sysex::appendFooter(_b, _checksumBeginOffset);
		}

		Buffer buildSingleByte(uint8_t _deviceId, uint32_t _address, uint8_t _value)
		{
			return buildDataSet(_deviceId, _address, &_value, 1);
		}

		uint32_t programBase(uint8_t _programIndex)
		{
			return kAddrIndividualPrograms
			     + static_cast<uint32_t>(_programIndex) * kProgramBlockStride;
		}

		Buffer writeDisplayText(uint8_t _deviceId, uint32_t _offset,
		                        std::size_t _length, std::string_view _text)
		{
			Buffer data;
			data.resize(_length, 0x20);	// pad with space
			const std::size_t n = std::min(_text.size(), _length);
			for (std::size_t i = 0; i < n; ++i)
			{
				auto c = static_cast<uint8_t>(_text[i]);
				if (c < 0x20) c = 0x20;
				if (c > 0x7F) c = 0x7F;
				data[i] = c;
			}
			return buildDataSet(_deviceId, kAddrDisplayData + static_cast<uint32_t>(_offset),
			                    data.data(), data.size());
		}
	}

	// ================================================================
	// Low-level encoding utilities
	// ================================================================

	uint8_t checksum(const uint8_t* _data, std::size_t _size)
	{
		return rLib::sysex::checksum(_data, _size);
	}

	void packAddress(uint32_t _addr, uint8_t _out[3])
	{
		rLib::sysex::toDigits(_out, _addr, 3);
	}

	uint32_t unpackAddress(const uint8_t _in[3])
	{
		return rLib::sysex::fromDigits(_in, 3);
	}

	void packNibble16(int16_t _value, uint8_t _out[4])
	{
		const auto v = static_cast<uint16_t>(_value);
		_out[0] = static_cast<uint8_t>( v        & 0x0F);
		_out[1] = static_cast<uint8_t>((v >>  4) & 0x0F);
		_out[2] = static_cast<uint8_t>((v >>  8) & 0x0F);
		_out[3] = static_cast<uint8_t>((v >> 12) & 0x0F);
	}

	int16_t unpackNibble16(const uint8_t _in[4])
	{
		const auto v = static_cast<uint16_t>(
		      (_in[0] & 0x0F)
		    | ((_in[1] & 0x0F) <<  4)
		    | ((_in[2] & 0x0F) <<  8)
		    | ((_in[3] & 0x0F) << 12));
		return static_cast<int16_t>(v);
	}

	void packNibble8(uint8_t _value, uint8_t _out[2])
	{
		_out[0] = static_cast<uint8_t>( _value       & 0x0F);
		_out[1] = static_cast<uint8_t>((_value >> 4) & 0x0F);
	}

	uint8_t unpackNibble8(const uint8_t _in[2])
	{
		return static_cast<uint8_t>((_in[0] & 0x0F) | ((_in[1] & 0x0F) << 4));
	}

	void packProgramName(std::string_view _name, uint8_t _out[36])
	{
		std::memset(_out, 0, 36);
		const std::size_t n = std::min<std::size_t>(_name.size(), kProgramNameMaxChars);
		for (std::size_t i = 0; i < n; ++i)
			packNibble8(static_cast<uint8_t>(_name[i]), _out + i * 2);
	}

	std::string unpackProgramName(const uint8_t _in[36])
	{
		std::string s;
		s.reserve(kProgramNameMaxChars);
		for (std::size_t i = 0; i < kProgramNameMaxChars; ++i)
		{
			const uint8_t c = unpackNibble8(_in + i * 2);
			if (c == 0)
				break;
			s.push_back(static_cast<char>(c));
		}
		return s;
	}

	// ================================================================
	// SysEx framing
	// ================================================================

	bool isValidMessage(const uint8_t* _buf, std::size_t _size)
	{
		// Minimum valid DT1: F0 41 dev 59 12 aa bb cc dd sum F7 = 11 bytes
		// (firmware rejects DT1 without at least one data byte).
		// Minimum valid RQ1: F0 41 dev 59 11 aa bb cc ss tt uu sum F7 = 13 bytes.
		if (_size < 11)
			return false;
		if (_buf[0] != kSysExStart)
			return false;
		if (_buf[_size - 1] != kSysExEnd)
			return false;
		if (_buf[1] != kManufacturerRoland)
			return false;
		if (_buf[3] != kModelId)
			return false;

		const uint8_t cmd = _buf[4];
		if (cmd == kCmdRequestData1)
		{
			if (_size != 13)
				return false;
		}
		else if (cmd == kCmdDataSet1)
		{
			if (_size < 11)
				return false;
		}
		else
		{
			return false;
		}

		const uint8_t expected = checksum(_buf + 5, _size - 5 - 2);
		return expected == _buf[_size - 2];
	}

	bool isValidMessage(const Buffer& _buf)
	{
		return isValidMessage(_buf.data(), _buf.size());
	}

	// ================================================================
	// Raw builders
	// ================================================================

	Buffer buildRequest(uint8_t _deviceId, uint32_t _address, uint32_t _sizeAddr)
	{
		Buffer b = beginMessage(_deviceId, kCmdRequestData1);
		const std::size_t csStart = b.size();
		uint8_t addr[3];
		packAddress(_address, addr);
		b.insert(b.end(), addr, addr + 3);
		uint8_t size[3];
		packAddress(_sizeAddr, size);
		b.insert(b.end(), size, size + 3);
		finalize(b, csStart);
		return b;
	}

	Buffer buildDataSet(uint8_t _deviceId, uint32_t _address,
	                    const uint8_t* _data, std::size_t _size, uint8_t _modelId)
	{
		Buffer b = beginMessage(_deviceId, kCmdDataSet1, _modelId);
		const std::size_t csStart = b.size();
		uint8_t addr[3];
		packAddress(_address, addr);
		b.insert(b.end(), addr, addr + 3);
		if (_size > 0 && _data != nullptr)
			b.insert(b.end(), _data, _data + _size);
		finalize(b, csStart);
		return b;
	}

	std::vector<Buffer> buildDataSetSegments(uint8_t _deviceId, uint32_t _baseAddress,
	                                         const uint8_t* _data, std::size_t _size,
	                                         uint32_t _segmentSize)
	{
		if (_segmentSize == 0 || _segmentSize > kDt1SegmentPayloadMax)
			_segmentSize = kDt1SegmentPayloadMax;

		std::vector<Buffer> out;
		std::size_t offset = 0;
		while (offset < _size)
		{
			const std::size_t chunk = std::min<std::size_t>(_segmentSize, _size - offset);
			out.push_back(buildDataSet(_deviceId,
			                           _baseAddress + static_cast<uint32_t>(offset),
			                           _data + offset, chunk));
			offset += chunk;
		}
		return out;
	}

	// ================================================================
	// High-level requests
	// ================================================================

	Buffer requestTemporaryBuffer(uint8_t _deviceId)
	{
		// The Temporary Buffer is "Individual" access per the protocol manual §4.1,
		// meaning the firmware only honours requests that match the documented record
		// size (6 bytes — paramN + signed 16-bit value). A bulk-style oversized
		// request gets silently refused. The buffer behaves as a host->device mailbox
		// for "set this parameter"; reading it back returns the last-written record
		// (or zeros) and does NOT represent the active edit state.
		return buildRequest(_deviceId, kAddrTemporaryBuffer, kTempBufferSize);
	}

	Buffer requestActiveEditBuffer(uint8_t _deviceId)
	{
		// Size matches the standard program-block stride so the response can be
		// decoded with decodeProgramBlock just like a normal bulk-program reply.
		return buildRequest(_deviceId, kAddrActiveEditBuffer, kProgramBlockStride);
	}

	Buffer writeActiveEditBufferName(uint8_t _deviceId, std::string_view _name)
	{
		uint8_t data[kProgramNameSize];
		packProgramName(_name, data);
		return buildDataSet(_deviceId, kAddrActiveEditBufferName, data, sizeof(data));
	}

	// ================================================================
	// System parameter setters
	// ================================================================

	Buffer setLcdContrast(uint8_t _deviceId, uint8_t _value)
	{
		if (_value > 100) _value = 100;
		return buildSingleByte(_deviceId, kAddrIndividualSystem + kSystemLcdContrast, _value);
	}

	// ================================================================
	// Program setters
	// ================================================================

	// ================================================================
	// Temporary buffer
	// ================================================================

	// The temporary-buffer write is identical on all three devices: same address,
	// same nibble-encoded 8-bit parameter number followed by a 16-bit value. Only
	// the Model ID in the header differs (Table-3 of each MIDI implementation).
	Buffer setTemporaryParameter(uint8_t _deviceId, uint8_t _paramNumber, int16_t _value, uint8_t _modelId)
	{
		uint8_t data[6];
		packNibble8(_paramNumber, data);
		packNibble16(_value, data + 2);
		return buildDataSet(_deviceId, kAddrTemporaryBuffer, data, sizeof data, _modelId);
	}

	Buffer setTemporaryParameter(uint8_t _deviceId, ParamNumber _num, int16_t _value, uint8_t _modelId)
	{
		return setTemporaryParameter(_deviceId, static_cast<uint8_t>(static_cast<uint16_t>(_num) & 0xFF), _value, _modelId);
	}

	uint8_t modelIdFor(const DeviceType _type)
	{
		switch (_type)
		{
		case DeviceType::Sde:	return kModelIdSde;
		case DeviceType::Sdx:	return kModelIdSdx;
		default:				return kModelId;
		}
	}

	std::string_view algorithmName(Algorithm _algo)
	{
		const auto idx = static_cast<size_t>(_algo);
		if (idx >= g_algorithmNames.size())
			return "Unknown";
		return g_algorithmNames[idx];
	}

	// ================================================================
	// Parsing
	// ================================================================

	std::optional<ParsedMessage> parse(const uint8_t* _buf, std::size_t _size)
	{
		if (!isValidMessage(_buf, _size))
			return std::nullopt;

		ParsedMessage m;
		m.deviceId = _buf[2];
		const uint8_t cmd = _buf[4];
		m.address = unpackAddress(_buf + 5);

		if (cmd == kCmdRequestData1)
		{
			m.kind = ParsedMessage::Kind::RequestData1;
			m.sizeAddr = unpackAddress(_buf + 8);
		}
		else
		{
			m.kind = ParsedMessage::Kind::DataSet1;
			m.data = _buf + 8;
			m.dataSize = _size - 10;
		}
		return m;
	}

	std::optional<ParsedMessage> parse(const Buffer& _buf)
	{
		return parse(_buf.data(), _buf.size());
	}
} // namespace srv330
} // namespace sxxLib
