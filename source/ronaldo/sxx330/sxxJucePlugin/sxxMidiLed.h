#pragma once

#include "baseLib/event.h"

#include "juce_events/juce_events.h"

namespace juceRmlUi { class RmlComponent; }
namespace Rml { class Element; }

namespace sxxJucePlugin
{
	class Controller;
	class Editor;

	// Lights the editor's MIDI-activity LED whenever MIDI reaches the device — external
	// host/physical input as well as the editor's own traffic — and turns it back off
	// 100ms after the last event. Mirrors the meter-LED path: the device fires a
	// MidiActivity pulse, the controller re-broadcasts it as onMidiActivity, and this
	// class toggles the LED's visibility, holding it with a (restarting) debounce timer.
	class MidiLed final : private juce::Timer
	{
	public:
		MidiLed(Editor& _editor, Controller& _controller);
		~MidiLed() override;

	private:
		void onActivity();
		void timerCallback() override;
		void setLit(bool _lit);

		Rml::Element* m_led = nullptr;
		juceRmlUi::RmlComponent* m_rmlComponent = nullptr;
		bool m_lit = true;	// start "on" so the ctor's setLit(false) forces the hidden baseline
		baseLib::EventListener<> m_listener;

		static constexpr int kHoldMs = 100;
	};
}
