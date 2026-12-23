#pragma once

#include <vector>

#include "rom.h"
#include "synthLib/romLoader.h"

namespace soniqVxLib
{
    class RomLoader : synthLib::RomLoader
    {
    public:
        static Rom findROM();
        static std::vector<Rom> findROMs();
    };
}
