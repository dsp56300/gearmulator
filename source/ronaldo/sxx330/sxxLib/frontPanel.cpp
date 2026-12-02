#include "frontPanel.h"

#include <algorithm>

namespace sxxLib::frontPanel
{
	namespace
	{
		synthLib::SysexBuffer& begin(std::vector<synthLib::SMidiEvent>& _dst, const Type _type)
		{
			auto& sysex = _dst.emplace_back(synthLib::MidiEventSource::Internal).sysex;
			sysex.assign(std::begin(synthLib::fp::g_header), std::end(synthLib::fp::g_header));
			sysex.push_back(static_cast<uint8_t>(_type));
			return sysex;
		}

		uint16_t encodeMeterGain(const float _gain)
		{
			return static_cast<uint16_t>(std::clamp(_gain, 0.0f, MeterMaxGain) * (16383.0f / MeterMaxGain) + 0.5f);
		}

		float decodeMeterGain(const uint64_t _value)
		{
			return static_cast<float>(std::min<uint64_t>(_value, 16383)) * (MeterMaxGain / 16383.0f);
		}
	}

	void sendMeterGain(std::vector<synthLib::SMidiEvent>& _dst, const float _gainL, const float _gainR)
	{
		auto& s = begin(_dst, Type::MeterGain);
		synthLib::fp::pushNibbles(s, encodeMeterGain(_gainL), 4);
		synthLib::fp::pushNibbles(s, encodeMeterGain(_gainR), 4);
		s.push_back(0xf7);
	}

	bool readMeterGain(float& _gainL, float& _gainR, const synthLib::SysexBuffer& _frame)
	{
		const auto payload = synthLib::fp::g_typeIndex + 1;
		if (_frame.size() != payload + 8 + 1)
			return false;
		_gainL = decodeMeterGain(synthLib::fp::readNibbles(_frame.data() + payload, 4));
		_gainR = decodeMeterGain(synthLib::fp::readNibbles(_frame.data() + payload + 4, 4));
		return true;
	}

	void sendMidiActivity(std::vector<synthLib::SMidiEvent>& _dst)
	{
		begin(_dst, Type::MidiActivity).push_back(0xf7);
	}
}
