#include "novaparam.h"

namespace nova
{
	void Param::toEvents(std::vector<synthLib::SMidiEvent>& _events, uint8_t _value, synthLib::MidiEventSource _source) const
	{
		if (cc != MidiController::None)
		{
			_events.emplace_back(_source, synthLib::M_CONTROLCHANGE, static_cast<uint8_t>(cc), _value);
			return;
		}
		// A packed NRPN encodes the parameter AND its setting as a single enumerated code, so the parameter's
		// own minValue is the code for value 0 (LFO1Trigger: 24 = Freewheel, 25 = Keysync). The incoming
		// value is 0-based and must be offset by minValue before it is cast, or it names a completely
		// different parameter - LFO1Trigger = 0 sent PackedNRPN1(0) = Filter12dbSlope, so the trigger never
		// reached its program byte and the firmware kept the patch's own setting. Mirrors what
		// Controller::sendParameterChange has always done on the plugin's own send path.
		const auto packed = static_cast<uint8_t>(minValue + _value);

		switch (nrpn)
		{
		case NRPN::MultiPurposePackedNRPN0:
			return nova::toEvents(_events, static_cast<PackedNRPN0>(packed), _source);
		case NRPN::MultiPurposePackedNRPN1:
			return nova::toEvents(_events, static_cast<PackedNRPN1>(packed), _source);
		case NRPN::MultiPurposePackedNRPN84:
			return nova::toEvents(_events, static_cast<PackedNRPN84>(packed), _source);
		case NRPN::MultiPurposePackedNRPN100:
			return nova::toEvents(_events, static_cast<PackedNRPN100>(packed), _source);
		case NRPN::MultiPurposePackedNRPN109:
			return nova::toEvents(_events, static_cast<PackedNRPN109>(packed), _source);
		case NRPN::MultiPurposePackedNRPN110:
			return nova::toEvents(_events, static_cast<PackedNRPN110>(packed), _source);
		case NRPN::MultiPurposePackedNRPN113:
			return nova::toEvents(_events, static_cast<PackedNRPN113>(packed), _source);
		default:
			return nova::toEvents(_events, nrpn, _value, _source);
		}
	}

	uint8_t Param::toParamValue(const uint8_t _wireValue) const
	{
		return isPackedNRPN() ? static_cast<uint8_t>(_wireValue - minValue) : _wireValue;
	}

	std::string Param::getName() const
	{
		if (!name.empty())
			return std::string(name);

		if (cc != MidiController::None)
			return std::string(toString(cc));

		return std::string(nova::toString(nrpn));
	}

	bool Param::isPackedNRPN() const
	{
		switch (nrpn)
		{
		case NRPN::MultiPurposePackedNRPN0:
		case NRPN::MultiPurposePackedNRPN1:
		case NRPN::MultiPurposePackedNRPN84:
		case NRPN::MultiPurposePackedNRPN100:
		case NRPN::MultiPurposePackedNRPN109:
		case NRPN::MultiPurposePackedNRPN110:
		case NRPN::MultiPurposePackedNRPN113:
			return true;
		default:
			return false;
		}
	}
}
