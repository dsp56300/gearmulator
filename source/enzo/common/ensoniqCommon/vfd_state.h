#pragma once

#include "vfd_font.h"
#include "vfxpanel_device.hpp"

#include <cstdint>

namespace ensoniq::vfd
{
inline uint16_t segmentsFromState(const uint8_t c, const uint8_t attr, const bool blinkOn)
{
    const auto charSegs = vfd_font[c < 96 ? c : 0];

    if ((attr & VFXPanelDevice::AT_BLINK) != 0 && !blinkOn)
    {
        if ((attr & VFXPanelDevice::AT_UNDERLINE) != 0)
            return charSegs;
        return 0;
    }

    auto segs = charSegs;
    if ((attr & VFXPanelDevice::AT_UNDERLINE) != 0)
        segs = static_cast<uint16_t>(segs | 0x8000);
    return segs;
}
} // namespace ensoniq::vfd
