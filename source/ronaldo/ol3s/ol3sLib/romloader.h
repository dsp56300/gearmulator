#pragma once

#include "rom.h"

#include "synthLib/romLoader.h"

#include <vector>

namespace boss
{
	// Scans the standard synthLib::RomLoader search paths for SE-70 firmware
	// images. Looks for any file with one of the accepted extensions and a
	// valid SE-70 ROM size (256 KiB / 512 KiB / 1 MiB).
	class Ol3sRomLoader : synthLib::RomLoader
	{
	public:
		static std::vector<Rom> findROMs();
	};
}
