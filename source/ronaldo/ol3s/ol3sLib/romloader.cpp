#include "romloader.h"

#include <algorithm>

namespace boss
{
	namespace
	{
		// SE-70 firmware has shipped under both .bin (generic dump) and
		// .ic29 (chip-labelled) extensions. Scan both, and rely on the
		// Rom constructor to drop anything that isn't a valid SE-70 size.
		const char* const g_extensions[] = { ".bin", ".ic29" };
	}

	std::vector<Rom> Ol3sRomLoader::findROMs()
	{
		std::vector<Rom> roms;

		for (const auto* ext : g_extensions)
		{
			const auto files = synthLib::RomLoader::findFiles(ext, Rom::Size, Rom::Size);
			for (const auto& f : files)
			{
				Rom r(f);
				if (r.isValid())
					roms.push_back(std::move(r));
			}
		}

		std::sort(roms.begin(), roms.end(), [](const Rom& _a, const Rom& _b)
		{
			return _a.getName() < _b.getName();
		});

		return roms;
	}
}
