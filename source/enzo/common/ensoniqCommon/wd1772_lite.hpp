#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "floppy_image.hpp"

namespace ensoniq
{
class Wd1772Lite
{
public:
    bool loadImage(const std::string& path, std::string& errorMessage);
    void unloadImage();

    void setDriveActive(bool active);
    void setHead(uint8_t head);
    bool hasMedia() const { return m_image.isLoaded(); }

    uint8_t read(uint8_t reg);
    void write(uint8_t reg, uint8_t value);

    bool isActive() const;

private:
    void executeCommand(uint8_t command);
    bool readNextSector();
    void finishCommand(bool success, bool recordNotFound);
    bool controllerReady() const;

    FloppyImage m_image;
    uint8_t m_track = 0;
    uint8_t m_sector = 1;
    uint8_t m_dataReg = 0;
    uint8_t m_head = 0;
    bool m_driveActive = false;

    uint8_t m_lastCommand = 0;
    bool m_multiRecord = false;

    bool m_busy = false;
    bool m_drq = false;
    bool m_recordNotFound = false;

    std::vector<uint8_t> m_sectorBuffer;
    size_t m_sectorBufferPos = 0;
};
}
