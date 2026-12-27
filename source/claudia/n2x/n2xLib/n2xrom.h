#pragma once

#include "n2xromdata.h"
#include "n2xtypes.h"

#include <array>

namespace n2x
{
	constexpr uint32_t g_factoryPerformanceBankOffset = 1;
	constexpr uint32_t g_factoryProgramBankOffset = 4;

	class Rom : public RomData<g_romSize>
	{
	public:
		Rom();
		Rom(const std::string& _filename);
		Rom(const std::vector<uint8_t>& _data, const std::string& _filename);

		static bool isValidRom(const std::vector<uint8_t>& _data);

		Performance getPerformance(uint32_t index) const;
		Program getProgram(uint32_t index) const;
	};
}
