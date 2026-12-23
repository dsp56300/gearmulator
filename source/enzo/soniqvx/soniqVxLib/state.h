#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace soniqVxLib
{
    class State
    {
    public:
        struct PersistedData
        {
            std::vector<uint8_t> currentProgramDump;
            std::optional<int16_t> masterTune;
            std::optional<int16_t> bendRange;
            std::optional<int16_t> masterVolume;
        };

        static std::vector<uint8_t> serialize(const PersistedData& data);
        static bool deserialize(PersistedData& data, const std::vector<uint8_t>& state);
    };
}
