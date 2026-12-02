#pragma once

#include <array>
#include <cstdint>

#include "baseLib/event.h"

namespace juceRmlUi { class RmlComponent; }
namespace Rml { class Element; }

namespace sxxJucePlugin
{
	class Controller;
	class Editor;

	// Drives the stereo VU LED stripes in the editor from the device-side per-block
	// peak amplitudes. Listens to Controller::onMeterGainChanged and toggles each
	// LED's visibility based on a fixed dB threshold table — LEDs at or below the
	// current gain are visible, the rest are hidden. Internal lit-state is tracked
	// per stripe so we only touch the DOM (and request a repaint) when something
	// actually changed.
	class MeterLeds
	{
	public:
		// Number of LEDs per stripe. Must match the count of ledMeter_L_<i> /
		// ledMeter_R_<i> elements in the skin.
		static constexpr size_t kLedCount = 7;

		MeterLeds(Editor& _editor, Controller& _controller);
		~MeterLeds();

	private:
		// Returns true when at least one LED on the stripe toggled — caller uses
		// the OR of left/right results to decide whether to enqueue a repaint.
		bool apply(const std::array<Rml::Element*, kLedCount>& _leds, uint8_t _newMask, uint8_t& _oldMask) const;

		juceRmlUi::RmlComponent* m_rmlComponent = nullptr;
		std::array<Rml::Element*, kLedCount> m_ledsLeft{};
		std::array<Rml::Element*, kLedCount> m_ledsRight{};
		// Per-stripe lit bitmask (bit i = LED i visible). Initialised to "all
		// visible" so the first apply() forces the DOM into the hidden baseline.
		uint8_t m_litMaskLeft  = 0xFF;
		uint8_t m_litMaskRight = 0xFF;
		baseLib::EventListener<float, float> m_listener;
	};
}
