#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "soniqVxCore.hpp"

namespace soniqVxLib
{
    // The ROM chips of a set. A packed ROM blob holds the parts a firmware has, in this order
    enum class RomPart
    {
        OsHi,
        OsLo,
        WaveU34,
        WaveU35,
        Nibbles,
        WaveU37,
        WaveU38,

        Count
    };

    constexpr size_t kRomPartCount = static_cast<size_t>(RomPart::Count);

    // A ROM image recognized by its size and CRC32. The name is the one MAME and most dumps use, for messages only:
    // files are matched by content, whatever they are called
    struct KnownImage
    {
        RomPart part;
        size_t size;
        uint32_t crc32;
        const char* name;
    };

    // Factory programs stored as raw program blocks, count of them from offset in one of the OS EPROMs
    struct ProgramTableSegment
    {
        RomPart part;
        uint32_t offset;
        uint32_t count;
    };

    // One OS version and the ROM set it needs
    struct Firmware
    {
        std::string name;   // shown in the firmware selector and saved with the plugin state
        FirmwareTraits traits;
        std::array<uint32_t, kRomPartCount> images; // CRC32 per part, 0 for a part this model does not have
        std::vector<ProgramTableSegment> programs;
        // what the OS offers, measured by setting each value over SysEx and reading the program back: the SD-1 has
        // the most waves, newer OS versions of a model add effects
        uint32_t waveCount;
        uint32_t effectCount;
    };

    const char* getModelName(Model _model);

    namespace firmware
    {
        const std::vector<KnownImage>& knownImages();

        // newest first, the first one is the default
        const std::vector<Firmware>& firmwares();

        // True if a file of this size can be a known image, so that a scan reads only those
        bool isImageSize(size_t _size);

        const KnownImage* identify(const uint8_t* _data, size_t _size);
        const KnownImage* identify(const std::vector<uint8_t>& _data);
        const KnownImage* findImage(uint32_t _crc32);

        // Turns a known bad dump into the image it was taken from, in place. False if _data is no such dump
        bool repairBadDump(std::vector<uint8_t>& _data);

        size_t getPackedSize(const Firmware& _firmware);
        // the offset of a part in the packed blob, or the packed size if the firmware has no such part
        size_t getPartOffset(const Firmware& _firmware, RomPart _part);
        size_t getPartSize(const Firmware& _firmware, RomPart _part);

        // The firmware a packed blob belongs to, recognized by the OS hi image at its start, after checking every
        // part. Nullptr and an error if the blob is not a complete known set
        const Firmware* identifyPacked(const std::vector<uint8_t>& _packedData, std::string& _error);
    }
}
