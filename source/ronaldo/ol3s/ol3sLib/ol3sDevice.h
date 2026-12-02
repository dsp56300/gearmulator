#pragma once

#include "ol3s.h"

namespace boss
{
	// The OL-3S as the plugin and the DSPBridge server create it: the firmware factory-reset key sequence runs once it
	// is constructed, so SRAM boots populated with the factory defaults instead of an uninitialized (zero) image, and
	// the unit starts offline, on its play screen instead of its splash screens. Any DAW-saved state restored via
	// setState() afterwards still wins over this baseline
	class Ol3sDevice : public Ol3s
	{
	public:
		explicit Ol3sDevice(const synthLib::DeviceCreateParams& _params) : Ol3s(_params)
		{
			if (isValid())
				factoryReset();
		}
	};
}
