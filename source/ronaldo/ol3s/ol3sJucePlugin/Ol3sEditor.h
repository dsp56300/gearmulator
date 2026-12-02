#pragma once

#include "Ol3sButtons.h"

#include "ol3sLib/ol3smiditypes.h"

#include "jucePluginEditorLib/pluginEditor.h"

#include "jucePluginLib/parameterlistener.h"

#include "baseLib/event.h"

#include "juce_events/juce_events.h"

#include <array>

namespace jucePluginEditorLib
{
	class Processor;
}

namespace juceRmlUi
{
	class ElemComboBox;
}

namespace ol3sJucePlugin
{
	class Ol3sController;
	class Ol3sLcd;

	class Ol3sEditor final : public jucePluginEditorLib::Editor, private juce::AsyncUpdater, private juce::Timer
	{
	public:
		Ol3sEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin);
		~Ol3sEditor() override;

		Ol3sEditor(Ol3sEditor&&) = delete;
		Ol3sEditor(const Ol3sEditor&) = delete;
		Ol3sEditor& operator=(Ol3sEditor&&) = delete;
		Ol3sEditor& operator=(const Ol3sEditor&) = delete;

		void create() override;
		bool supportsParameterTooltips() const override { return false; }

	private:
		// the bottom bar's ROM name
		void updateRomName();

		void addButton(const std::string& _name, ButtonBit _bit);
		void toggleButton(ButtonBit _bit, bool _pressed);
		void installEncoder(Rml::Element* _encoder);
		static int toDetents(float _movement, float _perDetent, bool _fine, float& _accumulator);
		void turnEncoder(int _detents);
		void servicePush();
		void handleAsyncUpdate() override;
		void timerCallback() override;
		std::vector<synthLib::SMidiEvent> m_idleMidi;
		boss::ol3s::Algorithm getAlgorithm() const;
		void updateAssigns();
		void updateLeds(uint8_t _leds);

		Ol3sController& m_controller;

		std::unique_ptr<Ol3sLcd> m_lcd;
		pluginLib::ParameterListener m_algorithmListener;

		// One Control Assign row. Target, Min / Max and Mode are filled here
		// rather than from their parameters: entries, range and text depend on
		// the algorithm (ROM tables), the target and the source.
		struct AssignRow
		{
			Rml::Element* row = nullptr;
			juceRmlUi::ElemComboBox* target = nullptr;
			juceRmlUi::ElemComboBox* mode = nullptr;
			std::array<Rml::Element*, 2> range {};		// Min, Max sliders
			std::array<Rml::Element*, 2> rangeText {};
			pluginLib::Parameter* targetParam = nullptr;
			pluginLib::Parameter* sourceParam = nullptr;
			pluginLib::Parameter* modeParam = nullptr;
			std::array<pluginLib::Parameter*, 2> rangeParam {};
			std::array<pluginLib::ParameterListener, 5> listeners;
		};
		void updateAssign(AssignRow& _row);

		std::array<AssignRow, 4> m_assigns;
		bool m_updatingAssigns = false;	// ignore the controls' own Change events

		// Front-panel LEDs, driven by the device's LED SysEx (see
		// Ol3sEditor::updateLeds). The value/EFFECT LED and the UTILITY/CONTROL 1
		// button LEDs reflect firmware LED bits; the overload LEDs are computed
		// from the input peak on the device.
		Rml::Element* m_valueLed   = nullptr;
		Rml::Element* m_overloadL  = nullptr;
		Rml::Element* m_overloadR  = nullptr;
		Rml::Element* m_btUtility  = nullptr;
		Rml::Element* m_btControl1 = nullptr;
		uint8_t       m_lastLeds   = 0xff;

		baseLib::EventListener<std::vector<bool>> m_onLedMask;

		baseLib::EventListener<uint32_t> m_onFirmwareChanged;
		
		// NUMBER/VALUE knob (installEncoder)
		static constexpr float kEncoderDragThreshold = 4.0f;		// dp before a press becomes a drag
		static constexpr float kEncoderPixelsPerDetent = 8.0f;
		static constexpr uint32_t kPushHoldMs = 100;
		bool m_encoderDragged = false;
		float m_encoderDragStartY = 0.0f;
		float m_encoderDragLastY = 0.0f;
		float m_encoderDragAccum = 0.0f;
		float m_encoderWheelAccum = 0.0f;
		int m_pendingPushes = 0;
		bool m_pushBusy = false;	// a push or the gap after it is running
		bool m_pushHeld = false;
		uint32_t m_pushPhaseEnd = 0;
	};
}
