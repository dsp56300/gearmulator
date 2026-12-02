#pragma once

#include "ol3sLib/ol3smiditypes.h"

#include <cstdint>
#include <vector>

namespace ol3sJucePlugin
{
	// One switchable effect stage of an algorithm — a bit of the patch's
	// "Individual Effect On/Off" field(s). These are the switches the hardware
	// shows on the first PARAMETER page of each algorithm.
	struct Ol3sStage
	{
		const char* name;
		uint8_t field;		// 0 = IndvOnOff_Lo (wire offset 02), 1 = IndvOnOff_Hi
		uint8_t bit;
		uint8_t section;	// the firmware section (parameter group) it switches
	};

	// Per-algorithm stage switches, as the firmware's Effect On/Off pages
	// define them (field, bit, section). The multis keep field 0 as an 8-bit
	// value sent as two bytes at wire offset 02; those with stages in field 1
	// add it as one byte at offset 04 (Guitar Multi 3 and Vocal Multi do not).
	const std::vector<Ol3sStage>& getAlgorithmStages(boss::ol3s::Algorithm _algorithm);
}
