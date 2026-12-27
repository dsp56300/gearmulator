#pragma once

#include <cstdint>
#include <string>

#include <vector>

#include "novatypes.h"

namespace nova
{
	class Rom
	{
	public:
		Rom() = default;
		Rom(std::vector<uint8_t>&& _data, std::string _filename);

		const auto& data() const { return m_data; }
		const auto& filename() const { return m_filename; }

		bool isValid() const { return !m_data.empty(); }
		DeviceType getDeviceType() const;
		std::string getModelString() const;

		enum class PresetBankType : uint8_t
		{
			Program,
			Performance,
			DrumMap,
		};

		// One factory bank: its kind, its A-H letter and its presets (each already wrapped as a complete
		// sysex dump message).
		struct PresetBank
		{
			PresetBankType type = PresetBankType::Program;
			char letter = 'A';
			std::vector<std::vector<uint8_t>> presets;
		};

		// True if this ROM image carries a factory preset region (a full Sn2/Nova II flash image). OS-only
		// ROMs - e.g. a decoded OS-update image - return false, and the device boots with empty presets.
		bool hasFactoryPresets() const;

		// The first performance that the OS itself holds, with the programs of its eight parts, as the dumps the device
		// receives: main, arp and extended of the performance, main and extended of each part. An image without factory
		// presets has at least these. False if there is none.
		bool getOsPerformance(std::vector<uint8_t>& _dst) const;

		// Extract the factory presets stored in the ROM flash. On success _banks holds the 8 program banks
		// (A-H, 128 each, as 0x00 program dumps), the performance banks (A-B, 128 each, as 0x05 performance
		// dumps) and the factory drum maps (A-H, 50 drum programs each). Banks that were never flashed are
		// omitted. Returns false if this ROM has no recognizable factory preset region.
		bool getPresets(std::vector<PresetBank>& _banks) const;

		// Appends the factory programs a performance names for its parts, addressed to the part they belong to.
		// _perfData points at the performance data (its 20-byte header first), i.e. past the sysex header of a
		// 0x05 dump - it must hold a whole performance. A performance carries no programs of its own: on the
		// hardware a part pulls the program it names out of the synth's memory, so anything that loads a
		// performance has to do the same. False if no part could be resolved from this image.
		bool appendPerformancePartPrograms(std::vector<uint8_t>& _dst, const uint8_t* _perfData) const;

	private:
		// Appends the two dumps of one factory program - the 0x00 main from flash and its 0x1E extended record -
		// addressed to _buffer. False if this image has no such bank or slot.
		bool appendProgramDumps(std::vector<uint8_t>& _dst, size_t _bank, size_t _slot, uint8_t _buffer) const;

		std::vector<uint8_t> m_data;
		std::string m_filename;
	};
}
