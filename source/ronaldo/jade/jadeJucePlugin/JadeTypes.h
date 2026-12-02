#pragma once

#include <cstdint>

namespace jadeJucePlugin
{
	// SCAFFOLD: patch/part concepts for the editor & patch manager. The unit
	// is 8-part multitimbral with a Temporary Performance + per-part Temporary
	// Patches; fill this in alongside the sysex map port.
	enum class PatchType : uint8_t
	{
		Patch,			// a single tone/patch
		Performance,	// a multitimbral performance

		Count
	};
}
