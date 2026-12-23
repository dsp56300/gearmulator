#pragma once

#include <cstdint>

// 14-segment VFD font.
// 96 entries: index = (ASCII char - 0x20), value = 16-bit segment pattern.
//
// Segment bits (matching MAME led14seg convention):
//   0:A  1:B  2:C  3:D  4:E  5:F  6:G1  7:G2
//   8:H  9:I  10:J  11:K  12:L  13:M  14:DP  15:UL
extern const uint16_t vfd_font[96];
