#pragma once

#include <cstdint>
#include <vector>

#include "synthLib/frontPanelSysex.h"

// What the SE-70 sends as front panel frames (synthLib::fp) on top of the LCD, the buttons and the encoder
namespace boss::frontPanel
{
	constexpr uint32_t LcdCols = 16;
	constexpr uint32_t LcdRows = 2;

	// LedMask
	enum Led : uint8_t
	{
		LedUtility,
		LedControl1,
		LedEffect,
		LedOverloadL,
		LedOverloadR,
		LedCount
	};

	// Param: the INPUT knob, its position quantised to 14 bits. Also what the saved state holds
	constexpr uint8_t ParamPage = 47;
	constexpr uint8_t ParamInputVolume = 0;

	int32_t encodeInputVolume(float _knob);
	float decodeInputVolume(int32_t _value);
	void sendInputVolume(std::vector<synthLib::SMidiEvent>& _dst, float _knob);

	// Product frame: one byte, see PanelModePlayScreen
	constexpr auto TypePanelMode = synthLib::fp::Type::ProductFirst;

	// Set while the panel shows the play screen, the only one where a patch can be renamed
	constexpr uint8_t PanelModePlayScreen = 0x01;

	void sendPanelMode(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _mode);
	bool readPanelMode(uint8_t& _mode, const synthLib::SysexBuffer& _frame);
}
