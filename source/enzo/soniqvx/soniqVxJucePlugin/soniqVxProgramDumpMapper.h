#pragma once

#include "jucePluginLib/parameterdescription.h"

#include <cstdint>
#include <vector>

namespace soniqVxJucePlugin
{
    bool tryExtractParamValueFromProgramDump(const std::vector<uint8_t>& decoded, const pluginLib::Description& desc, uint8_t part, int& value);
    bool writeParamValueToProgramDump(std::vector<uint8_t>& decoded, const pluginLib::Description& desc, uint8_t part, int value);
}
