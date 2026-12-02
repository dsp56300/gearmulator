#pragma once

#include <cstdint>
#include <vector>

#include "synthLib/frontPanelSysex.h"

// What the units send as front panel frames (synthLib::fp) on top of the LCD, the LEDs, the buttons and the
// parameters that exist only in the emulation
namespace sxxLib::frontPanel
{
	constexpr uint32_t LcdCols = 20;
	constexpr uint32_t LcdRows = 2;

	// LedMask: these, then the 16 segments of the level meter
	enum Led : uint8_t
	{
		LedPage,
		LedMemory,
		LedBypass,
		LedEdit,
		LedSystem,
		LedMeterFirst,
		LedCount = LedMeterFirst + 16
	};

	// Product frames
	enum class Type : uint8_t
	{
		MeterGain = static_cast<uint8_t>(synthLib::fp::Type::ProductFirst),	// the peak of L and R, 4 nibbles each
		MidiActivity														// a pulse: MIDI reached the device
	};

	// The quantised range of a meter gain is [0, this]: +12 dB over full scale
	constexpr float MeterMaxGain = 4.0f;

	void sendMeterGain(std::vector<synthLib::SMidiEvent>& _dst, float _gainL, float _gainR);
	bool readMeterGain(float& _gainL, float& _gainR, const synthLib::SysexBuffer& _frame);

	void sendMidiActivity(std::vector<synthLib::SMidiEvent>& _dst);
}
