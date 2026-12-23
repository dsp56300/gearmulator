#include "wd1772_lite.hpp"

namespace ensoniq
{
bool Wd1772Lite::loadImage(const std::string& path, std::string& errorMessage)
{
    return m_image.load(path, errorMessage);
}

void Wd1772Lite::unloadImage()
{
    m_image.unload();
    m_sectorBuffer.clear();
    m_sectorBufferPos = 0;
    m_busy = false;
    m_drq = false;
}

void Wd1772Lite::setDriveActive(const bool active)
{
    m_driveActive = active;
}

void Wd1772Lite::setHead(const uint8_t head)
{
    m_head = static_cast<uint8_t>(head & 1);
}

uint8_t Wd1772Lite::read(const uint8_t reg)
{
    switch (reg & 0x03)
    {
    case 0:
    {
        uint8_t status = 0;
        if (!controllerReady())
            status |= 0x80; // Not Ready
        if (m_recordNotFound)
            status |= 0x10;
        if (m_drq)
            status |= 0x02;
        if (m_busy)
            status |= 0x01;
        return status;
    }
    case 1:
        return m_track;
    case 2:
        return m_sector;
    case 3:
    {
        if (!m_drq || m_sectorBufferPos >= m_sectorBuffer.size())
            return m_dataReg;

        const uint8_t value = m_sectorBuffer[m_sectorBufferPos++];
        m_dataReg = value;

        if (m_sectorBufferPos >= m_sectorBuffer.size())
        {
            if (m_multiRecord)
            {
                ++m_sector;
                if (!readNextSector())
                    finishCommand(true, false);
            }
            else
            {
                finishCommand(true, false);
            }
        }

        return value;
    }
    default:
        return 0xff;
    }
}

void Wd1772Lite::write(const uint8_t reg, const uint8_t value)
{
    switch (reg & 0x03)
    {
    case 0:
        executeCommand(value);
        break;
    case 1:
        m_track = value;
        break;
    case 2:
        m_sector = value;
        break;
    case 3:
        m_dataReg = value;
        break;
    }
}

bool Wd1772Lite::isActive() const
{
    return m_driveActive && (m_busy || m_drq);
}

void Wd1772Lite::executeCommand(const uint8_t command)
{
    m_lastCommand = command;
    m_recordNotFound = false;

    const uint8_t cmdType = static_cast<uint8_t>(command & 0xf0);
    if (cmdType == 0x80 || cmdType == 0x90)
    {
        m_multiRecord = (command & 0x10) != 0;
        m_busy = true;
        m_drq = false;

        if (!readNextSector())
        {
            finishCommand(false, true);
        }
        return;
    }

    if ((command & 0xf0) == 0xd0)
    {
        m_busy = false;
        m_drq = false;
        m_multiRecord = false;
        m_sectorBuffer.clear();
        m_sectorBufferPos = 0;
        return;
    }

    if ((command & 0xf0) == 0x00)
    {
        m_track = 0;
        finishCommand(true, false);
        return;
    }

    if ((command & 0xf0) == 0x10)
    {
        m_track = m_dataReg;
        finishCommand(true, false);
        return;
    }

    // Unsupported commands complete immediately.
    finishCommand(true, false);
}

bool Wd1772Lite::readNextSector()
{
    if (!controllerReady())
        return false;

    std::vector<uint8_t> sectorData;
    // Ensoniq VFX/SD-1 flat images use sector IDs 0..9 on each track.
    if (!m_image.readSectorByIndex(m_track, m_head, m_sector, 512, sectorData))
        return false;

    m_sectorBuffer = std::move(sectorData);
    m_sectorBufferPos = 0;
    m_drq = !m_sectorBuffer.empty();
    return m_drq;
}

void Wd1772Lite::finishCommand(const bool success, const bool recordNotFound)
{
    m_busy = false;
    m_drq = false;
    m_multiRecord = false;
    if (!success && recordNotFound)
        m_recordNotFound = true;
    m_sectorBuffer.clear();
    m_sectorBufferPos = 0;
}

bool Wd1772Lite::controllerReady() const
{
    // The VFX/SD-1 firmware probes readiness before (or while) toggling drive select.
    // Treat the drive as ready whenever media is present.
    return m_image.isLoaded();
}
}
