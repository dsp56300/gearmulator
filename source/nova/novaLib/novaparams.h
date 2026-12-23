#pragma once

#include <cstdint>
#include <string_view>

namespace nova
{
	struct Param;

	const Param& getSingleParam(uint32_t _index);
	uint32_t getSingleParamCount();

	const Param& getGlobalParam(uint32_t _index);
	uint32_t getGlobalParamCount();

	const Param& getMultiParam(uint32_t _index);
	uint32_t getMultiParamCount();

	// OscN bend-range dump bytes store a signed semitone biased by 64 (0x40 = 0 semitones): byte =
	// paramValue + 52. Unlike the other OscN packed params (octave/semitone/type) this is NOT the
	// packed-NRPN selector base: 66 is +2 semitones, the default (ProgMain bytes 26/60/94). Returns 52 for the three OscNBendRange
	// params so the dump read/write can remove/apply the bias symmetrically, else 0.
	uint8_t bendRangeDumpBias(std::string_view _name);
}
