#pragma once

#include <string>
#include <vector>

#include "soniqVxCore.hpp"
#include "synthLib/midiTypes.h"

namespace soniqVxLib
{
    struct Firmware;

    // A complete ROM set, packed: the parts its firmware has, in RomPart order
    class Rom
    {
    public:
        Rom() = default;
        Rom(std::vector<uint8_t> data, const Firmware& firmware);

        bool isValid() const;

        const std::vector<uint8_t>& getData() const { return m_data; }
        const std::string& getName() const;
        const Firmware* getFirmware() const { return m_firmware; }

        bool createRomSet(VFXMcu::RomSet& romSet) const;
        static bool createRomSet(VFXMcu::RomSet& romSet, const std::vector<uint8_t>& packedData);

        // The factory programs as single program dumps, in the firmware's ROM order
        std::vector<synthLib::SysexBuffer> getFactoryPrograms() const;

    private:
        std::vector<uint8_t> m_data;
        const Firmware* m_firmware = nullptr;
    };
}
