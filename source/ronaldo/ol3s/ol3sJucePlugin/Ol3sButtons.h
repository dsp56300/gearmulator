#pragma once

#include <cstdint>

namespace ol3sJucePlugin
{
	// Mirrors the bit layout in Ol3sMcu (button bitmap argument to
	// `Ol3s::setButtons`). The encoder push (ENTER) sits on bit 8 —
	// the rest map onto port-5 bits 0..7 of the H8/510.
	enum class ButtonBit : uint16_t
	{
		PedalControl2 = 1u << 0,	// rear-panel CONTROL2 jack
		PedalControl3 = 1u << 1,	// rear-panel CONTROL3 jack
		Control1      = 1u << 2,	// front-panel CONTROL 1
		Utility       = 1u << 3,
		ParamRight    = 1u << 4,	// PARAMETER ►
		ParamLeft     = 1u << 5,	// PARAMETER ◄
		Write         = 1u << 6,
		Exit          = 1u << 7,
		EncoderPush   = 1u << 8,	// NUMBER VALUE knob push (ENTER)
	};
}
