#pragma once

#include "rom.h"
#include "ol3smiditypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace boss
{
	namespace ol3s
	{
		// How the firmware shows a target's Min / Max value. One per display
		// routine of the Assign Min/Max pages.
		enum class AssignValueFormat : uint8_t
		{
			Number,		// 0 .. max
			Pan,		// L100 R0 .. L0 R100
			Cents2400,	// value - 2400, signed (pitch shift: coarse * 100 + fine - 50)
			Cents1200,	// value - 1200, signed (key change, synth sub pitch)
			OffOn,
			SlowFast,	// rotary speed
			None,		// Not Assign: the firmware skips the Min/Max pages
		};

		struct AssignTarget
		{
			std::string name;
			uint16_t max = 127;		// min is always 0
			AssignValueFormat format = AssignValueFormat::Number;
		};

		// The Assign Target list of every algorithm, as the firmware has it:
		// Target value n of algorithm a is getTargets(a)[n]. Names come from the
		// ROM's own 16-character LCD lines; algorithms that share a list (the
		// plain reverbs, Simple/Mono Delay, the two samplers) point at the same
		// table. Max and format come from the tables the Assign Min/Max pages
		// use; if those do not validate, targets keep their names with a plain
		// 0..127 number.
		class AssignTargets
		{
		public:
			static constexpr size_t NameLength = 16;

			static std::optional<AssignTargets> extract(const Rom& _rom);
			static std::optional<AssignTargets> extract(const uint8_t* _rom, size_t _size);

			const std::vector<AssignTarget>& getTargets(Algorithm _algorithm) const;

			// LCD string to UI label: drops the padding the LCD layout uses and
			// keeps one space after the "Effect:" prefix ("Reverb:  E.Level" ->
			// "Reverb: E.Level", "Ch1G.AmpS:On/Off" -> "Ch1G.AmpS: On/Off").
			static std::string toLabel(const char* _lcd, size_t _length);

			// A Min / Max value as the firmware displays it for this target.
			static std::string formatValue(const AssignTarget& _target, int _value);

		private:
			bool readRanges(const uint8_t* _rom, size_t _size);

			std::array<std::vector<AssignTarget>, kAlgorithmCount> m_targets;
			bool m_hasRanges = false;
		};
	}
}
