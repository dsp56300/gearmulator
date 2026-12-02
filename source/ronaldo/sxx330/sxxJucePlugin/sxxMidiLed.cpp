#include "sxxMidiLed.h"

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
	MidiLed::MidiLed(Editor& _editor, Controller& _controller)
	{
		m_led = _editor.findChild<Rml::Element>("ledMidi", false);
		if (m_led)
			m_rmlComponent = juceRmlUi::RmlComponent::fromElement(m_led);

		// The LED element's CSS default is visible; force the off baseline.
		setLit(false);

		// onMidiActivity fires on the JUCE message thread (readMidiOut delivers the
		// device's MidiActivity pulse back to the host), so no thread marshalling.
		m_listener.set(_controller.onMidiActivity, [this]() { onActivity(); });
	}

	MidiLed::~MidiLed()
	{
		stopTimer();
	}

	void MidiLed::onActivity()
	{
		setLit(true);
		// Restart the hold on every event: the LED stays on while MIDI keeps coming
		// and switches off kHoldMs after the last one.
		startTimer(kHoldMs);
	}

	void MidiLed::timerCallback()
	{
		stopTimer();
		setLit(false);
	}

	void MidiLed::setLit(const bool _lit)
	{
		if (_lit == m_lit)
			return;
		m_lit = _lit;
		if (!m_led || !m_rmlComponent)
			return;
		// The render thread reads the property, and the timer runs outside any RmlUi event.
		juceRmlUi::RmlInterfaces::ScopedAccess access(*m_rmlComponent);
		m_led->SetProperty(Rml::PropertyId::Visibility,
			Rml::Property(static_cast<int>(_lit ? Rml::Style::Visibility::Visible
			                                    : Rml::Style::Visibility::Hidden),
			              Rml::Unit::KEYWORD));
		m_rmlComponent->enqueueUpdate();
	}
}
