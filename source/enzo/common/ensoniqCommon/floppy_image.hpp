#pragma once

#include "samplerLib/container.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ensoniq
{
// A floppy for the disk controllers: any image samplerLib can decode, with sectors of 512 bytes
class FloppyImage
{
public:
    bool load(const std::string& path, std::string& errorMessage);
    bool load(std::vector<uint8_t> data, std::string& errorMessage);
    void unload();

    bool isLoaded() const { return !m_data.empty(); }
    bool isTwoSided() const { return m_geometry.heads > 1; }
    bool isHighDensity() const { return m_geometry.sectors >= 15; }
    uint16_t getTrackCount() const { return m_geometry.tracks; }
    uint8_t getHeadCount() const { return m_geometry.heads; }
    uint8_t getSectorsPerTrack() const { return m_geometry.sectors; }
    const std::vector<uint8_t>& data() const { return m_data; }

    bool readSector(uint8_t cylinder, uint8_t head, uint8_t sector, uint16_t sectorSize, std::vector<uint8_t>& out) const;
    bool readSectorByIndex(uint8_t cylinder, uint8_t head, uint8_t sectorIndex, uint16_t sectorSize, std::vector<uint8_t>& out) const;

private:
    std::vector<uint8_t> m_data;
    samplerLib::FloppyGeometry m_geometry;
};
}
