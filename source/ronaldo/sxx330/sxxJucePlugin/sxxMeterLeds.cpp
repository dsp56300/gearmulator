#include "sxxMeterLeds.h"

#include "sxxController.h"
#include "sxxEditor.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlInterfaces.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ID.h"
#include "RmlUi/Core/Property.h"
#include "RmlUi/Core/StyleTypes.h"

namespace sxxJucePlugin
{
	namespace
	{
		// Digital-domain scale referenced to 0 dBFS (full scale = 1.0). The six
		// numbered LEDs light at the midpoint (in dB) between their labelled level
		// and the LED below — so reaching the labelled value already trips it
		// (round-to-nearest, e.g. -1.5 dB lights the 0 dB LED). 3 dB spacing means
		// each numbered threshold is 1.5 dB below its label. The bottom LED has no
		// neighbour below, so its gap extends 1.5 dB symmetrically (-16.5 dB). OVER
		// is the exception: it is a clip indicator, not a numbered level, so it
		// lights exactly at 0 dBFS (peak >= full scale) rather than at a midpoint.
		// Labels: -15, -12, -9, -6, -3, 0, OVER.
		constexpr std::array<float, MeterLeds::kLedCount> kThresholds = {
			0.14962357f,  // LED 0 (-15 dB) — lights at -16.5 dB and above
			0.21134890f,  // LED 1 (-12 dB) — lights at -13.5 dB and above
			0.29853826f,  // LED 2  (-9 dB) — lights at -10.5 dB and above
			0.42169650f,  // LED 3  (-6 dB) — lights at  -7.5 dB and above
			0.59566214f,  // LED 4  (-3 dB) — lights at  -4.5 dB and above
			0.84139514f,  // LED 5   (0 dB) — lights at  -1.5 dB and above
			1.00000000f,  // LED 6 (OVER)   — lights at   0 dBFS (full scale) and above
		};

		uint8_t computeMask(const float _gain)
		{
			uint8_t mask = 0;
			for (size_t i = 0; i < MeterLeds::kLedCount; ++i)
			{
				if (_gain >= kThresholds[i])
					mask |= static_cast<uint8_t>(1u << i);
			}
			return mask;
		}
	}

	MeterLeds::MeterLeds(Editor& _editor, Controller& _controller)
	{
		// LED IDs follow the ledMeter_<L|R>_<index> convention from srvTrancy.rml.
		// Index 0 is the bottom LED (-15 dB), index 6 the top (OVER).
		for (size_t i = 0; i < kLedCount; ++i)
		{
			m_ledsLeft[i]  = _editor.findChild<Rml::Element>("ledMeter_L_" + std::to_string(i), false);
			m_ledsRight[i] = _editor.findChild<Rml::Element>("ledMeter_R_" + std::to_string(i), false);
		}

		// Cache the RmlComponent off whichever LED resolved first — repainting
		// happens once per gain update rather than per LED toggled.
		for (auto* e : m_ledsLeft)
		{
			if (e)
			{
				m_rmlComponent = juceRmlUi::RmlComponent::fromElement(e);
				break;
			}
		}

		// Force the LEDs to the hidden baseline. The CSS default is visible, so
		// the very first apply() must run a real diff against m_litMask = 0xFF.
		const auto changedL = apply(m_ledsLeft,  0, m_litMaskLeft);
		const auto changedR = apply(m_ledsRight, 0, m_litMaskRight);
		if ((changedL || changedR) && m_rmlComponent)
			m_rmlComponent->enqueueUpdate();

		// Match the existing LED-sysex listener pattern in sxxEditor.cpp — no
		// thread marshalling. parseMidiMessage runs on the JUCE message thread
		// when readMidiOut delivers events back to the host.
		m_listener.set(_controller.onMeterGainChanged,
			[this](const float _l, const float _r)
		{
			// No component, no LEDs. The render thread reads their properties, so they change under its lock.
			if (!m_rmlComponent)
				return;
			juceRmlUi::RmlInterfaces::ScopedAccess access(*m_rmlComponent);
			const auto cL = apply(m_ledsLeft,  computeMask(_l), m_litMaskLeft);
			const auto cR = apply(m_ledsRight, computeMask(_r), m_litMaskRight);
			if (cL || cR)
				m_rmlComponent->enqueueUpdate();
		});
	}

	MeterLeds::~MeterLeds() = default;

	bool MeterLeds::apply(const std::array<Rml::Element*, kLedCount>& _leds, const uint8_t _newMask, uint8_t& _oldMask) const
	{
		if (_newMask == _oldMask)
			return false;

		const auto diff = static_cast<uint8_t>(_newMask ^ _oldMask);
		for (size_t i = 0; i < kLedCount; ++i)
		{
			if (!(diff & (1u << i)))
				continue;
			auto* led = _leds[i];
			if (!led)
				continue;
			const bool lit = (_newMask & (1u << i)) != 0;
			led->SetProperty(Rml::PropertyId::Visibility,
				Rml::Property(static_cast<int>(lit ? Rml::Style::Visibility::Visible
				                                   : Rml::Style::Visibility::Hidden),
				              Rml::Unit::KEYWORD));
		}
		_oldMask = _newMask;
		return true;
	}
}
