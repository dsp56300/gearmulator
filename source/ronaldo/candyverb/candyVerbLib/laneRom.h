#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "baseLib/md5.h"

// The 8097 firmware of the DEP-5 and the RE-3: 32 KiB in two 16 KiB 27128 EPROMs, lane A holding the even bytes and
// lane B the odd ones. Dumps come as one combined file or as the two lanes, named any way, so every file is recognised
// by its MD5.
namespace candyVerbLib::laneRom
{
	constexpr size_t Size = 0x8000;
	constexpr size_t LaneSize = Size / 2;
	using Image = std::array<uint8_t, Size>;

	struct Known
	{
		baseLib::MD5 combined, laneA, laneB;
	};

	struct Found
	{
		Image data;
		std::string name; // the combined file, or lane A
	};

	Image interleave(std::span<const uint8_t> _even, std::span<const uint8_t> _odd);

	// The first known image among _files: a combined file, or lane A and lane B of the same image.
	std::optional<Found> find(const std::vector<std::string>& _files, std::span<const Known> _known);
	// The same in the synthLib::RomLoader paths.
	std::optional<Found> find(std::span<const Known> _known);
	// A lane file, with the other lane of its image in the same folder.
	std::optional<Found> loadLane(const std::string& _path, std::span<const Known> _known);
} // namespace candyVerbLib::laneRom
