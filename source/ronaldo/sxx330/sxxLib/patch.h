#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "types.h"

namespace sxxLib
{
	class Patch
	{
	public:
		std::string m_name;
		DeviceType m_deviceType;
		int m_patchNumber;
		std::vector<uint8_t> m_rawData;
	};
}
