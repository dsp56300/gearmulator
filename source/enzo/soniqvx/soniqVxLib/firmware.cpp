#include "firmware.h"

#include <algorithm>
#include <array>
#include <cstdio>

#include "ensoniqCommon/romchecksum.h"

namespace soniqVxLib
{
    const char* getModelName(const Model _model)
    {
        switch (_model)
        {
        case Model::Vfx: return "VFX";
        case Model::VfxSd: return "VFX-SD";
        case Model::Sd1: return "SD-1";
        case Model::Sd132: return "SD-1/32";
        }
        return "";
    }
}

namespace soniqVxLib::firmware
{
    namespace
    {
        constexpr size_t g_size64k = 0x10000;
        constexpr size_t g_size128k = 0x20000;
        constexpr size_t g_size512k = 0x80000;
        constexpr size_t g_size1m = 0x100000;

        // OS EPROMs, hi = even bytes (MAME "high", "upper"), lo = odd bytes (MAME "low", "lower")
        constexpr uint32_t g_vfx210bHi = 0x59853be8;
        constexpr uint32_t g_vfx210bLo = 0xc51b19cd;
        constexpr uint32_t g_vfx230Hi = 0x86994661;
        constexpr uint32_t g_vfx230Lo = 0x6a93f5b4;
        constexpr uint32_t g_vfxsd133Hi = 0x150fcd18;
        constexpr uint32_t g_vfxsd133Lo = 0x65407fcf;
        constexpr uint32_t g_vfxsd200Hi = 0x9a40efa2;
        constexpr uint32_t g_vfxsd200Lo = 0x7bd31aea;
        constexpr uint32_t g_sd1300bHi = 0x465ba463;
        constexpr uint32_t g_sd1300bLo = 0xa1358a0c;
        constexpr uint32_t g_sd132402Hi = 0xfc45c210;
        constexpr uint32_t g_sd132402Lo = 0x5da2572b;
        constexpr uint32_t g_sd132410Hi = 0x618c0aa8;
        constexpr uint32_t g_sd132410Lo = 0xfaa613a6;

        // Wave ROMs, the same chips in every model (VFX u14/u15/u16, VFX-SD u57/u58/u60)
        constexpr uint32_t g_waveU34 = 0x85592299;
        constexpr uint32_t g_waveU35 = 0xa7deec02;
        constexpr uint32_t g_nibblesU36 = 0xc3ddaf95;
        constexpr uint32_t g_waveU37 = 0xd706cef3;
        constexpr uint32_t g_waveU38 = 0xa904190e;

        // The u35 MAME lists is u35 read one byte late: a 00 in front, the last byte (ff) missing
        constexpr uint32_t g_waveU35Shifted = 0xc0055975;

        // VFX and VFX-SD keep 30 programs in each OS EPROM, the SD-1 120 in its lo EPROM
        const std::vector<ProgramTableSegment> g_programsVfx = {{RomPart::OsHi, 0xc000, 30}, {RomPart::OsLo, 0xc000, 30}};
        const std::vector<ProgramTableSegment> g_programsSd1 = {{RomPart::OsLo, 0x10000, 120}};

        constexpr std::array<uint32_t, kRomPartCount> vfxSet(const uint32_t _hi, const uint32_t _lo)
        {
            return {_hi, _lo, g_waveU34, g_waveU35, g_nibblesU36, 0, 0};
        }

        constexpr std::array<uint32_t, kRomPartCount> sd1Set(const uint32_t _hi, const uint32_t _lo)
        {
            return {_hi, _lo, g_waveU34, g_waveU35, g_nibblesU36, g_waveU37, g_waveU38};
        }
    }

    const std::vector<KnownImage>& knownImages()
    {
        static const std::vector<KnownImage> images = {
            {RomPart::OsHi, g_size64k, g_sd132410Hi, "sd1_410_hi.bin"},
            {RomPart::OsLo, g_size128k, g_sd132410Lo, "sd1_410_lo.bin"},
            {RomPart::OsHi, g_size64k, g_sd132402Hi, "sd1_32_402_hi.bin"},
            {RomPart::OsLo, g_size128k, g_sd132402Lo, "sd1_32_402_lo.bin"},
            {RomPart::OsHi, g_size64k, g_sd1300bHi, "sd1_21_300b_upper.bin"},
            {RomPart::OsLo, g_size128k, g_sd1300bLo, "sd1_21_300b_lower.bin"},
            {RomPart::OsHi, g_size64k, g_vfxsd200Hi, "vfxsd_200_upper.bin"},
            {RomPart::OsLo, g_size64k, g_vfxsd200Lo, "vfxsd_200_lower.bin"},
            {RomPart::OsHi, g_size64k, g_vfxsd133Hi, "vfxsd_133_upper.bin"},
            {RomPart::OsLo, g_size64k, g_vfxsd133Lo, "vfxsd_133_lower.bin"},
            {RomPart::OsHi, g_size64k, g_vfx230Hi, "vfx230-high.bin"},
            {RomPart::OsLo, g_size64k, g_vfx230Lo, "vfx230-low.bin"},
            {RomPart::OsHi, g_size64k, g_vfx210bHi, "vfx210b-high.bin"},
            {RomPart::OsLo, g_size64k, g_vfx210bLo, "vfx210b-low.bin"},
            {RomPart::WaveU34, g_size512k, g_waveU34, "u34.bin"},
            {RomPart::WaveU35, g_size512k, g_waveU35, "u35.bin"},
            {RomPart::Nibbles, g_size512k, g_nibblesU36, "u36.bin"},
            {RomPart::WaveU37, g_size1m, g_waveU37, "u37.bin"},
            {RomPart::WaveU38, g_size1m, g_waveU38, "u38.bin"},
        };
        return images;
    }

    const std::vector<Firmware>& firmwares()
    {
        // The SysEx command buffer pointers and busy flag were located in every OS by the same F0 handler code
        static const std::vector<Firmware> firmwares = {
            {"SD-1/32 4.10", {Model::Sd132, 0x9670, 0x9674, 0x968f}, sd1Set(g_sd132410Hi, g_sd132410Lo), g_programsSd1, 168, 27},
            {"SD-1/32 4.02", {Model::Sd132, 0x9670, 0x9674, 0x968f}, sd1Set(g_sd132402Hi, g_sd132402Lo), g_programsSd1, 168, 27},
            {"SD-1 3.00b", {Model::Sd1, 0x95fc, 0x9600, 0x9599}, sd1Set(g_sd1300bHi, g_sd1300bLo), g_programsSd1, 168, 27},
            {"VFX-SD 2.00", {Model::VfxSd, 0x95ec, 0x95f0, 0x9589}, vfxSet(g_vfxsd200Hi, g_vfxsd200Lo), g_programsVfx, 141, 23},
            {"VFX-SD 1.33", {Model::VfxSd, 0x95e4, 0x95e8, 0x9581}, vfxSet(g_vfxsd133Hi, g_vfxsd133Lo), g_programsVfx, 141, 22},
            {"VFX 2.30", {Model::Vfx, 0x8726, 0x872a, 0x86c3}, vfxSet(g_vfx230Hi, g_vfx230Lo), g_programsVfx, 109, 23},
            {"VFX 2.10b", {Model::Vfx, 0x8710, 0x8714, 0x86ad}, vfxSet(g_vfx210bHi, g_vfx210bLo), g_programsVfx, 109, 22},
        };
        return firmwares;
    }

    bool isImageSize(const size_t _size)
    {
        return _size == g_size64k || _size == g_size128k || _size == g_size512k || _size == g_size1m;
    }

    const KnownImage* identify(const uint8_t* _data, const size_t _size)
    {
        if (!isImageSize(_size))
            return nullptr;

        const auto crc = ensoniq::romchecksum::computeCrc32(_data, _size);

        for (const auto& image : knownImages())
        {
            if (image.size == _size && image.crc32 == crc)
                return &image;
        }
        return nullptr;
    }

    const KnownImage* identify(const std::vector<uint8_t>& _data)
    {
        return identify(_data.data(), _data.size());
    }

    const KnownImage* findImage(const uint32_t _crc32)
    {
        for (const auto& image : knownImages())
        {
            if (image.crc32 == _crc32)
                return &image;
        }
        return nullptr;
    }

    bool repairBadDump(std::vector<uint8_t>& _data)
    {
        if (_data.size() != g_size512k || _data.front() != 0x00)
            return false;

        if (ensoniq::romchecksum::computeCrc32(_data.data(), _data.size()) != g_waveU35Shifted)
            return false;

        _data.erase(_data.begin());
        _data.push_back(0xff);
        return true;
    }

    size_t getPartSize(const Firmware& _firmware, const RomPart _part)
    {
        const auto crc = _firmware.images[static_cast<size_t>(_part)];
        if (!crc)
            return 0;
        const auto* image = findImage(crc);
        return image ? image->size : 0;
    }

    size_t getPackedSize(const Firmware& _firmware)
    {
        size_t size = 0;
        for (size_t i = 0; i < kRomPartCount; ++i)
            size += getPartSize(_firmware, static_cast<RomPart>(i));
        return size;
    }

    size_t getPartOffset(const Firmware& _firmware, const RomPart _part)
    {
        if (!_firmware.images[static_cast<size_t>(_part)])
            return getPackedSize(_firmware);

        size_t offset = 0;
        for (size_t i = 0; i < static_cast<size_t>(_part); ++i)
            offset += getPartSize(_firmware, static_cast<RomPart>(i));
        return offset;
    }

    const Firmware* identifyPacked(const std::vector<uint8_t>& _packedData, std::string& _error)
    {
        const auto* osHi = _packedData.size() >= g_size64k ? identify(_packedData.data(), g_size64k) : nullptr;

        const auto& all = firmwares();
        const auto it = std::find_if(all.begin(), all.end(), [osHi](const Firmware& _firmware)
        {
            return osHi && _firmware.images[static_cast<size_t>(RomPart::OsHi)] == osHi->crc32;
        });

        if (it == all.end())
        {
            _error = "unknown OS ROM";
            return nullptr;
        }

        const auto& firmware = *it;
        const auto expectedSize = getPackedSize(firmware);

        if (_packedData.size() != expectedSize)
        {
            std::array<char, 160> msg{};
            std::snprintf(msg.data(), msg.size(), "%s: packed ROM size mismatch: expected %zu bytes, got %zu bytes",
                firmware.name.c_str(), expectedSize, _packedData.size());
            _error = msg.data();
            return nullptr;
        }

        size_t offset = 0;

        for (size_t i = 0; i < kRomPartCount; ++i)
        {
            const auto crc = firmware.images[i];
            if (!crc)
                continue;

            const auto size = getPartSize(firmware, static_cast<RomPart>(i));
            const auto* image = identify(_packedData.data() + offset, size);

            if (!image || image->crc32 != crc)
            {
                _error = firmware.name + ": " + findImage(crc)->name + " does not match";
                return nullptr;
            }

            offset += size;
        }

        _error.clear();
        return &firmware;
    }
}
