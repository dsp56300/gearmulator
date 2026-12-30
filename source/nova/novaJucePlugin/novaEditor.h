#pragma once

#include <array>
#include <memory>

#include "baseLib/event.h"

#include "jucePluginLib/parameterlistener.h"

#include "jucePluginEditorLib/pluginEditor.h"

#include "jucePluginLib/patchdb/patch.h"

namespace jucePluginEditorLib
{
	class FirmwareSelector;
	class Processor;
}

namespace nova
{
	class Rom;
}

namespace pluginLib
{
	class ParameterBinding;
}

namespace novaJucePlugin
{
	class Controller;
	class NovaAudioProcessor;

	class Editor final : public jucePluginEditorLib::Editor
	{
	public:
		Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin);
		~Editor() override;

		Editor(Editor&&) = delete;
		Editor(const Editor&) = delete;
		Editor& operator = (Editor&&) = delete;
		Editor& operator = (const Editor&) = delete;

		void create() override;
		void initPluginDataModel(jucePluginEditorLib::PluginDataModel& _model) override;
		void onFocusedParameterChanged(const std::string& _name, const std::string& _value) override;
		std::unique_ptr<jucePluginEditorLib::SettingsDeviceSpecific> createDeviceSpecificSettings(const std::string& _templateName, Rml::Element* _root) override;

		NovaAudioProcessor& getNovaProcessor() const { return m_processor; }
		Controller& getNovaController() const { return m_controller; }
		class NovaLcd* getLcd() const { return m_lcd.get(); }

		// True while the factory demo is running (started from the Demo button). The demo is a program-mode
		// feature, and while it plays the part buttons act as its track selector - see Parts::selectPart.
		bool isDemoPlaying() const { return m_demoPlaying; }

	private:
		// Tells once that a ROM without factory data, an OS update, has no factory sounds
		void showRomNotice();

		NovaAudioProcessor& m_processor;
		Controller& m_controller;
		std::unique_ptr<class NovaLcd> m_lcd;
		std::unique_ptr<jucePluginEditorLib::FirmwareSelector> m_romSelector;
		std::unique_ptr<class NovaModMatrix> m_modMatrix;
		std::unique_ptr<class Parts> m_parts;
		baseLib::EventListener<bool> m_onModeChanged;
		baseLib::EventListener<bool> m_onDrumModeChanged;   // toggles the "Drum Mode" overlay over the program page
		baseLib::EventListener<uint8_t> m_onPanelLedsChanged;   // lights the oscillator Solo buttons

		// Osc Width only applies to the Square / Double Saw waveforms - dim the knob for the others. The
		// listeners follow the waveform of the currently displayed part, so they are rebound on a part change.
		void updateOscWidthActive();
		void bindOscWidthListeners();
		std::array<pluginLib::ParameterListener, 3> m_onOscTypeChanged;
		baseLib::EventListener<uint8_t> m_onCurrentPartChanged;

		// Keeps the ROM name and the device model of the skin in line with the ROM that runs
		baseLib::EventListener<uint32_t> m_onRomChanged;

		bool m_demoPlaying = false;
	};
}
