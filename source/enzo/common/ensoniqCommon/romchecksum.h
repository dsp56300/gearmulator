#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ensoniq::romchecksum
{
    struct Spec
    {
        const char* name;
        size_t size;
        uint32_t crc32;
    };

    uint32_t computeCrc32(const uint8_t* data, size_t size);
    const Spec* findSpec(std::string_view filename, std::span<const Spec> specs);
    bool validateBlob(std::string_view filename, const std::vector<uint8_t>& data, std::span<const Spec> specs, std::string& error);
    bool validatePacked(const std::vector<uint8_t>& packedData, size_t expectedSize, std::span<const Spec> specs, std::string& error);
}
