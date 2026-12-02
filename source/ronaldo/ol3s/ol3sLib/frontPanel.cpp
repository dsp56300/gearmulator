#include "frontPanel.h"

#include <algorithm>

namespace boss::frontPanel
{
	int32_t encodeInputVolume(const float _knob)
	{
		return static_cast<int32_t>(std::clamp(_knob, 0.0f, 1.0f) * 16383.0f + 0.5f);
	}

	float decodeInputVolume(const int32_t _value)
	{
		return static_cast<float>(std::clamp(_value, 0, 16383)) / 16383.0f;
	}

	void sendInputVolume(std::vector<synthLib::SMidiEvent>& _dst, const float _knob)
	{
		synthLib::fp::sendParam(_dst, ParamPage, ParamInputVolume, encodeInputVolume(_knob));
	}

	void sendPanelMode(std::vector<synthLib::SMidiEvent>& _dst, const uint8_t _mode)
	{
		auto& sysex = _dst.emplace_back(synthLib::MidiEventSource::Internal).sysex;
		sysex.assign(std::begin(synthLib::fp::g_header), std::end(synthLib::fp::g_header));
		sysex.push_back(static_cast<uint8_t>(TypePanelMode));
		sysex.push_back(_mode & 0x7f);
		sysex.push_back(0xf7);
	}

	bool readPanelMode(uint8_t& _mode, const synthLib::SysexBuffer& _frame)
	{
		if (_frame.size() != synthLib::fp::g_headerSize + 3)
			return false;
		_mode = _frame[synthLib::fp::g_typeIndex + 1];
		return true;
	}
}
