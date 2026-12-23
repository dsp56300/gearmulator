#include "romloader.h"

#include <algorithm>
#include <map>

#include "baseLib/filesystem.h"
#include "baseLib/logging.h"
#include "firmware.h"

namespace soniqVxLib
{
    namespace
    {
        // Every known image found, by CRC32. Files are identified by content only, so names, extensions and folder
        // layout do not matter; the same image found twice is one image
        std::map<uint32_t, std::vector<uint8_t>> findImages()
        {
            auto files = synthLib::RomLoader::findFilesRecursive({}, 0x10000, 0x100000);

            // Sorted, so that which copy of an image is used does not depend on the order the folders are listed in
            std::sort(files.begin(), files.end(), [](const auto& _a, const auto& _b) { return _a.path < _b.path; });

            std::map<uint32_t, std::vector<uint8_t>> images;

            for (const auto& file : files)
            {
                if (!firmware::isImageSize(file.size))
                    continue;

                std::vector<uint8_t> data;
                if (!baseLib::filesystem::readFile(data, file.path))
                    continue;

                if (firmware::repairBadDump(data))
                    LOG("Repaired bad dump " << file.path);

                const auto* image = firmware::identify(data);
                if (!image)
                    continue;

                images.emplace(image->crc32, std::move(data));
            }

            return images;
        }

        bool buildRom(const Firmware& _firmware, const std::map<uint32_t, std::vector<uint8_t>>& _images, Rom& _rom)
        {
            std::vector<uint8_t> packed;
            packed.reserve(firmware::getPackedSize(_firmware));

            std::string missing;

            for (const auto crc : _firmware.images)
            {
                if (!crc)
                    continue;

                const auto it = _images.find(crc);

                if (it == _images.end())
                {
                    if (!missing.empty())
                        missing += ", ";
                    missing += firmware::findImage(crc)->name;
                    continue;
                }

                packed.insert(packed.end(), it->second.begin(), it->second.end());
            }

            if (!missing.empty())
            {
                // the wave ROMs are shared by every firmware, only a firmware whose OS is there is worth a message
                if (_images.find(_firmware.images[static_cast<size_t>(RomPart::OsHi)]) != _images.end() ||
                    _images.find(_firmware.images[static_cast<size_t>(RomPart::OsLo)]) != _images.end())
                {
                    LOG("ROM set " << _firmware.name << " is incomplete, missing " << missing);
                }
                return false;
            }

            _rom = Rom(std::move(packed), _firmware);
            return _rom.isValid();
        }
    }

    Rom RomLoader::findROM()
    {
        auto roms = findROMs();
        if (roms.empty())
            return {};
        return roms.front();
    }

    std::vector<Rom> RomLoader::findROMs()
    {
        const auto images = findImages();

        std::vector<Rom> result;

        for (const auto& fw : firmware::firmwares())
        {
            Rom rom;
            if (buildRom(fw, images, rom))
                result.emplace_back(std::move(rom));
        }

        return result;
    }
}
