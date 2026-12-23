#pragma once

#include "synthLib/midiTypes.h"

#include <cstdint>
#include <vector>

namespace soniqVxLib::disk
{
	enum class ExtractResult
	{
		NotRecognized,
		Invalid,
		Success
	};

	ExtractResult extractPatchSysex(std::vector<synthLib::SysexBuffer> &results,
									const synthLib::SysexBuffer &imageData);
} // namespace soniqVxLib::disk
