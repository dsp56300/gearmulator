#pragma once

#include "jucePluginLib/patchdb/patchdbtypes.h"

namespace pluginLib
{
	class Controller;
}

namespace novaJucePlugin
{
	// Presets saved by the Nova Control editor, a "Preset Table Format" text file: one row per parameter, one column
	// per program, every value scaled to 0..1 (BUG-10588). Appends one program, main and extended dump, per column
	// and returns false for any other file.
	bool parseNovaControlPresets(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data,
		const pluginLib::Controller& _controller);
}
