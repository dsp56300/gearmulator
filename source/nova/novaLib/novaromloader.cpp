#include "novaromloader.h"

#include "novatypes.h"
#include "baseLib/filesystem.h"

#include <algorithm>

#include "novamiditypes.h"

#include "synthLib/midiToSysex.h"
#include "synthLib/midiTypes.h"

namespace nova
{
	// OS update message types (byte offset 7 in sysex)
	static constexpr uint8_t MsgOsStart = 0x7f;
	static constexpr uint8_t MsgOsPacket = 0x7e;
	static constexpr uint8_t MsgOsTerm = 0x7d;

	// Sysex header: F0 00 20 29 01 [product] 7F [type] ...
	static constexpr uint32_t HeaderSize = 8;

	// Each lump: 16 sysex bytes -> 14 decoded bytes
	static constexpr uint32_t LumpEncoded = 16;
	static constexpr uint32_t LumpDecoded = 14;
	static constexpr uint32_t LumpsPerPacket = 32;

	Rom RomLoader::findRom()
	{
		auto roms = findRoms();
		if(roms.empty())
			return {};
		return std::move(roms.front());
	}

	std::vector<Rom> RomLoader::findRoms()
	{
		// the ROM is 1MB, the Flash is 1.5MB (3*512KB).
		// During initial boot the ROM is copied to the first 1MB of the Flash if the version is outdated
		// The remaining 512kb of flash hold presets, they are not part of the ROM or any OS update
		// but have to be flashed separately. Valid presets are required for the demo track to work. Therefore,
		// flash contents come first, ROM contents after them. The flash of a Nova II (2*512KB) has the size of a ROM.
		constexpr auto flashSize = g_flashSize * g_flashCount;

		std::vector<Rom> roms;

		for (const auto size : {flashSize, g_romSize})
		{
			for (const auto& filename : synthLib::RomLoader::findFiles(".bin", size, size))
			{
				std::vector<uint8_t> data;
				if(baseLib::filesystem::readFile(data, filename) && isValidRom(data))
					roms.emplace_back(std::move(data), filename);
			}
		}

		// .mid files containing OS update sysex
		for (const auto& filename : synthLib::RomLoader::findFiles(".mid", 100 * 1024, 2048 * 1024))
		{
			std::vector<uint8_t> data;
			if(loadFromMidi(data, filename) && isValidRom(data))
				roms.emplace_back(std::move(data), filename);
		}

		return roms;
	}

	bool RomLoader::isValidRom(const std::vector<uint8_t>& _data)
	{
		const Rom rom(std::vector<uint8_t>(_data), {});

		if(rom.getModelString().find("NOVATION ") != 0)
			return false;

		// The Supernova and the Nova are different hardware, their firmware would never finish booting
		const auto type = rom.getDeviceType();
		return type == DeviceType::Sn2 || type == DeviceType::Sn2Kbd || type == DeviceType::Nova2;
	}

	bool RomLoader::loadFromMidi(std::vector<uint8_t>& _data, const std::string& _filename)
	{
		_data.clear();

		synthLib::SysexBufferList messages;
		if(!synthLib::MidiToSysex::extractSysexFromFile(messages, _filename))
			return false;

		std::vector<std::vector<uint8_t>> msgs;
		msgs.reserve(messages.size());
		for(auto& m : messages)
			msgs.emplace_back(m.begin(), m.end());

		return decodeSysex(_data, msgs);
	}

	bool RomLoader::decodeSysex(std::vector<uint8_t>& _data, const std::vector<std::vector<uint8_t>>& _messages)
	{
		// Collect data packets sorted by chunk counter
		struct Packet
		{
			uint16_t counter;
			const std::vector<uint8_t>* data;
		};

		std::vector<Packet> packets;

		for (const auto& msg : _messages)
		{
			if(msg.size() < HeaderSize + 10)
				continue;

			// Verify Novation manufacturer ID
			if(msg[1] != Sysex::ManufacturerA || msg[2] != Sysex::ManufacturerB || msg[3] != Sysex::ManufacturerC)
				continue;

			const auto msgType = msg[7];

			if(msgType != MsgOsPacket)
				continue;

			// Decode 14-bit chunk counter from bytes after header
			// Header: F0 [00 20 29] [01] [product] [7F] [type] [spare] [version] [beta] [spare14] [counter14] ...
			// Counter is at sysex offsets 13-14 (two 7-bit bytes -> 14-bit value)
			if(msg.size() < 16)
				continue;

			const uint16_t counter = static_cast<uint16_t>(msg[13]) | (static_cast<uint16_t>(msg[14]) << 7);
			packets.push_back({counter, &msg});
		}

		if(packets.empty())
			return false;

		// Sort by counter
		std::sort(packets.begin(), packets.end(), [](const Packet& a, const Packet& b)
		{
			return a.counter < b.counter;
		});

		// Decode each packet: after the 15-byte header (up to and including counter),
		// next 2 bytes are the lump count (14-bit), then 32 lumps of 16 bytes each
		uint32_t next = packets.front().counter;

		for (const auto& pkt : packets)
		{
			const auto& msg = *pkt.data;

			constexpr uint32_t dataStart = 17;

			// a fragment, or a packet that comes twice
			if(msg.size() < dataStart + LumpsPerPacket * LumpEncoded || pkt.counter < next)
				continue;

			// A file that lacks a packet would become an image that is shifted from there on
			if(pkt.counter != next)
				return false;
			++next;

			for (uint32_t lump = 0; lump < LumpsPerPacket; ++lump)
				decodeLump(_data, &msg[dataStart + lump * LumpEncoded]);
		}

		return !_data.empty();
	}

	bool RomLoader::decodeLump(std::vector<uint8_t>& _data, const uint8_t* _src)
	{
		// Novation 14-in-16 encoding: 8 pairs of 7-bit bytes produce
		// 14 decoded bytes via a rolling shift. First pair seeds lowbits,
		// then 7 iterations each read a pair, shift, combine with
		// overflow, and output 2 bytes in big-endian order.

		auto read14 = [](const uint8_t* p) -> uint32_t
		{
			return (p[0] & 0x7f) | ((p[1] & 0x7f) << 7);
		};

		uint32_t lowbits = read14(_src);

		for(uint32_t i = 0; i < 7; ++i)
		{
			const uint32_t shift = 14 - i * 2;
			const uint32_t val = (read14(_src + (i + 1) * 2) << shift) | lowbits;
			_data.push_back(static_cast<uint8_t>((val >> 8) & 0xff));
			_data.push_back(static_cast<uint8_t>(val & 0xff));
			lowbits = val >> 16;
		}

		return true;
	}
}
