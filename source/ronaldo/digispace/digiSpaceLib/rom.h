#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include "patch.h"

namespace digiSpaceLib
{
	// 32 KiB firmware, stored as two 16 KiB EPROM lanes: "A" holds the even bytes, "B" the odd ones.
	class Rom
	{
	public:
		static constexpr size_t Size = 0x8000;
		static constexpr size_t LaneSize = Size / 2;
		// Any 32 KiB image; a folder holding re3_combined_1.0.0.bin, or a known image combined or as lanes under any
		// name; or one lane file of a known image with the other next to it. Lanes and images are recognised by MD5
		// (candyVerbLib::laneRom).
		explicit Rom(const std::string& _path);
		explicit Rom(std::span<const uint8_t> _data); // a combined image, exactly Size bytes
		const std::array<uint8_t, Size>& data() const { return m_data; }
		static constexpr size_t FactoryMemoryCount = 25;
		std::optional<Patch> factoryMemory(size_t _index) const;
		bool isDigiSpace() const; // carries the boot banner "< RE-3 >"

		struct Found
		{
			std::vector<uint8_t> data; // combined
			std::string name;
		};
		// Plugin ROM search in the synthLib::RomLoader paths: a known image, combined or as its A/B lane pair.
		static std::optional<Found> find();

	private:
		std::array<uint8_t, Size> m_data{};
	};
} // namespace digiSpaceLib
