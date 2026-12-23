#include "state.h"

#include <algorithm>
#include <array>

namespace soniqVxLib
{
    namespace
    {
        constexpr std::array<uint8_t, 4> g_magic = {'V', 'F', 'X', '2'};
        constexpr uint32_t g_version = 2;
        constexpr uint8_t g_flagProgramDump = 1 << 0;
        constexpr uint8_t g_flagMasterTune = 1 << 1;
        constexpr uint8_t g_flagBendRange = 1 << 2;
        constexpr uint8_t g_flagMasterVolume = 1 << 3;

        void writeUint32(std::vector<uint8_t>& data, const uint32_t value)
        {
            data.push_back(static_cast<uint8_t>(value & 0xff));
            data.push_back(static_cast<uint8_t>((value >> 8) & 0xff));
            data.push_back(static_cast<uint8_t>((value >> 16) & 0xff));
            data.push_back(static_cast<uint8_t>((value >> 24) & 0xff));
        }

        bool readUint32(uint32_t& value, const std::vector<uint8_t>& data, const size_t offset)
        {
            if ((offset + 4) > data.size())
                return false;

            value =
                static_cast<uint32_t>(data[offset + 0]) |
                (static_cast<uint32_t>(data[offset + 1]) << 8) |
                (static_cast<uint32_t>(data[offset + 2]) << 16) |
                (static_cast<uint32_t>(data[offset + 3]) << 24);
            return true;
        }

        void writeInt16(std::vector<uint8_t>& data, const int16_t value)
        {
            const auto uv = static_cast<uint16_t>(value);
            data.push_back(static_cast<uint8_t>(uv & 0xff));
            data.push_back(static_cast<uint8_t>((uv >> 8) & 0xff));
        }

        bool readInt16(int16_t& value, const std::vector<uint8_t>& data, const size_t offset)
        {
            if ((offset + 2) > data.size())
                return false;

            const auto uv = static_cast<uint16_t>(
                static_cast<uint16_t>(data[offset + 0]) |
                (static_cast<uint16_t>(data[offset + 1]) << 8));
            value = static_cast<int16_t>(uv);
            return true;
        }
    }

    std::vector<uint8_t> State::serialize(const PersistedData& data)
    {
        std::vector<uint8_t> raw;
        uint8_t flags = 0;

        if (!data.currentProgramDump.empty())
            flags |= g_flagProgramDump;
        if (data.masterTune.has_value())
            flags |= g_flagMasterTune;
        if (data.bendRange.has_value())
            flags |= g_flagBendRange;
        if (data.masterVolume.has_value())
            flags |= g_flagMasterVolume;

        raw.reserve(g_magic.size() + 5 + data.currentProgramDump.size());
        raw.insert(raw.end(), g_magic.begin(), g_magic.end());
        writeUint32(raw, g_version);
        raw.push_back(flags);

        if ((flags & g_flagMasterTune) != 0)
            writeInt16(raw, *data.masterTune);
        if ((flags & g_flagBendRange) != 0)
            writeInt16(raw, *data.bendRange);
        if ((flags & g_flagMasterVolume) != 0)
            writeInt16(raw, *data.masterVolume);
        if ((flags & g_flagProgramDump) != 0)
        {
            writeUint32(raw, static_cast<uint32_t>(data.currentProgramDump.size()));
            raw.insert(raw.end(), data.currentProgramDump.begin(), data.currentProgramDump.end());
        }

        return raw;
    }

    bool State::deserialize(PersistedData& data, const std::vector<uint8_t>& state)
    {
        constexpr size_t headerSize = g_magic.size() + 4 + 1;

        if (state.size() < headerSize)
            return false;

        if (!std::equal(g_magic.begin(), g_magic.end(), state.begin()))
            return false;

        uint32_t version = 0;
        if (!readUint32(version, state, 4))
            return false;
        if (version < 1 || version > g_version)
            return false;

        const uint8_t knownFlags = g_flagProgramDump | g_flagMasterTune | g_flagBendRange
            | (version >= 2 ? g_flagMasterVolume : 0);

        const auto flags = state[8];
        if ((flags & ~knownFlags) != 0)
            return false;

        PersistedData parsed;
        size_t offset = headerSize;

        if ((flags & g_flagMasterTune) != 0)
        {
            int16_t value = 0;
            if (!readInt16(value, state, offset))
                return false;
            parsed.masterTune = value;
            offset += 2;
        }

        if ((flags & g_flagBendRange) != 0)
        {
            int16_t value = 0;
            if (!readInt16(value, state, offset))
                return false;
            parsed.bendRange = value;
            offset += 2;
        }

        if ((flags & g_flagMasterVolume) != 0)
        {
            int16_t value = 0;
            if (!readInt16(value, state, offset))
                return false;
            parsed.masterVolume = value;
            offset += 2;
        }

        if ((flags & g_flagProgramDump) != 0)
        {
            uint32_t dumpSize = 0;
            if (!readUint32(dumpSize, state, offset))
                return false;
            offset += 4;

            if ((offset + dumpSize) > state.size())
                return false;

            parsed.currentProgramDump.assign(
                state.begin() + static_cast<std::ptrdiff_t>(offset),
                state.begin() + static_cast<std::ptrdiff_t>(offset + dumpSize));
            offset += dumpSize;
        }

        if (offset != state.size())
            return false;

        data = std::move(parsed);
        return true;
    }
}
