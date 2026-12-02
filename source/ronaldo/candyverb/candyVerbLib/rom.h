#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "sysex.h"

namespace candyVerbLib
{
	class Rom
	{
	public:
		static constexpr size_t Size = 0x8000;
		static constexpr size_t LaneSize = Size / 2; // a 27128 EPROM: A (IC33) holds the even bytes, B (IC30) the odd
		// Any 32 KiB image; a folder holding dep5_combined_1.6.bin, or the 1.6 image combined or as lanes under any
		// name; or one 1.6 lane file with the other next to it. Lanes and the 1.6 image are recognised by MD5.
		explicit Rom(const std::string& _path);
		explicit Rom(std::span<const uint8_t> _data); // exactly Size bytes
		const std::array<uint8_t, Size>& data() const { return m_data; }
		// Factory memory 0..98 (displayed 1-99): 1-29 as the firmware's factory reset writes them into battery RAM,
		// 30-99 as the factory chart gives them (they are not in the ROM; the factory reset leaves them alone).
		std::optional<sysex::Parameters> factoryMemory(size_t _memory) const;

		struct Found
		{
			std::vector<uint8_t> data;
			std::string name;
		};
		// Plugin ROM search in the synthLib::RomLoader paths: the stock 1.6 image as one 32 KiB file, or as the two
		// lane files (laneRom).
		static std::optional<Found> find();

	private:
		std::array<uint8_t, Size> m_data{};
	};
} // namespace candyVerbLib
