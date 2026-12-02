#include "srv330patch.h"

#include <algorithm>
#include <cstring>

namespace sxxLib
{
namespace srv330
{
	std::optional<int16_t> ProgramBlock::valueOf(ParamNumber _p) const
	{
		for (const auto& s : slots)
			if (s.number == _p)
				return s.value;
		return std::nullopt;
	}

	bool ProgramBlock::setValue(ParamNumber _p, int16_t _value)
	{
		for (auto& s : slots)
		{
			if (s.number == _p)
			{
				s.value = _value;
				return true;
			}
		}
		slots.push_back({_p, _value});
		return false;
	}

	std::optional<ProgramBlock> decodeProgramBlock(const uint8_t* _data, std::size_t _size)
	{
		if (_data == nullptr)
			return std::nullopt;
		if (_size < kProgramParamBase + kProgramParamSlotSize)	// must reach at least the first slot
			return std::nullopt;

		ProgramBlock out;
		out.name = unpackProgramName(_data + kProgramNameStart);
		out.algorithm = static_cast<Algorithm>(unpackNibble8(_data + kProgramAlgorithmNumber));

		out.slots.reserve(16);

		for (std::size_t i = 0; i < kProgramParamSlotCount; ++i)
		{
			const std::size_t slotOffset = kProgramParamBase + i * kProgramParamSlotSize;
			if (slotOffset + kProgramParamSlotSize > _size)
				break;

			const auto raw = unpackNibble8(_data + slotOffset);
			if (raw == static_cast<uint8_t>(ParamNumber::EndOfParameterList))
				break;

			ProgramBlock::Slot slot;
			slot.number = static_cast<ParamNumber>(raw);
			slot.value  = unpackNibble16(_data + slotOffset + 2);
			out.slots.push_back(slot);
		}

		return out;
	}

	std::vector<uint8_t> encodeProgramBlock(const ProgramBlock& _block)
	{
		std::vector<uint8_t> out(kProgramBlockStride, 0);

		uint8_t nameBuf[kProgramNameSize];
		packProgramName(_block.name, nameBuf);
		std::memcpy(out.data() + kProgramNameStart, nameBuf, sizeof nameBuf);

		packNibble8(static_cast<uint8_t>(_block.algorithm), out.data() + kProgramAlgorithmNumber);

		const std::size_t usable = std::min<std::size_t>(_block.slots.size(), kProgramParamSlotCount);
		for (std::size_t i = 0; i < usable; ++i)
		{
			const auto& slot = _block.slots[i];
			const std::size_t slotOffset = kProgramParamBase + i * kProgramParamSlotSize;
			packNibble8(static_cast<uint8_t>(static_cast<uint16_t>(slot.number) & 0xFF), out.data() + slotOffset);
			packNibble16(slot.value, out.data() + slotOffset + 2);
		}

		// Terminator — firmware stops reading at EndOfParameterList.
		if (usable < kProgramParamSlotCount)
		{
			const std::size_t termOffset = kProgramParamBase + usable * kProgramParamSlotSize;
			packNibble8(static_cast<uint8_t>(ParamNumber::EndOfParameterList), out.data() + termOffset);
		}

		return out;
	}

	std::vector<Buffer> buildProgramWrite(uint8_t _deviceId, uint8_t _programIndex, const ProgramBlock& _block)
	{
		const auto bytes = encodeProgramBlock(_block);
		const uint32_t base = kAddrIndividualPrograms
		                    + static_cast<uint32_t>(_programIndex) * kProgramBlockStride;
		return buildDataSetSegments(_deviceId, base, bytes.data(), bytes.size());
	}

	std::vector<Buffer> writeActiveEditBuffer(uint8_t _deviceId, const ProgramBlock& _block)
	{
		// Same on-the-wire program-block encoding as buildProgramWrite, just addressed
		// at the plugin-internal Active Edit Buffer instead of a user slot. The device
		// wrapper reassembles the segments and loads the block into the live edit buffer.
		const auto bytes = encodeProgramBlock(_block);
		return buildDataSetSegments(_deviceId, kAddrActiveEditBuffer, bytes.data(), bytes.size());
	}

	// ================================================================
	// ROM format ↔ ProgramBlock
	// ================================================================

	std::size_t romPatchSize(const DeviceType _type)
	{
		switch (_type)
		{
		case DeviceType::Sde:	return 0x0DD;	// 20 + 67 slots
		case DeviceType::Sdx:	return 0x110;	// 20 + 84 slots
		default:				return kRomPatchSize;
		}
	}

	std::size_t userProgramCount(const DeviceType _type)
	{
		switch (_type)
		{
		case DeviceType::Sde:
		case DeviceType::Sdx:	return 200;
		default:				return kProgramCount;	// SRV-330: 100
		}
	}

	std::optional<ProgramBlock> decodeRomPatch(const uint8_t* _rom, std::size_t _size)
	{
		if (_rom == nullptr || _size < kRomHeaderSize + kRomSlotSize)
			return std::nullopt;

		ProgramBlock out;
		out.romSize = _size;

		// Name: read up to kRomNameSize bytes, stop at first null.
		out.name.reserve(kRomNameSize);
		for (std::size_t i = 0; i < kRomNameSize; ++i)
		{
			const uint8_t c = _rom[i];
			if (c == 0)
				break;
			out.name.push_back(static_cast<char>(c));
		}

		out.algorithm = static_cast<Algorithm>(_rom[kRomAlgorithmByte]);

		// Slots: 3-byte tuples from kRomHeaderSize, terminated by 0xFF. How many fit
		// is what distinguishes the three devices - the loop is bounded by _size, not
		// by the SRV-330's slot count.
		out.slots.reserve(32);
		for (std::size_t i = 0; ; ++i)
		{
			const std::size_t offset = kRomHeaderSize + i * kRomSlotSize;
			if (offset + kRomSlotSize > _size)
				break;

			const uint8_t num = _rom[offset];
			if (num == static_cast<uint8_t>(ParamNumber::EndOfParameterList))
				break;

			const auto lo = static_cast<uint16_t>(_rom[offset + 1]);
			const auto hi = static_cast<uint16_t>(_rom[offset + 2]);
			const auto value = static_cast<int16_t>(lo | (hi << 8));

			out.slots.push_back({static_cast<ParamNumber>(num), value});
		}

		return out;
	}

	std::vector<uint8_t> encodeRomPatch(const ProgramBlock& _block)
	{
		std::vector<uint8_t> out(_block.romSize, 0);
		const std::size_t slotCount = (out.size() - kRomHeaderSize) / kRomSlotSize;

		// Name: copy up to kRomNameSize bytes. Bytes 17 and 19 stay 0 (reserved);
		// byte 18 holds the algorithm number.
		const std::size_t nameLen = std::min(_block.name.size(), kRomNameSize);
		for (std::size_t i = 0; i < nameLen; ++i)
			out[i] = static_cast<uint8_t>(_block.name[i]);

		out[kRomAlgorithmByte] = static_cast<uint8_t>(_block.algorithm);

		// Slots: reserve one entry for the terminator.
		const std::size_t usable = std::min<std::size_t>(_block.slots.size(),
		                                                 slotCount > 0 ? slotCount - 1 : 0);
		for (std::size_t i = 0; i < usable; ++i)
		{
			const auto& s = _block.slots[i];
			const std::size_t offset = kRomHeaderSize + i * kRomSlotSize;
			const auto v = static_cast<uint16_t>(s.value);
			out[offset + 0] = static_cast<uint8_t>(static_cast<uint16_t>(s.number) & 0xFF);
			out[offset + 1] = static_cast<uint8_t>( v       & 0xFF);
			out[offset + 2] = static_cast<uint8_t>((v >> 8) & 0xFF);
		}

		// Terminator (two trailing value bytes stay 0 from the initial fill).
		const std::size_t termOffset = kRomHeaderSize + usable * kRomSlotSize;
		if (termOffset < out.size())
			out[termOffset] = static_cast<uint8_t>(ParamNumber::EndOfParameterList);

		return out;
	}
} // namespace srv330
} // namespace sxxLib
