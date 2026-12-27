#include "n2xrom.h"

#include <algorithm>
#include <cassert>

#include "n2xLib/n2xmiditypes.h"

namespace n2x
{
	constexpr uint32_t g_factoryPerformanceCount = g_performancesPerBank*3 + 6; // There are six performances of unknown use after the banks.
	constexpr uint32_t g_factoryProgramCount = g_programsPerBank*6;
	constexpr uint32_t g_factoryPerformancesOffset = 0x36000;
	constexpr uint32_t g_factoryProgramsOffset = g_factoryPerformancesOffset + g_factoryPerformanceCount*g_performancePackedSize;

	Rom::Rom()
	{
		if(!isValidRom(data()))
			invalidate();
	}

	Rom::Rom(const std::string& _filename) : RomData(_filename)
	{
		if(!isValidRom(data()))
			invalidate();
	}

	Rom::Rom(const std::vector<uint8_t>& _data, const std::string& _filename) : RomData(_data, _filename)
	{
		if(!isValidRom(data()))
			invalidate();
	}

	bool Rom::isValidRom(const std::vector<uint8_t>& _data)
	{
		constexpr uint8_t key[] = {'n', 'r', '2', 0, 'n', 'L', '2', 0};

		if(_data.size() < std::size(key))
			return false;

		const auto it = std::search(_data.begin(), _data.end(), std::begin(key), std::end(key));
		return it != _data.end();
	}

	Rom::Performance Rom::getPerformance(uint32_t _index) const
	{
		assert(_index < g_factoryPerformanceCount);
		Performance performance;
		unpackPerformance(data().data() + g_factoryPerformancesOffset + g_performancePackedSize*_index, performance.data());
		return performance;
	}

	Rom::Program Rom::getProgram(uint32_t _index) const
	{
		assert(_index < g_factoryProgramCount);
		Program program;
		unpackProgram(data().data() + g_factoryProgramsOffset + g_programPackedSize*_index, program.data());
		return program;
	}
}
