#include "romchecksum.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>

namespace ensoniq::romchecksum
{
    namespace
    {
        std::string toLower(std::string_view text)
        {
            std::string out(text);
            std::transform(out.begin(), out.end(), out.begin(), [](const unsigned char c)
            {
                return static_cast<char>(std::tolower(c));
            });
            return out;
        }

        bool validateRaw(const Spec& spec, const uint8_t* data, const size_t size, std::string& error)
        {
            if (size != spec.size)
            {
                std::array<char, 160> msg{};
                std::snprintf(msg.data(), msg.size(), "size mismatch: expected %zu bytes, got %zu bytes", spec.size, size);
                error = msg.data();
                return false;
            }

            const uint32_t crc = computeCrc32(data, size);
            if (crc != spec.crc32)
            {
                std::array<char, 192> msg{};
                std::snprintf(msg.data(), msg.size(), "checksum mismatch: expected CRC32 %08x, got %08x", spec.crc32, crc);
                error = msg.data();
                return false;
            }

            error.clear();
            return true;
        }
    }

    uint32_t computeCrc32(const uint8_t* data, const size_t size)
    {
        uint32_t crc = 0xffffffffu;
        for (size_t i = 0; i < size; ++i)
        {
            crc ^= data[i];
            for (uint32_t bit = 0; bit < 8; ++bit)
            {
                const uint32_t mask = 0u - (crc & 1u);
                crc = (crc >> 1u) ^ (0xedb88320u & mask);
            }
        }
        return ~crc;
    }

    const Spec* findSpec(const std::string_view filename, const std::span<const Spec> specs)
    {
        const std::string key = toLower(filename);
        for (const auto& spec : specs)
        {
            if (key == spec.name)
                return &spec;
        }
        return nullptr;
    }

    bool validateBlob(const std::string_view filename, const std::vector<uint8_t>& data, const std::span<const Spec> specs, std::string& error)
    {
        const Spec* spec = findSpec(filename, specs);
        if (!spec)
        {
            error = "unknown ROM file";
            return false;
        }
        return validateRaw(*spec, data.data(), data.size(), error);
    }

    bool validatePacked(const std::vector<uint8_t>& packedData, const size_t expectedSize, const std::span<const Spec> specs, std::string& error)
    {
        if (packedData.size() != expectedSize)
        {
            std::array<char, 160> msg{};
            std::snprintf(msg.data(), msg.size(), "packed ROM size mismatch: expected %zu bytes, got %zu bytes", expectedSize, packedData.size());
            error = msg.data();
            return false;
        }

        size_t offset = 0;
        for (const auto& spec : specs)
        {
            std::string fileError;
            const uint8_t* chunk = packedData.data() + offset;
            if (!validateRaw(spec, chunk, spec.size, fileError))
            {
                error = std::string(spec.name) + ": " + fileError;
                return false;
            }
            offset += spec.size;
        }

        error.clear();
        return true;
    }
}
