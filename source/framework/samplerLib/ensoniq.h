#pragma once

#include "ensoniqFs.h"

namespace samplerLib::ensoniq
{
	// A program or preset, as the machine keeps it and sends it in a dump
	struct Patch
	{
		bool isPreset = false;
		Data data;
	};

	// The programs and presets in a file of the VFX-SD or SD-1. Those that a sequencer file brings along
	// count too. Empty if there are none or the size is wrong.
	std::vector<Patch> readPatches(const EnsoniqFs::Entry& _entry, const Data& _data);
}
