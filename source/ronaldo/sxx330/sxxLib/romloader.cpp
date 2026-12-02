#include "romloader.h"

#include <algorithm>

namespace sxxLib
{
	std::vector<Rom> RomLoader::findROMs()
	{
		const auto files = synthLib::RomLoader::findFiles(".bin", Rom::RomSize, Rom::RomSize);
		std::vector<Rom> roms;
		roms.reserve(files.size());
		for (const auto &f : files)
			roms.emplace_back(f);
		std::sort(roms.begin(), roms.end(), [](const Rom &a, const Rom &b) 
		{
			return a.getDeviceType() < b.getDeviceType();
		});
		return roms;
	}
}
