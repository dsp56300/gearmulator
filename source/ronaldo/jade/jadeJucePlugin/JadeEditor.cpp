#include "JadeEditor.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>

#include "JadeController.h"
#include "JadeLcd.h"
#include "JadePatchManager.h"
#include "JadeProcessor.h"
#include "JadeSettingsDspAudio.h"
#include "jadeToneDragButton.h"
#include "jadeToneEnable.h"
#include "jadeToneMultiEdit.h"

#include "jucePluginEditorLib/patchmanager/patchmanager.h"

#include "juceRmlPlugin/rmlParameterBinding.h"

#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlElemComboBox.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlMenu.h"
#include "juceRmlUi/rmlInplaceEditor.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Elements/ElementFormControlInput.h"
#include "RmlUi/Core/StringUtilities.h"

namespace jadeJucePlugin
{
	Editor::Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: jucePluginEditorLib::Editor(_processor, _skin)
		, m_controller(dynamic_cast<Controller&>(_processor.getController()))
	{
	}

	Editor::~Editor()
	{
		*m_alive = false;
	}

	void Editor::create()
	{
		jucePluginEditorLib::Editor::create();
		bindLcd();
		bindDelayNoteButtons();
		bindPanelButtons();
		bindToneControls();
		setupPaletteRows();
		createNavBar();
		m_controller.syncEditor();
	}

	void Editor::bindDelayNoteButtons()
	{
		Rml::ElementList noteButtons;
		getRmlRootElement()->QuerySelectorAll(noteButtons, "[note-param]");
		for (auto* button : noteButtons)
		{
			const auto param = button->GetAttribute<Rml::String>("note-param", "");
			juceRmlUi::EventListener::Add(button, Rml::EventId::Mousedown, [this, param](Rml::Event& _event)
			{
				if (_event.GetParameter("button", 0) != 0)
					return;
				_event.StopPropagation();
				openTapNoteMenu(_event, param);
			});
		}
	}

	void Editor::createNavBar()
	{
		// prev / next patch
		addClick("btPrev", [this](Rml::Event&)
		{
			if (auto* pm = getPatchManager())
				pm->selectPrevPreset(0);
		});
		addClick("btNext", [this](Rml::Event&)
		{
			if (auto* pm = getPatchManager())
				pm->selectNextPreset(0);
		});

		// hamburger: the default editor context menu
		addClick("btMenu", [this](Rml::Event& _event)
		{
			_event.StopPropagation();
			openMenu(_event);
		});

		// EFFECTS: global effect enables from the System area
		addClick("btFxMenu", [this](Rml::Event& _event)
		{
			juceRmlUi::Menu menu;
			for (uint32_t i = 0; i < Controller::EffectSwitchCount; ++i)
			{
				menu.addEntry(Controller::getEffectSwitchName(i), m_controller.getEffectSwitch(i), [this, i]
				{
					m_controller.setEffectSwitch(i, !m_controller.getEffectSwitch(i));
				});
			}
			_event.StopPropagation();
			menu.runModal(_event);
		});

		// bottom bar: loaded ROM name (version + donate are handled in the skin)
		if (auto* rom = findChild("romName", false))
			rom->SetInnerRML(getJadeProcessor().getSelectedRom().getName());

		// double-click the patch name to rename (sent to the synth via DT1;
		// the hardware name field is 16 chars). A skin may make it a text field
		// instead (jadeBeely's editor: an <input> as edPatchName).
		for (const auto* id : {"patchName", "edPatchName"})
		{
			auto* name = findChild(id, false);
			if (!name)
				continue;
			if (auto* field = dynamic_cast<Rml::ElementFormControlInput*>(name))
			{
				initPatchNameField(field);
				continue;
			}
			m_patchNames.push_back(name);
			juceRmlUi::EventListener::Add(name, Rml::EventId::Dblclick, [this, name](Rml::Event&)
			{
				openPatchNameEditor(name);
			});
		}

		// WRITE: save the current patch, je8086-style (menu of save targets from
		// the patch manager; requestPatchForPart supplies the data). Front-panel
		// edits are mirrored live, but requestTempPatch() still forces an exact
		// snapshot at WRITE time. It answers through the normal dump path, so open
		// the menu once the reply has had time to land (~350 ms covers both a local
		// board and a remote one).
		addClick("btWrite", [this](Rml::Event& _event)
		{
			auto* pm = getPatchManager();
			if (!pm)
				return;
			_event.StopPropagation();

			m_controller.requestTempPatch();

			auto* bt = _event.GetCurrentElement();
			auto openMenu = [this, bt, alive = m_alive]
			{
				if (!*alive)
					return;
				auto* pm2 = getPatchManager();
				if (!pm2)
					return;

				juceRmlUi::Menu menu;
				if (!pm2->createSaveMenuEntries(menu, 0, "Patch", 0))
					return;

				auto pos = bt->GetAbsoluteOffset(Rml::BoxArea::Border);
				pos.y += bt->GetBox().GetSize().y;
				menu.runModal(bt, pos);
			};

			juce::Timer::callAfterDelay(350, openMenu);
		});
		m_tuneValue = findChild("tuneValue", false);

		// master tune: drag up/down on the TUNE value box (4px per 0.2 Hz step)
		if (m_tuneValue)
		{
			juceRmlUi::EventListener::Add(m_tuneValue, Rml::EventId::Dragstart, [this](Rml::Event& _event)
			{
				m_tuneDragStart = m_controller.getMasterTune();
				m_tunePending = m_tuneDragStart;
				m_tuneDragStartY = _event.GetParameter("mouse_y", 0.0f);
			});
			juceRmlUi::EventListener::Add(m_tuneValue, Rml::EventId::Drag, [this](Rml::Event& _event)
			{
				const auto dy = m_tuneDragStartY - _event.GetParameter("mouse_y", 0.0f);
				setTuneFromDrag(m_tuneDragStart + static_cast<int>(dy * 0.25f), false);
			});
			juceRmlUi::EventListener::Add(m_tuneValue, Rml::EventId::Dragend, [this](Rml::Event&)
			{
				setTuneFromDrag(m_tunePending, true);
			});
			juceRmlUi::EventListener::Add(m_tuneValue, Rml::EventId::Dblclick, [this](Rml::Event&)
			{
				m_controller.setMasterTune(50);	// 440.0 Hz
				updateFromState();
			});
		}

		m_stateUpdatedListener.set(m_controller.evStateUpdated, [this] { updateFromState(); });

		// Not from updateLeds: the mode lives in the same LED bitmap, but the
		// controller decodes it in its OWN listener on that event, so reading it
		// back from there would race the listener order and lag a mode change by
		// one update. evPlayModeChanged fires after m_playMode is set, and only
		// on a real change.
		m_playModeListener.set(m_controller.evPlayModeChanged, [this](const Controller::PlayMode _mode)
		{
			// Tones and the patch pages belong to a patch; in rhythm mode they
			// would edit a record the unit is not playing.
			setPatchControlsEnabled(_mode != Controller::PlayMode::Rhythm);

			// The patch manager has already re-pointed the browser selection
			// and seeded the mirror with the record the firmware just loaded
			// (its own listener on this event runs first), so the top bar
			// picks that name up straight away.

			// The top-bar name follows the mode too (Controller::tempNameAddress)
			// and nothing else republishes it when only the mode changed.
			updateFromState();
		});

		// ...and sync once now: the event only fires on a CHANGE, so an editor
		// opened while the unit is already in rhythm mode would otherwise come up
		// with live-looking tone rows and patch pages.
		setPatchControlsEnabled(m_controller.getPlayMode() != Controller::PlayMode::Rhythm);

		updateFromState();
	}

	void Editor::setTuneFromDrag(int _steps, const bool _isDragEnd)
	{
		_steps = std::clamp(_steps, 0, 100);
		m_tunePending = _steps;

		// The label follows the drag immediately...
		if (m_tuneValue)
		{
			char hz[16];
			(void)snprintf(hz, sizeof(hz), "%.1f", static_cast<double>(Controller::masterTuneToHz(_steps)));
			m_tuneValue->SetInnerRML(hz);
		}

		// ...but the sysex writes are throttled: each one is a System-area DT1,
		// and an unthrottled per-pixel stream wedges the firmware. The final
		// value is always flushed when the drag ends.
		const auto now = juce::Time::getMillisecondCounter();
		if (!_isDragEnd && now - m_tuneLastSendMs < 100)
			return;

		m_tuneLastSendMs = now;
		m_controller.setMasterTune(_steps);	// no-op if unchanged
	}

	namespace
	{
		constexpr const char* g_waveSources[] = {"INT", "CARD", "EXP"};

		// SetInnerRML rebuilds the children and lays the whole document out again
		// even for the text it already has, and the state refreshes with every
		// parameter change, automation included: write only what differs.
		void setInnerRml(Rml::Element* _e, const Rml::String& _rml)
		{
			if (_e->GetInnerRML() != _rml)
				_e->SetInnerRML(_rml);
		}
	}

	void Editor::setPatchControlsEnabled(const bool _enabled)
	{
		if (_enabled == m_patchControlsEnabled)
			return;
		m_patchControlsEnabled = _enabled;

		// The patch pages (COMMON, the tone pages, palette, effects) edit the
		// temp patch whatever the mode, and a rhythm setup has its own common,
		// EQ and effects. A skin covers them while the document carries
		// "rhythmMode": the cover takes the clicks, the wheel and the hint, so
		// controls that set their own pointer-events stay out of reach too.
		if (auto* doc = getDocument())
			doc->SetClass("rhythmMode", !_enabled);

		for (auto* e : m_toneControls)
		{
			// pointer-events rather than only a skin class: RmlUi skips elements
			// whose pointer events are off when it hit-tests, so hover, press,
			// drag and the right-click menu all stop together without every skin
			// having to define a disabled look. The class is there so it can.
			// The property inherits, which covers the labels inside a row too.
			if (_enabled)
				e->RemoveProperty("pointer-events");
			else
				e->SetProperty("pointer-events", "none");

			e->SetClass("disabled", !_enabled);
		}

		if (_enabled)
		{
			updateFromState();	// repaint the labels blanked below
			return;
		}

		// A rhythm setup has no tones A-D, so these would keep describing
		// whatever patch happened to be loaded before the mode change.
		for (uint32_t i = 0; i < 4; ++i)
		{
			for (auto* e : m_toneInt[i])
				e->SetInnerRML("");
			for (auto* e : m_toneName[i])
				e->SetInnerRML("");
		}
	}

	void Editor::updateFromState()
	{
		for (uint32_t i = 0; m_patchControlsEnabled && i < 4; ++i)
		{
			const auto info = m_controller.getToneInfo(i);
			if (!info.valid)
				continue;

			if (!m_toneInt[i].empty())
			{
				char buf[16];
				const char* src = info.source < 3 ? g_waveSources[info.source] : "?";
				(void)snprintf(buf, sizeof(buf), "%s %u", src, info.wave + 1u);
				for (auto* e : m_toneInt[i])
					setInnerRml(e, buf);
			}

			// Names from the wave ROM of the source: the internal chips, or the
			// card fitted in the CARD / EXP slot.
			const auto names = m_controller.getWaveNames(info.source);

			if (!m_toneName[i].empty())
			{
				const auto& name = names && info.wave < names->size() ? (*names)[info.wave] : std::string();
				for (auto* e : m_toneName[i])
					setInnerRml(e, Rml::StringUtilities::EncodeRml(name));
			}

			updateWaveCombos(i, info.source, names);
		}

		updateWaveSourceButtons();

		for (auto* e : m_patchNames)
			setInnerRml(e, Rml::StringUtilities::EncodeRml(m_controller.getPatchName()));

		// the field follows the patch, but not while it is being typed in
		if (m_patchNameField && !m_patchNameField->IsPseudoClassSet("focus"))
		{
			const auto name = m_controller.getPatchName();
			if (m_patchNameField->GetValue() != name)
				m_patchNameField->SetValue(name);
		}

		if (m_tuneValue)
		{
			char hz[16];
			(void)snprintf(hz, sizeof(hz), "%.1f", static_cast<double>(Controller::masterTuneToHz(m_controller.getMasterTune())));
			setInnerRml(m_tuneValue, hz);
		}
	}

	void Editor::updateWaveCombos(const uint32_t _tone, const uint8_t _source, const std::shared_ptr<const std::vector<std::string>>& _names)
	{
		// Every wave number keeps an entry, so a patch made for another card
		// shows its number instead of being clamped into this one's range; the
		// menu only lists the waves the source has.
		if (m_waveComboSource[_tone] == _source && m_waveComboNames[_tone] == _names)
			return;
		m_waveComboSource[_tone] = _source;
		m_waveComboNames[_tone] = _names;

		const auto* binding = getRmlParameterBinding();
		if (!binding)
			return;

		const auto param = std::string("Tone") + static_cast<char>('A' + _tone) + "Wave";
		std::vector<Rml::Element*> elems;
		binding->getElementsForParameter(elems, param, 0, false);

		std::vector<juceRmlUi::ElemComboBox::Entry> entries;
		for (auto* e : elems)
		{
			auto* combo = dynamic_cast<juceRmlUi::ElemComboBox*>(e);
			if (!combo)
				continue;
			if (entries.empty())
			{
				entries.reserve(256);
				const auto count = _names && !_names->empty() ? _names->size() : 256;
				for (int w = 0; w < 256; ++w)
					entries.push_back({m_controller.getWaveText(_source, w), w, static_cast<size_t>(w) >= count});
			}
			combo->setEntries(entries);
		}
	}

	void Editor::updateWaveSourceButtons()
	{
		// CARD and EXP play from the PCM data card / expansion board slot. With
		// nothing fitted there the button is disabled, and its tip says where to
		// fit one. It keeps the pointer for the tip: a capture listener on its
		// group swallows the click instead.
		auto& proc = getJadeProcessor();
		const std::array<int, 2> fitted{
			proc.getSelectedPcmCard() != AudioPluginAudioProcessor::kNoCard ? 1 : 0,
			proc.getSelectedSrjvCard() != AudioPluginAudioProcessor::kNoCard ? 1 : 0};

		if (fitted == m_waveSlotFitted)
			return;

		const bool firstTime = m_waveSlotFitted[0] < 0;
		m_waveSlotFitted = fitted;

		const auto* binding = getRmlParameterBinding();
		if (!binding)
			return;

		static constexpr const char* tips[2] = {
			"No PCM data card is fitted. Choose one first: the menu at the top right, PCM Data Card.",
			"No expansion board is fitted. Choose one first: the menu at the top right, Expansion Board."};

		for (uint32_t t = 0; t < 4; ++t)
		{
			const auto param = std::string("Tone") + static_cast<char>('A' + t) + "WaveSource";
			std::vector<Rml::Element*> elems;
			binding->getElementsForParameter(elems, param, 0, false);

			for (auto* e : elems)
			{
				if (!dynamic_cast<juceRmlUi::ElemButton*>(e))
					continue;
				const auto slot = e->GetAttribute<int>("valueOn", 0) - 1;
				if (slot < 0 || slot > 1)
					continue;

				const bool off = !fitted[static_cast<size_t>(slot)];
				e->SetPseudoClass("disabled", off);
				if (off)
					e->SetAttribute("tip", tips[slot]);
				else
					e->RemoveAttribute("tip");

				if (firstTime && slot == 0 && e->GetParentNode())
				{
					juceRmlUi::EventListener::Add(e->GetParentNode(), Rml::EventId::Click, [](Rml::Event& _event)
					{
						const auto* target = _event.GetTargetElement();
						while (target && !dynamic_cast<const juceRmlUi::ElemButton*>(target))
							target = target->GetParentNode();
						if (target && target->IsPseudoClassSet("disabled"))
							_event.StopImmediatePropagation();
					}, true);
				}
			}
		}
	}

	void Editor::openTapNoteMenu(const Rml::Event& _event, const std::string& _param)
	{
		// A delay tap's top ten values are note lengths, timed by the delay's
		// tempo (the firmware's own), in this order.
		static constexpr const char* g_noteNames[] = {
			"1/16", "1/8 triplet", "1/8", "1/4 triplet", "1/8 dotted",
			"1/4", "1/2 triplet", "1/4 dotted", "1/2", "Whole"};
		constexpr int firstNote = 246;

		auto* param = m_controller.getParameter(_param, 0);
		if (!param)
			return;

		const auto value = param->getUnnormalizedValue();
		if (value < firstNote)
			m_tapTimes[_param] = value;
		const auto it = m_tapTimes.find(_param);
		const int time = it != m_tapTimes.end() ? it->second : 117;	// 440 ms

		const auto set = [this, alive = m_alive, _param](const int _value)
		{
			if (!*alive)
				return;
			if (auto* p = m_controller.getParameter(_param, 0))
				p->setUnnormalizedValueNotifyingHost(_value, pluginLib::Parameter::Origin::Ui);
		};

		juceRmlUi::Menu menu;
		menu.addEntry("Time " + param->getDescription().valueList.valueToText(time), value < firstNote, [set, time] { set(time); });
		menu.addSeparator();
		for (int i = 0; i < 10; ++i)
			menu.addEntry(g_noteNames[i], value == firstNote + i, [set, i] { set(firstNote + i); });
		menu.runModal(_event, 16);
	}

	void Editor::initPatchNameField(Rml::ElementFormControlInput* _field)
	{
		m_patchNameField = _field;
		_field->SetValue(m_controller.getPatchName());

		// Enter or leaving the field renames the patch, Escape puts the name back
		juceRmlUi::EventListener::Add(_field, Rml::EventId::Change, [this](const Rml::Event& _event)
		{
			if (_event.GetParameter("linebreak", false))
				m_patchNameField->Blur();
		});
		juceRmlUi::EventListener::Add(_field, Rml::EventId::Blur, [this](Rml::Event&)
		{
			commitPatchNameField();
		});
		juceRmlUi::EventListener::Add(_field, Rml::EventId::Keydown, [this](Rml::Event& _event)
		{
			if (juceRmlUi::helper::getKeyIdentifier(_event) != Rml::Input::KeyIdentifier::KI_ESCAPE)
				return;
			_event.StopPropagation();
			m_patchNameField->SetValue(m_controller.getPatchName());
			m_patchNameField->Blur();
		});
	}

	void Editor::commitPatchNameField()
	{
		if (!m_patchNameField)
			return;
		const auto name = m_patchNameField->GetValue();
		if (name != m_controller.getPatchName())
			m_controller.setPatchName(name);
	}

	void Editor::openPatchNameEditor(Rml::Element* const _parent)
	{
		if (!_parent)
			return;
		new juceRmlUi::InplaceEditor(_parent, m_controller.getPatchName(), [this](const std::string& _newName)
		{
			m_controller.setPatchName(_newName);
		});
	}

	std::unique_ptr<jucePluginEditorLib::SettingsDeviceSpecific> Editor::createDeviceSpecificSettings(const std::string& _templateName, Rml::Element* _root)
	{
		if (_templateName == "tus_settings_dspaudio_Jade")
			return std::make_unique<SettingsDspAudio>(*this, _root);
		return jucePluginEditorLib::Editor::createDeviceSpecificSettings(_templateName, _root);
	}

	AudioPluginAudioProcessor& Editor::getJadeProcessor() const
	{
		return static_cast<AudioPluginAudioProcessor&>(getProcessor());
	}
}
