// V55 / V25 external bus: a flat 1 MiB space.  The board maps its RAM and
// ROM into the flat memory and its peripherals as devices; the core maps the
// on-chip SFR block (V55: FFE00h-FFFEFh, V25: the IDB-relocatable 512-byte
// block) itself.
#pragma once
#include "common/flatbus.hpp"
#include "common/le_device.hpp"
#include "cpu/v55/types.hpp"

namespace v55 {

using Bus = emu::FlatBus<20, true>;
constexpr u32 kAddrMask = 0xFFFFF;

}  // namespace v55
