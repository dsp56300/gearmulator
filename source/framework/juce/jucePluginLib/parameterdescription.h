#pragma once

#include <cstdint>
#include <string>
#include <functional>
#include <limits>

#include "parametervaluelist.h"

#include "juce_core/juce_core.h"

namespace pluginLib
{
	enum class ParameterClass
	{
		None             = 0x00,
        Global           = 0x01,
        MultiOrSingle    = 0x02,
        NonPartSensitive = 0x04,
	};

	struct Description
	{
		static constexpr int NoDefaultValue = std::numeric_limits<int>::max();

		Description() = default;
		Description(const Description&) = delete;
		Description(Description&&) noexcept = default;
		Description& operator = (const Description&) = delete;
		Description& operator = (Description&&) noexcept = default;
		~Description() = default;

		uint8_t page;
		uint8_t index;
		int classFlags;
		int version = 0;
		std::string name;
		std::string displayName;
		juce::Range<int> range;
		int defaultValue = NoDefaultValue;
		ValueList valueList;
		bool isPublic;
		bool isDiscrete;
		bool isBool;
		bool isBipolar;
		// Changing it changes other parameters too, an algorithm or mode select. Reported to the host as a meta
		// parameter, without which auval fails ("Parameter values are different since last set").
		bool isMeta = false;
		int step = 0;
		std::string toText;
		std::string softKnobTargetSelect;
		std::string softKnobTargetList;
		std::string softKnobGlobalSelect;	// optional, the target select that is not part of a preset
		std::string softKnobMode;			// optional, selects between the two, see SoftKnob::Mode

		bool isNonPartSensitive() const;
		bool isSoftKnob() const;
	};
}
