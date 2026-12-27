#include "novarom.h"

#include "novamiditypes.h"

#include <algorithm>
#include <cstring>

namespace nova
{
	namespace
	{
		// ROM identity string at offset 0x110, 32 bytes padded with spaces
		constexpr uint32_t IdentOffset = 0x110;
		constexpr uint32_t IdentSize = 32;

		// The layout of a flash image with factory presets. The factory set spans two of the three 512KB flash chips: program banks A-D sit at 0x80000, banks E-H
		// at 0x100000, each bank holding 128 raw 286-byte program-main records. The performance banks (128
		// raw 372-byte performance-main records each) follow bank D at 0xA3C00. Every region is already
		// 7-bit, i.e. the raw record IS the dump's data payload (name at byte 0), so wrapping only needs the
		// sysex frame.
		constexpr size_t FactoryBankSize         = 128;      // presets per bank (programs and performances alike)

		constexpr size_t FactoryProgramBankCount = 8;        // program banks A-H
		constexpr size_t FactoryProgramBanksLow  = 4;        // banks A-D live in the first region, E-H in the second
		constexpr size_t FactoryProgramStartLow  = 0x80000;  // banks A-D
		constexpr size_t FactoryProgramStartHigh = 0x100000; // banks E-H

		// The extended (0x1E) records of the programs, 88 bytes each, are in a region of their own that mirrors the
		// main layout (A-D low, E-H high). A program loads only as both of its dumps, so an image without that region
		// has no usable programs.
		constexpr size_t FactoryProgramExtLow    = 0x0C0000; // ext for banks A-D
		constexpr size_t FactoryProgramExtHigh   = 0x13B000; // ext for banks E-H

		constexpr size_t FactoryPerfBankCount    = 2;        // performance banks A and B
		constexpr size_t FactoryPerfStart        = 0xA3C00;

		// A performance's arp (0x1B) and extended (0x20) blocks are stored apart from its main: one record per
		// performance, the arp followed by the ext, bank A then B. The region lies between the per-program ext
		// region and drum map A. The ext holds each part's extended effects (distortion output, chorus extras, ...),
		// which the drum and arp performances rely on. A performance loads only as all three packets.
		constexpr size_t FactoryPerfArpExtStart  = 0xCB000;

		// A performance part names the program it plays by a bank byte and a slot. The bank byte counts from 5
		// for program bank A. Values below this are not program banks.
		constexpr uint8_t PerfPartProgramBankFirst = 5;

		const size_t ProgramRecordSize = Sysex::ProgramMainDataSize;                          // 286
		const size_t PerfRecordSize    = Sysex::PerfHdrSize + Sysex::PerfPartSize * Sysex::PerfPartCount; // 372
		const size_t ProgramExtRecordSize = Sysex::ProgramExtDataSize;                        // 88 (one per program)
		const size_t PerfArpRecordSize = Sysex::PerfArpSysexSize - Sysex::PerfDataStart - 1;  // 16
		const size_t PerfExtRecordSize = Sysex::PerfExtSysexSize - Sysex::PerfDataStart - 1;  // 464
		const size_t PerfArpExtRecordSize = PerfArpRecordSize + PerfExtRecordSize;           // 480

		// Factory drum maps. Each map is a "special bank of 50 Programs" - one drum per key, slot 049 holding
		// the map's shared FX. A drum program has the same 286-byte main as a normal program, but unlike normal
		// programs its 88-byte extended record is stored next to the mains - it carries the per-note tuning. Maps A-D
		// are stored as one [mains][exts] block, map H separately; E-G are unused.
		constexpr size_t DrumMapSlots      = 50;
		constexpr size_t DrumExtRecordSize = 88;

		struct FactoryDrumMap { char letter; size_t mainOffset; size_t extOffset; };
		constexpr FactoryDrumMap FactoryDrumMaps[] =
		{
			{'A', 0x0E9000, 0x0F6F70},
			{'B', 0x0EC7DC, 0x0F80A0},
			{'C', 0x0EFFB8, 0x0F91D0},
			{'D', 0x0F3794, 0x0FA300},
			{'H', 0x16E794, 0x175300},
		};

		// Wrap a raw record into a Novation sysex dump. Programs carry a buffer byte after the message type
		// (ProgramDataStart vs PerfDataStart), performances do not. Data is masked to 7 bits to stay a valid
		// sysex payload (a no-op for everything but a performance's part mute byte, see getPresets).
		std::vector<uint8_t> wrapDump(const uint8_t* _src, const size_t _size,
			const uint8_t _msgType, const bool _hasBuffer, const uint8_t _buffer)
		{
			std::vector<uint8_t> s;
			s.reserve(9 + _size + 1);
			s.push_back(0xf0);
			s.push_back(Sysex::ManufacturerA);
			s.push_back(Sysex::ManufacturerB);
			s.push_back(Sysex::ManufacturerC);
			s.push_back(Sysex::NovaFamily);
			s.push_back(static_cast<uint8_t>(SysexByte::SynthSn2Rack));
			s.push_back(0x00);			// global MIDI channel
			s.push_back(_msgType);
			if(_hasBuffer)
				s.push_back(_buffer);
			for(size_t i = 0; i < _size; ++i)
				s.push_back(_src[i] & 0x7f);
			s.push_back(0xf7);
			return s;
		}

		// A factory bank is present only if all its records fit inside the image and its first slot carries a
		// printable 16-char name. Erased banks (0xFF fill) and banks past the end of a smaller flash image are
		// therefore skipped instead of producing garbage presets or reading out of bounds.
		bool isValidBank(const std::vector<uint8_t>& _data, const size_t _offset, const size_t _recordSize,
			const size_t _count = FactoryBankSize)
		{
			if(_offset + _count * _recordSize > _data.size())
				return false;

			for(size_t i = 0; i < 16; ++i)
			{
				const auto c = _data[_offset + i];
				if(c < 32 || c >= 127)
					return false;
			}
			return true;
		}

		// A region of per-preset records beside the mains (program ext, performance arp/ext) is present if a bank of
		// them fits and its first record is real 7-bit data (erased flash reads as 0xFF).
		bool hasRecordRegion(const std::vector<uint8_t>& _data, const size_t _offset, const size_t _recordSize)
		{
			if(_offset + FactoryBankSize * _recordSize > _data.size())
				return false;
			for(size_t i = 0; i < _recordSize; ++i)
				if(_data[_offset + i] >= 0x80)
					return false;
			return true;
		}
	}

	Rom::Rom(std::vector<uint8_t>&& _data, std::string _filename)
	: m_data(std::move(_data))
	, m_filename(std::move(_filename))
	{
	}

	std::string Rom::getModelString() const
	{
		if(m_data.size() < IdentOffset + IdentSize)
			return {};

		std::string result(reinterpret_cast<const char*>(&m_data[IdentOffset]), IdentSize);

		// trim trailing spaces and nulls
		while(!result.empty() && (result.back() == ' ' || result.back() == '\0'))
			result.pop_back();

		return result;
	}

	DeviceType Rom::getDeviceType() const
	{
		const auto model = getModelString();

		if(model.find("S2 NOVA 4OCT KBD") != std::string::npos)
			return DeviceType::Nova2;
		if(model.find("S2 SUPERNOVA 5OCT KBD") != std::string::npos)
			return DeviceType::Sn2Kbd;
		if(model.find("S2 SUPERNOVA RACK") != std::string::npos)
			return DeviceType::Sn2;
		if(model.find("SUPERNOVA") != std::string::npos)
			return DeviceType::Sn1;
		if(model.find("NOVA") != std::string::npos)
			return DeviceType::Nova;

		return DeviceType::Invalid;
	}

	bool Rom::hasFactoryPresets() const
	{
		// The Sn2 (rack and keyboard) and the Nova II Keyboard share the same factory flash layout.
		const auto deviceType = getDeviceType();
		if(deviceType != DeviceType::Sn2 && deviceType != DeviceType::Sn2Kbd && deviceType != DeviceType::Nova2)
			return false;

		// Program bank A must look like a bank of named presets; otherwise this is an OS-only ROM (e.g. a
		// decoded OS update) without a factory preset region.
		return isValidBank(m_data, FactoryProgramStartLow, ProgramRecordSize);
	}

	bool Rom::getOsPerformance(std::vector<uint8_t>& _dst) const
	{
		// They are complete messages, the programs of the parts first
		struct Message
		{
			SysexMessageType type;
			size_t size;
		};
		std::vector<Message> messages;
		for(size_t i = 0; i < Sysex::PerfPartCount; ++i)
		{
			messages.push_back({SysexMessageType::ProgramDumpToBuffer, Sysex::ProgramMainSysexSize});
			messages.push_back({SysexMessageType::ProgramDumpExtended, Sysex::ProgramExtSysexSize});
		}
		messages.push_back({SysexMessageType::PerformanceDump, Sysex::PerfMainSysexSize});
		messages.push_back({SysexMessageType::PerformanceArpDump, Sysex::PerfArpSysexSize});
		messages.push_back({SysexMessageType::PerformanceDumpExtended, Sysex::PerfExtSysexSize});

		// Each is followed by one more byte
		size_t size = 0;
		for(const auto& m : messages)
			size += m.size + 1;

		for(size_t start = 0; start + size <= m_data.size(); ++start)
		{
			if(m_data[start] != 0xf0)
				continue;

			std::vector<uint8_t> dumps;
			auto pos = start;
			for(const auto& m : messages)
			{
				const auto* msg = &m_data[pos];
				if(!Sysex::isNovationHeader(msg, m.size) || msg[SysexIndex::MessageType] != static_cast<uint8_t>(m.type) || msg[m.size - 1] != 0xf7)
					break;
				if(std::any_of(msg + 1, msg + m.size - 1, [](const uint8_t _b) { return _b >= 0x80; }))
					break;
				dumps.insert(dumps.end(), msg, msg + m.size);
				pos += m.size + 1;
			}

			if(pos != start + size)
				continue;

			_dst.insert(_dst.end(), dumps.begin(), dumps.end());
			return true;
		}
		return false;
	}

	bool Rom::appendPerformancePartPrograms(std::vector<uint8_t>& _dst, const uint8_t* _perfData) const
	{
		bool any = false;

		for(uint8_t part = 0; part < Sysex::PerfPartCount; ++part)
		{
			const auto* p = _perfData + Sysex::PerfHdrSize + part * Sysex::PerfPartSize;
			const size_t programBank = p[PerfPartOffset::ProgramBank];

			// A part can also name a drum map or a user program, neither of which is in this image; such a
			// part keeps whatever program it already has.
			if(programBank >= PerfPartProgramBankFirst)
				any |= appendProgramDumps(_dst, programBank - PerfPartProgramBankFirst, p[PerfPartOffset::ProgramNumber], part);
		}

		return any;
	}

	bool Rom::appendProgramDumps(std::vector<uint8_t>& _dst, const size_t _bank, const size_t _slot, const uint8_t _buffer) const
	{
		if(_bank >= FactoryProgramBankCount || _slot >= FactoryBankSize)
			return false;

		// Banks A-D are stored contiguously from FactoryProgramStartLow, banks E-H from FactoryProgramStartHigh
		// (the factory presets span two of the three 512KB flash chips).
		const auto base = _bank < FactoryProgramBanksLow
			? FactoryProgramStartLow  +  _bank                           * FactoryBankSize * ProgramRecordSize
			: FactoryProgramStartHigh + (_bank - FactoryProgramBanksLow) * FactoryBankSize * ProgramRecordSize;

		if(!isValidBank(m_data, base, ProgramRecordSize))
			return false;

		// Each program's own 88-byte ext lives in the parallel ext region (A-D low, E-H high).
		const auto extBase = _bank < FactoryProgramBanksLow
			? FactoryProgramExtLow  +  _bank                           * FactoryBankSize * ProgramExtRecordSize
			: FactoryProgramExtHigh + (_bank - FactoryProgramBanksLow) * FactoryBankSize * ProgramExtRecordSize;

		// Both dumps are required - sending the main alone makes the device report a missing data packet and
		// the program does not load.
		if(!hasRecordRegion(m_data, extBase, ProgramExtRecordSize))
			return false;

		auto main = wrapDump(&m_data[base + _slot * ProgramRecordSize], ProgramRecordSize,
			static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer), true, _buffer);

		// A program received without bit 6 of byte 238 is taken for an older format and some of its values are
		// converted (DelaySync 10 becomes 4, for one), while a program the firmware loads from its own memory gets
		// the bit set and keeps them. The OS 2.0 factory programs carry it, together with bit 2 of byte 249 that
		// the firmware sets in both cases; banks A-D of some flash images have neither. Mark them as a recall does.
		main[Sysex::ProgramDataStart + 238] |= 0x40;
		main[Sysex::ProgramDataStart + 249] |= 0x04;
		const auto ext = wrapDump(&m_data[extBase + _slot * ProgramExtRecordSize], ProgramExtRecordSize,
			static_cast<uint8_t>(SysexMessageType::ProgramDumpExtended), true, _buffer);

		_dst.insert(_dst.end(), main.begin(), main.end());
		_dst.insert(_dst.end(), ext.begin(), ext.end());
		return true;
	}

	bool Rom::getPresets(std::vector<PresetBank>& _banks) const
	{
		if(!hasFactoryPresets())
			return false;

		// Program banks A-H, 128 programs each. Banks that were never flashed are skipped.
		for(size_t bank = 0; bank < FactoryProgramBankCount; ++bank)
		{
			std::vector<std::vector<uint8_t>> presets;

			for(size_t slot = 0; slot < FactoryBankSize; ++slot)
			{
				std::vector<uint8_t> preset;
				if(appendProgramDumps(preset, bank, slot, static_cast<uint8_t>(slot)))
					presets.emplace_back(std::move(preset));
			}

			if(presets.empty())
				continue;

			auto& dst = _banks.emplace_back();
			dst.type = PresetBankType::Program;
			dst.letter = static_cast<char>('A' + bank);
			dst.presets = std::move(presets);
		}

		// Performance banks, 128 performances each, following program bank D at FactoryPerfStart. The raw performance
		// MAIN (0x05) is followed by its arp (0x1B) and extended (0x20) blocks from their own region. All three are required - the 0x05 main alone stalls the H8 receiver
		// awaiting the 0x1B ("Missing data packet") and leaves it desynced, so every other performance load then
		// fails.
		//
		// Each part of a performance also names the program it plays, and the device loads those from flash when
		// it recalls a performance from its own memory. Receiving one as a dump does not do that, so the parts
		// would keep whatever they played before (BUG-10333). Append the programs the performance names,
		// addressed to their parts: the preset is then a complete arrangement that loads what a recall loads.
		// Banks that were never flashed (erased) are skipped.
		for(size_t bank = 0; bank < FactoryPerfBankCount; ++bank)
		{
			const auto base = FactoryPerfStart + bank * FactoryBankSize * PerfRecordSize;

			if(!isValidBank(m_data, base, PerfRecordSize))
				continue;

			const auto arpExtBase = FactoryPerfArpExtStart + bank * FactoryBankSize * PerfArpExtRecordSize;
			if(!hasRecordRegion(m_data, arpExtBase, PerfArpExtRecordSize))
				continue;

			auto& dst = _banks.emplace_back();
			dst.type = PresetBankType::Performance;
			dst.letter = static_cast<char>('A' + bank);
			for(size_t slot = 0; slot < FactoryBankSize; ++slot)
			{
				const auto off = base + slot * PerfRecordSize;
				auto preset = wrapDump(&m_data[off], PerfRecordSize,
					static_cast<uint8_t>(SysexMessageType::PerformanceDump), false, 0);

				// The part mute byte (header 19) keeps part 8 in bit 7, which a sysex byte cannot carry: the firmware
				// sends it as bit 6 of the performance flags (header 16) and takes it back from there. wrapDump drops
				// bit 7, so move it the way the firmware does, or part 8 of a performance that mutes it plays.
				if(m_data[off + 19] & 0x80)
					preset[Sysex::PerfDataStart + 16] |= 0x40;

				const auto* arpData = &m_data[arpExtBase + slot * PerfArpExtRecordSize];
				const auto* extData = arpData + PerfArpRecordSize;
				const auto arp = wrapDump(arpData, PerfArpRecordSize,
					static_cast<uint8_t>(SysexMessageType::PerformanceArpDump), false, 0);
				const auto ext = wrapDump(extData, PerfExtRecordSize,
					static_cast<uint8_t>(SysexMessageType::PerformanceDumpExtended), false, 0);
				preset.insert(preset.end(), arp.begin(), arp.end());
				preset.insert(preset.end(), ext.begin(), ext.end());

				appendPerformancePartPrograms(preset, &m_data[off]);

				dst.presets.emplace_back(std::move(preset));
			}
		}

		// Drum maps A-H, 50 drum programs each. A drum program is wrapped exactly like a normal program (0x00
		// main + 0x1E extended), its extended record is stored alongside the mains in flash. Only the flashed maps are emitted.
		for(const auto& map : FactoryDrumMaps)
		{
			if(!isValidBank(m_data, map.mainOffset, ProgramRecordSize, DrumMapSlots))
				continue;
			if(map.extOffset + DrumMapSlots * DrumExtRecordSize > m_data.size())
				continue;

			auto& dst = _banks.emplace_back();
			dst.type = PresetBankType::DrumMap;
			dst.letter = map.letter;
			for(size_t slot = 0; slot < DrumMapSlots; ++slot)
			{
				const auto buffer = static_cast<uint8_t>(slot);
				auto preset = wrapDump(&m_data[map.mainOffset + slot * ProgramRecordSize], ProgramRecordSize,
					static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer), true, buffer);
				const auto ext = wrapDump(&m_data[map.extOffset + slot * DrumExtRecordSize], DrumExtRecordSize,
					static_cast<uint8_t>(SysexMessageType::ProgramDumpExtended), true, buffer);
				preset.insert(preset.end(), ext.begin(), ext.end());
				dst.presets.emplace_back(std::move(preset));
			}
		}

		return true;
	}
}
