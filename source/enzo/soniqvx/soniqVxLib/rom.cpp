#include "rom.h"

#include <algorithm>

#include "firmware.h"
#include "soniqVxSysex.h"

namespace soniqVxLib
{
    Rom::Rom(std::vector<uint8_t> data, const Firmware& firmware)
        : m_data(std::move(data))
        , m_firmware(&firmware)
    {
    }

    bool Rom::isValid() const
    {
        return m_firmware && m_data.size() == firmware::getPackedSize(*m_firmware);
    }

    const std::string& Rom::getName() const
    {
        static const std::string empty;
        return m_firmware ? m_firmware->name : empty;
    }

    bool Rom::createRomSet(VFXMcu::RomSet& romSet) const
    {
        return createRomSet(romSet, m_data);
    }

    bool Rom::createRomSet(VFXMcu::RomSet& romSet, const std::vector<uint8_t>& packedData)
    {
        std::string error;
        const auto* fw = firmware::identifyPacked(packedData, error);
        if (!fw)
            return false;

        auto copyPart = [&](std::vector<uint8_t>& dst, const RomPart part)
        {
            const auto size = firmware::getPartSize(*fw, part);
            if (!size)
            {
                dst.clear();
                return;
            }
            const auto offset = static_cast<std::ptrdiff_t>(firmware::getPartOffset(*fw, part));
            dst.assign(packedData.begin() + offset, packedData.begin() + offset + static_cast<std::ptrdiff_t>(size));
        };

        romSet.traits = fw->traits;
        copyPart(romSet.os_hi, RomPart::OsHi);
        copyPart(romSet.os_lo, RomPart::OsLo);
        copyPart(romSet.u34, RomPart::WaveU34);
        copyPart(romSet.u35, RomPart::WaveU35);
        copyPart(romSet.u36, RomPart::Nibbles);
        copyPart(romSet.u37, RomPart::WaveU37);
        copyPart(romSet.u38, RomPart::WaveU38);

        return true;
    }

    std::vector<synthLib::SysexBuffer> Rom::getFactoryPrograms() const
    {
        if (!isValid())
            return {};

        std::vector<synthLib::SysexBuffer> result;

        for (const auto& segment : m_firmware->programs)
        {
            const auto partOffset = firmware::getPartOffset(*m_firmware, segment.part);
            const auto partSize = firmware::getPartSize(*m_firmware, segment.part);

            if (segment.offset + segment.count * kProgramRawBytes > partSize)
                return {};

            for (size_t i = 0; i < segment.count; ++i)
            {
                const auto offset = static_cast<std::ptrdiff_t>(partOffset + segment.offset + i * kProgramRawBytes);
                const std::vector<uint8_t> decoded(m_data.begin() + offset, m_data.begin() + offset + static_cast<std::ptrdiff_t>(kProgramRawBytes));

                auto sysex = sysex::encodeProgramDump(decoded);
                if (!sysex.empty())
                    result.emplace_back(std::move(sysex));
            }
        }

        return result;
    }
}
