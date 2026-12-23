#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "novamiditypes.h"

namespace nova
{
	struct Param
	{
		MidiController cc;
		NRPN nrpn;
		uint8_t minValue;
		uint8_t maxValue;
		std::string_view name;

		constexpr Param(const MidiController _cc, const uint8_t _min = 0, const uint8_t _max = 127) : cc(_cc), nrpn(NRPN::None), minValue(_min), maxValue(_cc == MidiController::None ? 0 : _max) {}
		constexpr Param(const NRPN _nrpn, const uint8_t _min = 0, const uint8_t _max = 127) : cc(MidiController::None), nrpn(_nrpn), minValue(_min), maxValue(_max) {}

		// Named CC param (e.g. a per-part CC that needs an explicit parameter name distinct from the CC's own).
		constexpr Param(const std::string_view _name, const MidiController _cc, const uint8_t _min = 0, const uint8_t _max = 127) : cc(_cc), nrpn(NRPN::None), minValue(_min), maxValue(_cc == MidiController::None ? 0 : _max), name(_name) {}

		constexpr Param(const std::string_view _name, const PackedNRPN0 _min, const PackedNRPN0 _max)     : cc(MidiController::None), nrpn(NRPN::MultiPurposePackedNRPN0  ), minValue(static_cast<uint8_t>(_min)), maxValue(static_cast<uint8_t>(_max)), name(_name) {}
		constexpr Param(const std::string_view _name, const PackedNRPN1 _min, const PackedNRPN1 _max)     : cc(MidiController::None), nrpn(NRPN::MultiPurposePackedNRPN1  ), minValue(static_cast<uint8_t>(_min)), maxValue(static_cast<uint8_t>(_max)), name(_name) {}
		constexpr Param(const std::string_view _name, const PackedNRPN84 _min, const PackedNRPN84 _max)   : cc(MidiController::None), nrpn(NRPN::MultiPurposePackedNRPN84 ), minValue(static_cast<uint8_t>(_min)), maxValue(static_cast<uint8_t>(_max)), name(_name) {}
		constexpr Param(const std::string_view _name, const PackedNRPN100 _min, const PackedNRPN100 _max) : cc(MidiController::None), nrpn(NRPN::MultiPurposePackedNRPN100), minValue(static_cast<uint8_t>(_min)), maxValue(static_cast<uint8_t>(_max)), name(_name) {}
		constexpr Param(const std::string_view _name, const PackedNRPN109 _min, const PackedNRPN109 _max) : cc(MidiController::None), nrpn(NRPN::MultiPurposePackedNRPN109), minValue(static_cast<uint8_t>(_min)), maxValue(static_cast<uint8_t>(_max)), name(_name) {}
		constexpr Param(const std::string_view _name, const PackedNRPN110 _min, const PackedNRPN110 _max) : cc(MidiController::None), nrpn(NRPN::MultiPurposePackedNRPN110), minValue(static_cast<uint8_t>(_min)), maxValue(static_cast<uint8_t>(_max)), name(_name) {}
		constexpr Param(const std::string_view _name, const PackedNRPN113 _min, const PackedNRPN113 _max) : cc(MidiController::None), nrpn(NRPN::MultiPurposePackedNRPN113), minValue(static_cast<uint8_t>(_min)), maxValue(static_cast<uint8_t>(_max)), name(_name) {}

		constexpr bool isValid() const { return maxValue > minValue; }

		const auto& getMin() const { return minValue; }
		const auto& getMax() const { return maxValue; }

		// _value is 0-based. For a packed NRPN the wire value is minValue + _value, because a packed NRPN
		// encodes the parameter and its setting as one enumerated code.
		void toEvents(std::vector<synthLib::SMidiEvent>& _events, uint8_t _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Editor) const;

		// Absolute wire value -> 0-based parameter value. The inverse of the offset toEvents() applies.
		uint8_t toParamValue(uint8_t _wireValue) const;

		std::string getName() const;

		bool isPackedNRPN() const;

		template<typename> constexpr bool isOfType() const { return false; }
	};

	template<> constexpr bool Param::isOfType<PackedNRPN0>() const { return nrpn == NRPN::MultiPurposePackedNRPN0; }
	template<> constexpr bool Param::isOfType<PackedNRPN1>() const { return nrpn == NRPN::MultiPurposePackedNRPN1; }
	template<> constexpr bool Param::isOfType<PackedNRPN84>() const { return nrpn == NRPN::MultiPurposePackedNRPN84; }
	template<> constexpr bool Param::isOfType<PackedNRPN100>() const { return nrpn == NRPN::MultiPurposePackedNRPN100; }
	template<> constexpr bool Param::isOfType<PackedNRPN109>() const { return nrpn == NRPN::MultiPurposePackedNRPN109; }
	template<> constexpr bool Param::isOfType<PackedNRPN110>() const { return nrpn == NRPN::MultiPurposePackedNRPN110; }
	template<> constexpr bool Param::isOfType<PackedNRPN113>() const { return nrpn == NRPN::MultiPurposePackedNRPN113; }
}
