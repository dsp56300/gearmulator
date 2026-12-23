#pragma once

#include <cstdint>

namespace ensoniq::vfd
{
struct Rgb
{
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

struct MaskBuildParams
{
    int pad = 4;
    int blurRadius = 3;
    int coreSubtractDivisor = 3;
};

struct RenderStyle
{
    Rgb background{};
    Rgb segmentOn{};
    Rgb segmentOff{};
    MaskBuildParams mask{};

    // SDL compositing scales
    uint8_t glowScale = 130;
    uint8_t coreScale = 235;
    uint8_t offCoreScale = 235;

    // JUCE tint alphas
    uint8_t juceCoreOnAlpha = 240;
    uint8_t juceCoreOffAlpha = 235;
    uint8_t juceGlowAlpha = 107;
};

inline constexpr RenderStyle kStandaloneStyle{
    {0x10, 0x12, 0x14},
    {0x73, 0xff, 0xee},
    {0x0f, 0x1a, 0x17},
    {4, 3, 3},
    130,
    235,
    235,
    240,
    235,
    107
};

inline constexpr RenderStyle kPluginStyle{
    {0x10, 0x12, 0x14},
    {0x73, 0xff, 0xee},
    {0x0f, 0x1a, 0x17},
    {6, 5, 3},
    130,
    235,
    235,
    240,
    235,
    107
};
} // namespace ensoniq::vfd
