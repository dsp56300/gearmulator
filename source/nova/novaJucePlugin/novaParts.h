#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "baseLib/event.h"

#include "juce_events/juce_events.h"	// juce::Timer

namespace Rml
{
	class Element;
}

namespace novaJucePlugin
{
	class Editor;
	class Controller;
	class NovaPartButton;

	// Manages the 8 performance-part controls: the part-select toggle buttons (top row) and the per-part
	// program-name fields (performance page). Both are PartButtons, so patches can be dragged/copied between
	// parts and from the patch browser. The name fields additionally display the part's current program name
	// and rename it in place on double-click. Part selection is performance-mode only; program mode dims the
	// buttons and keeps part 0 - except while the factory demo runs, where they select the demo track.
	class Parts : juce::Timer
	{
	public:
		Parts(Editor& _editor, Controller& _controller);
		~Parts() override;

		void selectPart(uint8_t _part);
		bool isPerformanceMode() const;

		// The demo started or stopped: the part buttons become its track selector, or go back to being
		// performance-mode only. Called by the editor's Demo button.
		void onDemoPlayingChanged();

	private:
		// True when the part buttons currently act as the demo's track selector instead of selecting a part.
		bool isDemoTrackSelect() const;

		void updateUiState();
		void updatePartName(uint8_t _part) const;
		void renamePart(uint8_t _part) const;

		void timerCallback() override;

		Editor& m_editor;
		Controller& m_controller;

		struct Part
		{
			std::unique_ptr<NovaPartButton> button;		// the partSelect toggle
			std::unique_ptr<NovaPartButton> nameButton;	// the per-part program-name field (also draggable)
			Rml::Element* name = nullptr;
			Rml::Element* midiActive = nullptr;			// the MIDI-activity ring overlaid on the partSelect toggle
		};
		std::array<Part, 8> m_parts;

		// Demo track the user last picked, so the buttons show which one is playing. The demo always starts on
		// its first track (the editor's Demo button presses part button 1), which is this button 0.
		uint8_t m_demoPart = 0;

		// Per-part MIDI-activity flags, set from onPartMidiActivity (message thread) and consumed + cleared by the
		// timer so a ring stays lit while MIDI keeps arriving and goes dark ~1 tick (50 ms) after it stops.
		std::array<bool, 8> m_midiActivity{};

		baseLib::EventListener<std::array<char, 44>> m_onLcdChanged;	// follows the demo track the LCD reports as "(n)"
		baseLib::EventListener<uint8_t> m_onCurrentPartChanged;
		baseLib::EventListener<bool> m_onModeChanged;
		baseLib::EventListener<uint8_t> m_onProgramNameChanged;
		baseLib::EventListener<uint8_t> m_onPartMidiActivity;
	};
}
