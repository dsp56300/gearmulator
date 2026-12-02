#pragma once

#include <cstdint>

namespace sxxLib
{
	enum class DeviceType : uint8_t
	{
		Invalid,
		Sde,
		Srv,
		Sdx
	};

	enum ButtonType : uint16_t
	{
		SwitchTypeProgramN = 0x20,
		SwitchTypeFunc1 = 0x10,
		SwitchTypeUp = 0x8,
		SwitchTypeEdit = 0x4,
		SwitchTypeSystem = 0x2,
		SwitchTypeExit = 0x1,
		SwitchTypeFunc2 = 0x20 << 8,
		SwitchTypeFunc3 = 0x10 << 8,
		SwitchTypeDown = 0x8 << 8,
		SwitchTypePage = 0x4 << 8,
		SwitchTypeMemory = 0x2 << 8,
		SwitchTypeBypass = 0x1 << 8,
	};
}
