#include "ol3ssysex.h"

#include <algorithm>
#include <array>
#include <cstring>

#include "common/rolandSysex.h"

namespace boss
{
namespace ol3s
{
	namespace
	{
		constexpr rLib::sysex::Model g_model{{kModelId}, 1, 3};

		// Algorithm names in spec order. Must stay aligned with Algorithm enum.
		constexpr std::array<std::string_view, static_cast<size_t>(Algorithm::Count)> g_algorithmNames = {
			"Hall",
			"Room 1",
			"Room 2",
			"Plate",
			"Stereo Reverb",
			"Gate Reverb",
			"Ambience",
			"Simple Delay",
			"Mono Delay",
			"Modulation Delay",
			"Stereo Delay",
			"20 Tap Delay",
			"Stereo Chorus",
			"Band Chorus",
			"Wave Chorus",
			"Super Chorus",
			"Pitch Shift",
			"Stereo Pitch Shift",
			"Stereo Phaser",
			"Stereo Flanger",
			"Vocoder 1",
			"Vocoder 2",
			"Keyboard Multi",
			"Rotary Multi",
			"Rhodes Multi",
			"Guitar Multi 1",
			"Guitar Multi 2",
			"Guitar Multi 3",
			"Guitar Multi 4",
			"Bass Multi",
			"Vocal Multi",
			"Guitar Synth",
			"Bass Synth",
			"2ch Mixer",
			"Hum Canceler",
			"Vocal Canceler",
			"Sampler 1",
			"Sampler 2",
			"Repeat Play",
			"Hall + Room",
			"Reverb + Delay",
			"Reverb + Chorus",
			"Reverb + Pitch Shift",
			"Reverb + Gate Reverb",
			"Delay + Chorus",
		};

		Buffer beginMessage(uint8_t _deviceId, uint8_t _cmd)
		{
			Buffer b;
			b.reserve(32);
			rLib::sysex::appendHeader(b, g_model, static_cast<uint8_t>(_deviceId & 0x7F), _cmd);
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

		Buffer buildTwoByte(uint8_t _deviceId, uint32_t _address, uint16_t _value)
		{
			uint8_t data[2];
			packTwoByte(_value, data);
			return buildDataSet(_deviceId, _address, data, 2);
		}

		uint32_t systemFunctionAddr(uint32_t _offset)
		{
			return kAddrSystemFunction + _offset;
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

	void packTwoByte(uint16_t _value, uint8_t _out[2])
	{
		_out[0] = static_cast<uint8_t>((_value >> 7) & 0x7F);
		_out[1] = static_cast<uint8_t>( _value       & 0x7F);
	}

	uint16_t unpackTwoByte(const uint8_t _in[2])
	{
		return static_cast<uint16_t>(
		      (static_cast<uint16_t>(_in[0] & 0x7F) << 7)
		    |  static_cast<uint16_t>(_in[1] & 0x7F));
	}

	void packPatchName(std::string_view _name, uint8_t _out[kPatchNameMaxChars])
	{
		std::memset(_out, 0x20, kPatchNameMaxChars);	// pad with space
		const std::size_t n = std::min<std::size_t>(_name.size(), kPatchNameMaxChars);
		for (std::size_t i = 0; i < n; ++i)
		{
			auto c = static_cast<uint8_t>(_name[i]);
			if (c < 0x20) c = 0x20;
			if (c > 0x7F) c = 0x7F;
			_out[i] = c;
		}
	}

	std::string unpackPatchName(const uint8_t _in[kPatchNameMaxChars])
	{
		std::string s;
		s.reserve(kPatchNameMaxChars);
		for (std::size_t i = 0; i < kPatchNameMaxChars; ++i)
			s.push_back(static_cast<char>(_in[i] & 0x7F));
		// Strip trailing spaces — patch names are space-padded on the wire.
		while (!s.empty() && s.back() == ' ')
			s.pop_back();
		return s;
	}

	std::string_view algorithmName(Algorithm _algo)
	{
		const auto idx = static_cast<size_t>(_algo);
		if (idx >= g_algorithmNames.size())
			return "Unknown";
		return g_algorithmNames[idx];
	}

	uint32_t patchBaseAddress(uint8_t _patchIndex)
	{
		return kAddrPatchMemoryBase
		     + static_cast<uint32_t>(_patchIndex) * kPatchStride;
	}

	// ================================================================
	// SysEx framing
	// ================================================================

	bool isValidMessage(const uint8_t* _buf, std::size_t _size)
	{
		// Minimum valid DT1: F0 41 dev 61 12 aa bb cc dd sum F7 = 11 bytes
		// Minimum valid RQ1: F0 41 dev 61 11 aa bb cc ss tt uu sum F7 = 13 bytes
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
	                    const uint8_t* _data, std::size_t _size)
	{
		Buffer b = beginMessage(_deviceId, kCmdDataSet1);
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
		return buildRequest(_deviceId, kAddrTemporaryBuffer, kDt1SegmentPayloadMax);
	}

	Buffer requestSystemFunction(uint8_t _deviceId)
	{
		// 0x14 covers Tuner..LCD Contrast inclusive. Reading the entire MSB
		// stride works too but wastes bytes.
		return buildRequest(_deviceId, kAddrSystemFunction, 0x14);
	}

	// ================================================================
	// Temporary buffer setters
	// ================================================================

	Buffer setTemporarySoundChangeRequest(uint8_t _deviceId, uint32_t _scrOffset, Algorithm _newAlgo)
	{
		return buildSingleByte(_deviceId,
		                       kAddrTemporaryBuffer + _scrOffset,
		                       static_cast<uint8_t>(_newAlgo));
	}

	Buffer setTemporaryByte(uint8_t _deviceId, uint32_t _offset, uint8_t _value)
	{
		return buildSingleByte(_deviceId, kAddrTemporaryBuffer + _offset, _value);
	}

	Buffer setTemporaryTwoByte(uint8_t _deviceId, uint32_t _offset, uint16_t _value)
	{
		return buildTwoByte(_deviceId, kAddrTemporaryBuffer + _offset, _value);
	}

	Buffer setTemporaryName(uint8_t _deviceId, uint32_t _nameOffset, std::string_view _name)
	{
		uint8_t name[kPatchNameMaxChars];
		packPatchName(_name, name);
		return buildDataSet(_deviceId, kAddrTemporaryBuffer + _nameOffset,
		                    name, kPatchNameMaxChars);
	}

	Buffer setTemporaryBlock(uint8_t _deviceId, uint32_t _offset,
	                         const uint8_t* _data, std::size_t _size)
	{
		return buildDataSet(_deviceId, kAddrTemporaryBuffer + _offset, _data, _size);
	}

	// ================================================================
	// Patch memory setters
	// ================================================================

	Buffer setPatchName(uint8_t _deviceId, uint8_t _patchIndex, uint32_t _nameOffset, std::string_view _name)
	{
		uint8_t name[kPatchNameMaxChars];
		packPatchName(_name, name);
		return buildDataSet(_deviceId,
		                    patchBaseAddress(_patchIndex) + _nameOffset,
		                    name, kPatchNameMaxChars);
	}

	// ================================================================
	// System Function setters
	// ================================================================

	Buffer setLcdContrast(uint8_t _deviceId, uint8_t _value)
	{
		if (_value > 15) _value = 15;
		return buildSingleByte(_deviceId, systemFunctionAddr(kSysFnLcdContrast), _value);
	}

	// ================================================================
	// System Program Mapping
	// ================================================================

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
} // namespace ol3s
} // namespace boss
