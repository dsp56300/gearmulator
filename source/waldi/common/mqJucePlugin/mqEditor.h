#pragma once

#include "jucePluginEditorLib/pluginEditor.h"

#include "juce_events/juce_events.h"

#include <array>
#include <map>
#include <string>

namespace jucePluginEditorLib
{
	class PluginDataModel;
	class Processor;
}

namespace mqJucePlugin
{
	class mqPartSelect;
	class Controller;
	class FrontPanel;
	class PatchManager;
	class XphormMap;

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

		void initSkinConverterOptions(rmlPlugin::skinConverter::SkinConverterOptions&) override;

		Controller& getMqController() const { return m_controller; }

		mqPartSelect* getPartSelect() const
		{
			return m_partSelect.get();
		}

	private:
		void initPluginDataModel(jucePluginEditorLib::PluginDataModel& _model) override;
		void onCurrentPartChanged(uint8_t _part) override;

		void savePreset(const pluginLib::FileType& _type);
		void saveArrangement(const pluginLib::FileType& _type);
		void appendXphormTarget(synthLib::SysexBufferList& _presets, uint8_t _part) const;

		void onBtSave(const Rml::Event& _event);
		void onBtPresetPrev() const;
		void onBtPresetNext() const;

		// step sequencer (Q only). The run state can also be changed by host transport sync, i.e. behind
		// the UI's back, and a learned note arrives on the midi thread, so poll both from a timer.
		void updateSeqRunLed();
		void updateNoteLearn();
		// steps beyond the pattern length are never played - dim their columns. Polled like the
		// run state because the length also changes with the part and whenever a pattern is loaded.
		void updateStepColumnDimming();
		void toggleNoteLearn(const std::string& _paramName);
		void setNoteLearnArmed(const std::string& _paramName, bool _armed);

		struct SeqRunTimer final : juce::Timer
		{
			explicit SeqRunTimer(Editor& _editor) : editor(_editor) {}
			void timerCallback() override { editor.updateSeqRunLed(); editor.updateNoteLearn(); editor.updateStepColumnDimming(); }
			Editor& editor;
		};

		// the Q can edit its multi in multi mode only, see mqLib::State::holdBackMultiData
		void updateMultiEditorEnabled() const;

		Controller& m_controller;

		std::unique_ptr<FrontPanel> m_frontPanel;
		std::unique_ptr<mqPartSelect> m_partSelect;
		Rml::Element* m_btPlayModeMulti = nullptr;
		Rml::Element* m_multiEditor = nullptr;
		Rml::Element* m_btSave = nullptr;
		Rml::Element* m_btPresetPrev = nullptr;
		Rml::Element* m_btPresetNext = nullptr;
		Rml::Element* m_btSeqPlayLed = nullptr;
		bool m_seqRunLedState = false;
		SeqRunTimer m_seqRunTimer{*this};

		std::array<Rml::Element*, 32> m_stepColumns{};			// step sequencer columns, index 0 = step 1
		int32_t m_stepColumnsDimmedUpTo = -1;					// last applied pattern length, -1 = nothing applied yet

		std::map<std::string, Rml::Element*> m_seqLearnButtons;	// step note parameter -> its Learn button
		std::string m_armedLearnParam;							// only one step can be armed at a time

		std::unique_ptr<XphormMap> m_xphormMap;
	};
}
