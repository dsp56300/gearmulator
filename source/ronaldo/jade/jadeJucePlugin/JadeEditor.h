#pragma once

#include <cstdint>
#include <map>
#include <utility>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "baseLib/event.h"

#include "jucePluginEditorLib/pluginEditor.h"

namespace Rml
{
	class Element;
	class ElementFormControlInput;
}

namespace juceRmlUi
{
	class Menu;
}

namespace jadeLib::fw
{
	enum class PlayMode : uint8_t;	// firmwareHacks.h
}

namespace jadeJucePlugin
{
	class AudioPluginAudioProcessor;
	class Controller;
	class JadeLcd;
	class ToneDragButton;
	class ToneEnable;
	class ToneMultiEdit;

	class Editor final : public jucePluginEditorLib::Editor
	{
	public:
		Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin);
		~Editor() override;

		Editor(const Editor&) = delete;
		Editor(Editor&&) = delete;
		Editor& operator=(const Editor&) = delete;
		Editor& operator=(Editor&&) = delete;

		void create() override;

		// The only links are the multi-tone edit's (ToneMultiEdit), which the tone tabs show. An icon on every
		// linked control would clutter each view that shows tone parameters: tone pages, palette, common.
		bool supportsParameterLinkIcons() const override { return false; }

		std::unique_ptr<jucePluginEditorLib::SettingsDeviceSpecific> createDeviceSpecificSettings(const std::string& _templateName, Rml::Element* _root) override;

		AudioPluginAudioProcessor& getJadeProcessor() const;
		std::shared_ptr<bool> aliveFlag() const { return m_alive; }

		// After a tone was dropped onto another: what of it to copy (the whole
		// tone, one section, its key or velocity range)
		void openToneCopyMenu(uint32_t _source, uint32_t _target, const Rml::Element* _parent, const Rml::Vector2f& _position);

	private:
		void bindLcd();
		void bindDelayNoteButtons();
		void bindPanelButtons();
		void bindToneControls();
		void handleToneRowPress(uint32_t button, bool shift);

		// Wire a front-panel button element: mouse-down presses it, mouse-up
		// releases it (momentary). _button is a jadeLib::Button index.
		void addButton(const std::string& _id, uint32_t _button);

		// Inc/Dec, which select a patch while the play screen is up - see
		// handleValueStep. _delta is +1 for Inc, -1 for Dec.
		void addValueButton(const std::string& _id, int _delta);

		// press + timed release of a tone-select panel button
		void sendToneSelect(uint32_t _button);

		// sendToneSelect + confirmation: if the clicked tone's select lamp
		// (Part5-8) is still unlit after a beat, the tap was swallowed by a
		// busy firmware - resend, a bounded number of times. _gen guards
		// against a click that has been superseded.
		void sendToneSelectChecked(uint32_t _button, uint32_t _gen, int _attempt);

		// Tap F2 to leave the play screen for the WG page (the first half of a
		// tone-row click on the play screen), with a watchdog that retries the
		// tap if the screen never changes - only after the retries are spent is
		// the select sent into the play screen as a last resort.
		void pressToneSelectF2(uint32_t _gen, int _attempt);

		// A value-entry step (Inc/Dec, encoder, LCD drag or wheel). On the patch
		// play screen these choose a PATCH, so they are routed to the patch
		// browser and the device never sees them; anywhere else they edit a
		// parameter field and must reach the firmware untouched. Returns true
		// when the step was consumed.
		bool handleValueStep(int _delta);

		// Drive the lamp LEDs from the device's LED bitmap (bit i = jadeLib::Led i).
		void updateLeds(uint32_t _bitmap);
		void openPatchNameEditor(Rml::Element* _parent);
		void initPatchNameField(Rml::ElementFormControlInput* _field);
		void commitPatchNameField();

		// Show the F button for soft-key slot _slot (0..5, -1 = none) as hovered
		// while the pointer is over its label on the LCD.
		void setFkeyHover(int _slot);

		// Wire the nav-bar overlays (patch name, prev/next, tune drag, effects
		// dropdown, hamburger menu). All elements are optional per skin.
		void createNavBar();

		// Fill a right-click tone menu: Init / Copy / Paste (internal clipboard) +
		// Copy/Paste as Text (shareable JSON on the system clipboard), on the tone
		// tabs.
		void addToneMenuEntries(juceRmlUi::Menu& _menu, uint32_t _toneIdx);

		// Copies parameters from one tone to another, by name without the
		// "ToneX" prefix (tone section) or with the tone letter appended (the
		// patch's per-tone key and velocity ranges)
		void copyToneParams(uint32_t _source, uint32_t _target, const std::vector<std::string>& _suffixes) const;
		void copyPatchToneParams(uint32_t _source, uint32_t _target, const std::vector<std::string>& _prefixes) const;

		// Palette rows: right-click copies one tone's row of a section and pastes
		// it onto another tone's row of the same section, or of its twin (LFO 1 /
		// LFO 2, CTRL 1 / CTRL 2)
		void setupPaletteRows();
		struct PaletteClipboard
		{
			// param name without "ToneX" and without the LFO / CTRL number, value
			std::vector<std::pair<std::string, int>> values;
		};
		PaletteClipboard m_paletteClipboard;

		// Refresh everything derived from the controller's state mirror (patch
		// name, master tune display).
		void updateFromState();

		// Refill tone _tone's wave combos with the names of _source, when the
		// source or the fitted card changed since the last fill.
		void updateWaveCombos(uint32_t _tone, uint8_t _source, const std::shared_ptr<const std::vector<std::string>>& _names);
		void updateWaveSourceButtons();
		void openTapNoteMenu(const Rml::Event& _event, const std::string& _param);

		// Switch the patch controls on or off. A rhythm setup has no tones A-D,
		// so in rhythm mode the tone rows, their on/off chips and the tone tabs
		// are made unclickable and their wave labels blanked, and the
		// document gets the "rhythmMode" class that shows the skin's covers over
		// the patch pages.
		void setPatchControlsEnabled(bool _enabled);

		Controller& m_controller;

		std::unique_ptr<JadeLcd> m_lcd;

		// LED-bearing button elements, indexed by jadeLib::Led (empty if the skin
		// has no element for that lamp - a lamp may drive more than one).
		std::vector<std::vector<Rml::Element*>> m_ledElements;
		uint32_t m_lastLeds = 0xffffffff;

		baseLib::EventListener<uint32_t> m_ledsChangedListener;
		baseLib::EventListener<> m_stateUpdatedListener;
		baseLib::EventListener<jadeLib::fw::PlayMode> m_playModeListener;

		// Tone rows, on/off chips and tone tabs, whatever the skin has of them.
		std::vector<Rml::Element*> m_toneControls;
		bool m_patchControlsEnabled = true;

		// F1..F6 button elements (nullptr if the skin has none), shown as
		// hovered while the pointer is over their LCD label - see setFkeyHover.
		std::array<Rml::Element*, 6> m_fkeyButtons{};
		int m_hoveredFkey = -1;

		// Nav-bar overlay elements (optional per skin). The patch name may also
		// show elsewhere (jadeBeely's editor: edPatchName).
		std::vector<Rml::Element*> m_patchNames;
		// ... or as a text field the name is typed into (jadeBeely's editor)
		Rml::ElementFormControlInput* m_patchNameField = nullptr;
		Rml::Element* m_tuneValue = nullptr;

		// Tone wave labels: INT/CARD/EXP + number, wave name. The tone rows of
		// the panel skins, plus the tone cards of jadeBeely's editor (edToneInt*,
		// edToneName*).
		std::array<std::vector<Rml::Element*>, 4> m_toneInt{};
		std::array<std::vector<Rml::Element*>, 4> m_toneName{};

		// What each tone's wave combos were last filled with.
		std::array<int, 4> m_waveComboSource{-1, -1, -1, -1};
		std::array<std::shared_ptr<const std::vector<std::string>>, 4> m_waveComboNames{};

		// Whether a card is fitted in the CARD / EXP slot, as the wave source
		// buttons last showed it (-1 = not yet set up).
		std::array<int, 2> m_waveSlotFitted{-1, -1};

		// The time each delay tap had before a note length replaced it, so the
		// note menu's "Time" entry can go back to it.
		std::map<std::string, int> m_tapTimes;

		// Firmware is on a play screen - patch, performance or rhythm select
		// (LED bitmap bit 24). Which mode follows from Controller::getPlayMode.
		bool m_onPlayScreen = false;
		bool m_onPatchCommonGeneral = false;

		// Tone select waiting for the play screen to go away (the F2 page
		// switch of a tone-row click); fired by updateLeds, 0 = none.
		uint32_t m_pendingToneSelect = 0;

		// Bumped by every tone-row interaction; delayed retry/confirm callbacks
		// carry the value they were scheduled under and bail once superseded.
		uint32_t m_toneSelectGen = 0;

		// Last plain tone-row press, for double-click detection: RmlUi delivers
		// Dblclick right after the SECOND Mousedown, so that press must skip
		// the select sequence or it would race the solo that follows.
		double m_lastToneRowDownMs = 0.0;
		uint32_t m_lastToneRowDownButton = 0;

		// Inc/Dec press was consumed by the browser, so the matching release
		// must not be sent to the device either.
		bool m_valueButtonConsumed = false;

		// Tone-select buttons currently chorded via shift-click (jadeLib::Button
		// values); reset to the clicked tone on a plain click.
		std::set<uint32_t> m_selectedToneButtons;

		// tone tabs as drag source + drop target (drag tone -> tone = copy).
		std::vector<std::unique_ptr<ToneDragButton>> m_toneDragButtons;

		// multi-tone editing: shift-click secondaries, edits of the primary fan out
		// to them via parameter links (self-contained, see ToneMultiEdit).
		std::unique_ptr<ToneMultiEdit> m_toneMultiEdit;

		// per-tone on/off dot on the tabs (PatchLayerTone bit, see ToneEnable)
		std::unique_ptr<ToneEnable> m_toneEnable;

		// Alive flag for delayed callbacks (callAsync safety).
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

		// Master-tune drag state. Sends are throttled during the drag (each step
		// is a sysex write - an unthrottled stream wedges the firmware); the
		// label follows the drag immediately and the final value is flushed on
		// drag end.
		int m_tuneDragStart = 0;
		float m_tuneDragStartY = 0.0f;
		int m_tunePending = 0;
		uint32_t m_tuneLastSendMs = 0;

		void setTuneFromDrag(int _steps, bool _isDragEnd);
	};
}
