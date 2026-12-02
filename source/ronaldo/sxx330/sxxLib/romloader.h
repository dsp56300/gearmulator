#pragma once

#include <vector>

#include "rom.h"

#include "synthLib/romLoader.h"

namespace sxxLib
{
	class RomLoader : synthLib::RomLoader
	{
	public:
		static std::vector<Rom> findROMs();
	};
}
