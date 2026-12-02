#pragma once

#include "juce_graphics/juce_graphics.h"
#include "RmlUi/Core/Vector2.h"

#include <array>
#include <cstring>
#include <map>
#include <vector>

namespace juceRmlUi
{
	// A Metal panel with a blinking canvas can reuse its last presentation when the
	// only difference is the canvas texture. Store the final composited LCD pixels so
	// clipping, text editing and popups covering part of it are preserved.
	struct CanvasFrame
	{
		enum Op : uintptr_t { Geometry, ScissorEnabled, Scissor, ClipEnabled, Clip, NoTransform };
		using Command = std::array<uintptr_t, 6>;
		std::vector<Command> commands, previous;
		Rml::Vector2<int> viewport{};
		juce::Rectangle<int> bounds, previousBounds;
		std::map<uintptr_t, juce::Image> images;
		uintptr_t texture = 0, presented = 0, capture = 0;
		bool insideCanvas = false;
		bool eligible = true;

		static uintptr_t floatBits(float value)
		{
			uint32_t bits;
			std::memcpy(&bits, &value, sizeof(bits));
			return bits;
		}

		void begin()
		{
			commands.clear();
			texture = 0;
			bounds = {};
			eligible = true;
		}

		void invalidate()
		{
			previous.clear();
			images.clear();
			presented = capture = 0;
		}
	};
}
