#include "floppy_image.hpp"

#include "baseLib/filesystem.h"

#include <utility>

namespace ensoniq
{
bool FloppyImage::load(const std::string& path, std::string& errorMessage)
{
    unload();

    std::vector<uint8_t> data;
    if (!baseLib::filesystem::readFile(data, path))
    {
        errorMessage = "Could not open floppy image file";
        return false;
    }

    // The largest container is an HFE, about three times the size of its disk
    constexpr size_t maxSize = 16 * 1024 * 1024;
    if (data.size() > maxSize)
    {
        errorMessage = "Unsupported floppy image size";
        return false;
    }
    return load(std::move(data), errorMessage);
}

bool FloppyImage::load(std::vector<uint8_t> data, std::string& errorMessage)
{
    unload();

    if (data.empty())
    {
        errorMessage = "Floppy image is empty";
        return false;
    }

    samplerLib::FloppyGeometry geometry;
    std::string container;
    if (!samplerLib::decodeFloppy(data, geometry, container, errorMessage))
        return false;

    if (!geometry.isValid() || geometry.sectorSize != 512)
    {
        errorMessage = "Unsupported floppy image size";
        return false;
    }
    // The disks these machines format number their sectors from 0
    if (container == "HFE" && geometry.firstSector != 0)
    {
        errorMessage = "HFE sector IDs do not match the track geometry";
        return false;
    }

    m_data = std::move(data);
    m_geometry = geometry;
    return true;
}

void FloppyImage::unload()
{
    m_data.clear();
    m_geometry = {};
}

bool FloppyImage::readSector(const uint8_t cylinder, const uint8_t head, const uint8_t sector, const uint16_t sectorSize, std::vector<uint8_t>& out) const
{
    out.clear();
    return sector >= 1 && readSectorByIndex(cylinder, head, static_cast<uint8_t>(sector - 1), sectorSize, out);
}

bool FloppyImage::readSectorByIndex(const uint8_t cylinder, const uint8_t head, const uint8_t sectorIndex, const uint16_t sectorSize, std::vector<uint8_t>& out) const
{
    out.clear();

    const auto& g = m_geometry;
    if (!isLoaded() || cylinder >= g.tracks || head >= g.heads || sectorIndex >= g.sectors || sectorSize != g.sectorSize)
        return false;

    const auto lba = (static_cast<size_t>(cylinder) * g.heads + head) * g.sectors + sectorIndex;
    const auto begin = m_data.begin() + static_cast<std::ptrdiff_t>(lba * g.sectorSize);
    out.assign(begin, begin + g.sectorSize);
    return true;
}
}
