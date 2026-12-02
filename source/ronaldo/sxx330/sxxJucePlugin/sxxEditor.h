#pragma once

#include "jucePluginEditorLib/pluginEditor.h"
#include "jucePluginEditorLib/tempoSyncUi.h"

#include "jucePluginLib/patchdb/patch.h"
#include "sxxLib/types.h"
#include "synthLib/midiTypes.h"

#include "juce_events/juce_events.h"

namespace jucePluginEditorLib
{
	class Processor;
}

namespace sxxJucePlugin
{
	class SxxLcd;
	class SxxLcdSmall;
	class LcdMainParam;
	class Controller;
	class MeterLeds;
	class MidiLed;

	class Editor final : public jucePluginEditorLib::Editor, juce::Timer
	{
	public:
		Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin);
		~Editor() override;

		Editor(Editor&&) = delete;
		Editor(const Editor&) = delete;
		Editor& operator = (Editor&&) = delete;
		Editor& operator = (const Editor&) = delete;

		void create() override;

		void initSkinConverterOptions(rmlPlugin::skinConverter::SkinConverterOptions&) override;

		// every control shows its value below it
		bool supportsParameterTooltips() const override { return false; }

	private:
		// the ROM name and the algorithms its factory programs reach, again once a reboot found a ROM
		void updateRom();
		void addButton(const std::string& _name, sxxLib::ButtonType _type);
		void toggleButton(sxxLib::ButtonType _type, bool _pressed);

		// A drag over the PROGRAM digits or the wheel steps through the factory presets, unless the patch is edited
		void installProgramScroll();
		void stepProgram(int _steps);
		// the asterisk over the PROGRAM digits while the patch is edited
		void updateProgramModified();
		// The settings need the whole editor: folded, it opens on the parameters page, see triplex.lua
		void unfoldForSettings();

		// The D-330's "—": a note the unit does not follow, because its time was turned by hand. It is shown, the
		// unit has no edit for it, so it is not offered
		void hideNotesNotInForce();

		// Runs the unit while the host sends no audio, so the display follows a patch change with the transport
		// stopped. Shows the factory presets in the browser once it lists them
		void timerCallback() override;

		Controller& m_controller;

		baseLib::EventListener<uint8_t> onPartChanged;
		baseLib::EventListener<uint32_t> m_onFirmwareChanged;

		std::array<std::string, 4> m_activePatchNames;

		std::unique_ptr<SxxLcd> m_lcd;
		std::unique_ptr<SxxLcdSmall> m_lcdSmall;
		std::unique_ptr<LcdMainParam> m_lcdMainParam;	// a drag over the parameter on the display's second line edits it
		std::unique_ptr<MeterLeds> m_meterLeds;
		std::unique_ptr<MidiLed> m_midiLed;
		std::unique_ptr<jucePluginEditorLib::TempoSyncUi> m_tempoUi;	// the notes that make a time follow the host's tempo


		std::vector<synthLib::SMidiEvent> m_idleMidi;
		uint32_t m_factoryPresetsTicks = 0;	// timer ticks left to wait for the browser to list the factory presets

		baseLib::EventListener<> m_onDisplayProgramChanged;
		baseLib::EventListener<> m_onSettingsOpened;
		baseLib::EventListener<std::vector<bool>> m_onLedMask;
		float m_programDragY = 0.0f;
		int m_programTarget = -1;			// the factory preset a drag or the wheel asked for, loaded by the timer
		double m_lastProgramLoadMs = 0.0;
	};
}
