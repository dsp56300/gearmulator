#include "soniqVxProgramDumpMapper.h"
#include "soniqVxLib/soniqVxMidiTypes.h"
#include "soniqVxLib/soniqVxParams.h"

#include <cstdint>

// The bulk-dump <-> parameter mapping is owned entirely by soniqVxLib::params (the
// ROM-validated single source of truth). This file is a thin bridge from the
// JUCE parameter descriptions (page/index) to soniqVxLib::params, plus the one piece
// of state that is NOT part of the program dump: per-voice on/off status
// (page 38), which lives in the PressureAndPatch1 byte (soniqVxLib::params::writeToProgram).

namespace soniqVxJucePlugin
{
    namespace
    {
        bool isEffectPage(const uint8_t page)
        {
            return page >= 29 && page <= 31;
        }

        // Effect params (pages 29-31): the dump byte/access for a (page,slot)
        // depends on the selected effect type, stored in dump byte 529.
        bool getEffectType(const std::vector<uint8_t>& decoded, uint8_t& effectType)
        {
            constexpr auto offset = static_cast<size_t>(soniqVxLib::ProgramGlobalParam::EffectSelect);
            if (decoded.size() <= offset)
                return false;
            effectType = decoded[offset];
            return true;
        }
    }

    bool tryExtractParamValueFromProgramDump(const std::vector<uint8_t>& decoded, const pluginLib::Description& desc, const uint8_t part, int& value)
    {
        if (decoded.size() < soniqVxLib::kProgramRawBytes)
            return false;

        if (isEffectPage(desc.page))
        {
            uint8_t effectType;
            if (!getEffectType(decoded, effectType))
                return false;
            if (!soniqVxLib::params::findEffectParam(effectType, desc.page, desc.index))
                return false;
            value = soniqVxLib::params::readFromDump(decoded.data(), desc.page, desc.index, part, effectType);
            return true;
        }

        // Voice / program-global params, including the computed page-11
        // octave/semitone. System pages (0-4) and page-38 voice status are not
        // stored in the program dump, so they are skipped here.
        const auto* p = soniqVxLib::params::findParam(desc.page, desc.index);
        if (!p || p->scope == soniqVxLib::params::Scope::System)
            return false;

        value = soniqVxLib::params::readFromDump(decoded.data(), desc.page, desc.index, part);
        return true;
    }

    bool writeParamValueToProgramDump(std::vector<uint8_t>& decoded, const pluginLib::Description& desc, const uint8_t part, const int value)
    {
        if (decoded.size() < soniqVxLib::kProgramRawBytes)
            return false;

        // Building a dump (init, copy, paste) writes the stored fields directly.
        // Only a live Parameter Change loads defaults for a new wave class or effect.
        if (desc.page == 38)
            return soniqVxLib::params::writeToProgram(decoded.data(), desc.page, desc.index, static_cast<int16_t>(value), part);
        return soniqVxLib::params::writeToDump(decoded.data(), desc.page, desc.index, static_cast<int16_t>(value), part,
            decoded[static_cast<size_t>(soniqVxLib::ProgramGlobalParam::EffectSelect)]);
    }
}
