#pragma once

#include <cstdint>

namespace jeLib
{
	enum class DeviceType : uint8_t
	{
		Invalid,
		Keyboard,
		Rack
	};

	// DeviceCreateParams::customData. The plugin and the device, which may run on a DSPBridge server, have to agree
	// on this layout. Bits 0 to 3 hold the number of ESP threads, 0 means 1.
	constexpr uint32_t g_customDataEspThreadsMask = 0xf;
}
