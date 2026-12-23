#include "mqEditor.h"

#include <juceRmlPlugin/skinConverter/skinConverterOptions.h>

#include "PluginProcessor.h"

#include "mqController.h"
#include "mqFrontPanel.h"
#include "mqPartSelect.h"
#include "mqPatchManager.h"
#include "mqLib/mqmiditypes.h"
#include "mqXphorm.h"
#include "mqXphormMap.h"

#include "mqLib/buttons.h"
#include "mqLib/mqbuildconfig.h"
#include "mqLib/romloader.h"

#include "baseLib/filesystem.h"

#include "synthLib/frontPanelSysex.h"
#include "synthLib/midiToSysex.h"

#include "jucePluginEditorLib/pluginDataModel.h"

#include "jucePluginLib/filetype.h"
#include "jucePluginLib/parameter.h"
#include "juceRmlPlugin/rmlTabGroup.h"
#include "juceRmlUi/rmlElemButton.h"

#include "RmlUi/Core/StringUtilities.h"

namespace mqJucePlugin
{
	namespace
	{
		// A Q boots from two files and reports them as "Q:<bootPath>+<osPath>", the microQ from a
		// single file. Show the file names only, the full paths do not fit and say nothing useful.
		std::string romDisplayName(std::string _filename)
		{
			if(_filename.rfind("Q:", 0) == 0)
				_filename.erase(0, 2);

			const auto sep = _filename.find('+');

			if(sep == std::string::npos)
				return baseLib::filesystem::getFilenameWithoutPath(_filename);

			return baseLib::filesystem::getFilenameWithoutPath(_filename.substr(0, sep)) + " + " +
			       baseLib::filesystem::getFilenameWithoutPath(_filename.substr(sep + 1));
		}
	}

	static constexpr uint32_t PlayModeListenerId = 1;

	Editor::Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: jucePluginEditorLib::Editor(_processor, _skin)
		, m_controller(dynamic_cast<Controller&>(_processor.getController()))
	{
	}

	void Editor::initPluginDataModel(jucePluginEditorLib::PluginDataModel& _model)
	{
		jucePluginEditorLib::Editor::initPluginDataModel(_model);

		// lets the skin conditionally show/hide model-specific UI, e.g. the Q-only step sequencer:
		//   data-class-juceConditionDisabled="deviceModel!='Q'"
		_model.set("deviceModel", mqLib::toString(m_controller.getModel()));
	}

	void Editor::create()
	{
		jucePluginEditorLib::Editor::create();

		m_frontPanel.reset(new FrontPanel(*this));

		auto disableButton = [](Rml::Element* _comp)
		{
			_comp->SetProperty(Rml::PropertyId::Opacity, Rml::Property(0.5f, Rml::Unit::NUMBER));
			_comp->SetProperty(Rml::PropertyId::PointerEvents, Rml::Style::PointerEvents::None);
		};

		auto disableByName = [this, &disableButton](const std::string& _button)
		{
			if (auto* bt = findChild(_button, false))
				disableButton(bt);
		};

		m_btPlayModeMulti = findChild("btPlayModeMulti", false);
		if(m_btPlayModeMulti)
		{
			if constexpr(mqLib::g_pluginDemo)
			{
				disableButton(m_btPlayModeMulti);
			}
			else
			{
				// Toggle based on the controller state, not on the button's checked state: the
				// button toggles itself on click (ElemButton), so deriving the target mode from
				// the visual state races that auto-toggle and cancels out. The visual state is
				// corrected by the onPlayModeChanged listener below.
				juceRmlUi::EventListener::AddClick(m_btPlayModeMulti, [this]
				{
					m_controller.setPlayMode(!m_controller.isMultiMode());
				});

				juceRmlUi::ElemButton::setChecked(m_btPlayModeMulti, m_controller.isMultiMode());
			}
		}

		// step sequencer page (Q only): Start/Stop presses the front panel button. The
		// press and release are sent back to back, the keyboard PIC latches the press
		// until the OS has sampled it in its round-robin button polling.
		if (auto* btSeqPlay = findChild("btSeqPlay", false))
		{
			juceRmlUi::EventListener::AddClick(btSeqPlay, [this]
			{
				std::vector<synthLib::SMidiEvent> events;
				synthLib::fp::sendButton(events, static_cast<uint32_t>(mqLib::Buttons::ButtonType::Play), true);
				synthLib::fp::sendButton(events, static_cast<uint32_t>(mqLib::Buttons::ButtonType::Play), false);
				m_controller.sendFrontPanel(std::move(events));
			});

			// the LED follows the actual run state, the button press only takes effect once the device
			// has processed it, and transport sync can toggle it without any click at all
			m_btSeqPlayLed = findChild("btSeqPlayLed", false);
			updateSeqRunLed();

			// per step: arm the next played MIDI note to be written into that step's note
			for (uint32_t step = 1; step <= 32; ++step)
			{
				char id[32];

				(void)snprintf(id, sizeof(id), "stepCol%02u", step);
				m_stepColumns[step - 1] = findChild(id, false);

				(void)snprintf(id, sizeof(id), "btStep%02uLearn", step);

				auto* btLearn = findChild(id, false);

				if (!btLearn)
					continue;

				char paramName[32];
				(void)snprintf(paramName, sizeof(paramName), "Step%02uNote1", step);

				const std::string param(paramName);
				m_seqLearnButtons.insert({param, btLearn});

				juceRmlUi::EventListener::AddClick(btLearn, [this, param] { toggleNoteLearn(param); });
			}

			m_seqRunTimer.startTimerHz(20);
		}

		// step sequencer transport sync toggle (Q only): follow the host's play/stop
		if (auto* btSeqSync = findChild("btSeqSync", false))
		{
			auto* btSeqSyncLed = findChild("btSeqSyncLed", false);
			auto& processor = dynamic_cast<AudioPluginAudioProcessor&>(getProcessor());

			auto reflect = [btSeqSync, btSeqSyncLed](const bool _on)
			{
				juceRmlUi::ElemButton::setChecked(btSeqSync, _on);
				if (btSeqSyncLed)
					juceRmlUi::ElemButton::setChecked(btSeqSyncLed, _on);
			};

			reflect(processor.isSeqTransportSyncEnabled());

			juceRmlUi::EventListener::AddClick(btSeqSync, [this, reflect]
			{
				auto& p = dynamic_cast<AudioPluginAudioProcessor&>(getProcessor());
				const auto newState = !p.isSeqTransportSyncEnabled();
				reflect(newState);
				p.setSeqTransportSync(newState);
			});
		}

		// step sequencer Init (Q only): reset the current part's pattern to its default
		if (auto* btSeqInit = findChild("btSeqInit", false))
		{
			juceRmlUi::EventListener::AddClick(btSeqInit, [this]
			{
				m_controller.initPattern(m_controller.getCurrentPart());
			});
		}

		m_btSave = findChild("btSave", false);
		if (m_btSave)
		{
			if constexpr (mqLib::g_pluginDemo)
			{
				disableButton(m_btSave);
			}
			else
			{
				juceRmlUi::EventListener::Add(m_btSave, Rml::EventId::Click, [this](const Rml::Event& _event)
				{
					onBtSave(_event);
				});
			}
		}

		if constexpr(mqLib::g_pluginDemo)
		{
			disableByName("btPageMulti");
			disableByName("btPageDrum");
		}

		m_btPresetPrev = findChild("btPresetPrev", false);
		m_btPresetNext = findChild("btPresetNext", m_btPresetPrev != nullptr);

		if (m_btPresetPrev)
		{
			juceRmlUi::EventListener::AddClick(m_btPresetPrev, [this]			{ onBtPresetPrev(); });
			juceRmlUi::EventListener::AddClick(m_btPresetNext, [this]			{ onBtPresetNext(); });
		}

		if(auto* xphorm = m_controller.getXphorm())
			m_xphormMap = std::make_unique<XphormMap>(*this, *xphorm);

		if(findChild("partSelectButton", false))
			m_partSelect.reset(new mqPartSelect(*this, m_controller));

		// bottom bar, optional: skins without the element are unaffected
		if(auto* romName = findChild("romName", false))
		{
			// the Q boots from a separate pair of files and has its own loader
			std::string name;

			if(m_controller.getModel() == mqLib::DeviceModel::Q)
			{
				const auto rom = mqLib::RomLoader::findQROM();
				if(rom.isValid())
					name = romDisplayName(rom.getFilename());
			}
			else
			{
				const auto rom = mqLib::RomLoader::findROM();
				if(rom.isValid())
					name = romDisplayName(rom.getFilename());
			}

			if(name.empty())
				name = "<none found>";

			romName->SetInnerRML(Rml::StringUtilities::EncodeRml("ROM loaded: " + name));
		}

		m_multiEditor = findChild("multiEditor", false);
		updateMultiEditorEnabled();

		m_controller.onPlayModeChanged.addListener(PlayModeListenerId, [this](bool)
		{
			if(m_btPlayModeMulti)
				rmlPlugin::TabGroup::setChecked(m_btPlayModeMulti, m_controller.isMultiMode());
			if(m_partSelect)
				m_partSelect->onPlayModeChanged();
			updateMultiEditorEnabled();
		});
	}

	void Editor::updateMultiEditorEnabled() const
	{
		// in single mode multi edits never reach the Q, they would switch it to multi mode
		if(m_multiEditor)
			setEnabled(m_multiEditor, m_controller.getModel() != mqLib::DeviceModel::Q || m_controller.isMultiMode());
	}

	void Editor::onCurrentPartChanged(const uint8_t _part)
	{
		jucePluginEditorLib::Editor::onCurrentPartChanged(_part);

		if(m_partSelect)
			m_partSelect->updateUiState();
	}

	void Editor::initSkinConverterOptions(rmlPlugin::skinConverter::SkinConverterOptions& _skinConverterOptions)
	{
		jucePluginEditorLib::Editor::initSkinConverterOptions(_skinConverterOptions);

		_skinConverterOptions.idReplacements.insert({"patchbrowser", "container-patchmanager"});
	}

	Editor::~Editor()
	{
		m_controller.onPlayModeChanged.removeListener(PlayModeListenerId);

		m_xphormMap.reset();
		m_partSelect.reset();
		m_frontPanel.reset();
	}

	void Editor::savePreset(const pluginLib::FileType& _type)
	{
		jucePluginEditorLib::Editor::savePreset(_type, [&](const juce::File& _file)
		{
			auto type = _type;
			const auto file = createValidFilename(type, _file);

			const auto part = m_controller.getCurrentPart();
			const auto p = m_controller.createSingleDump(mqLib::MidiBufferNum::SingleBankA, static_cast<mqLib::MidiSoundLocation>(0), part, part);
			if(!p.empty())
			{
				synthLib::SysexBufferList presets{p};
				appendXphormTarget(presets, part);
				jucePluginEditorLib::Editor::savePresets(_type, file, presets);
			}
		});
	}

	void Editor::saveArrangement(const pluginLib::FileType& _type)
	{
		jucePluginEditorLib::Editor::savePreset(_type, [&](const juce::File& _file)
		{
			auto type = _type;
			const auto file = createValidFilename(type, _file);

			pluginLib::patchDB::Data arrangement;
			if (!getPatchManager()->requestPatchForPart(arrangement, m_controller.getCurrentPart(), PatchManager::g_userDataArrangement))
				return;

			synthLib::SysexBufferList presets;
			synthLib::MidiToSysex::splitMultipleSysex(presets, arrangement);

			jucePluginEditorLib::Editor::savePresets(type, file, presets);
		});
	}

	void Editor::appendXphormTarget(synthLib::SysexBufferList& _presets, const uint8_t _part) const
	{
		// a sound that blends is saved with the sound it blends toward, see PatchManager
		auto* xphorm = m_controller.getXphorm();

		if (!xphorm)
			return;

		auto target = xphorm->getPresetTarget(_part);

		if (!target.empty())
			_presets.push_back(std::move(target));
	}

	void Editor::onBtSave(const Rml::Event& _event)
	{
		if (m_controller.isMultiMode())
			m_controller.requestMulti(mqLib::MidiBufferNum::MultiEditBuffer, mqLib::MidiSoundLocation::EditBufferFirstMultiSingle);

		juceRmlUi::Menu menu;

		uint32_t countAdded = getPatchManager()->createSaveMenuEntries(menu, "Single");

		if (m_controller.isMultiMode())
			countAdded += getPatchManager()->createSaveMenuEntries(menu, m_controller.getCurrentPart(), "Arrangement", PatchManager::g_userDataArrangement);

		// the Q's step sequencer pattern is saveable, too
		if(m_controller.getModel() == mqLib::DeviceModel::Q)
		{
			if(countAdded)
				menu.addSeparator();
			countAdded += getPatchManager()->createSaveMenuEntries(menu, "pattern", PatchManager::SaveTypePattern);
		}

		if(countAdded)
			menu.addSeparator();

		auto addEntry = [&](juceRmlUi::Menu& _menu, const std::string& _name, const std::function<void(pluginLib::FileType)>& _callback)
		{
			juceRmlUi::Menu subMenu;
			createExportFileTypeMenu(subMenu, _callback);

			_menu.addSubMenu(_name, std::move(subMenu));
		};

		addEntry(menu, "Export Current Single (Edit Buffer)", [this](const pluginLib::FileType& _type)
		{
			savePreset(_type);
		});

		if (m_controller.isMultiMode())
		{
			addEntry(menu, "Export Arrangement (Multi + Singles)", [this](const pluginLib::FileType& _type)
			{
				saveArrangement(_type);
			});
		}

		menu.runModal(_event);
	}

	void Editor::onBtPresetPrev() const
	{
		if (getPatchManager())
			getPatchManager()->selectPrevPreset(m_controller.getCurrentPart());
	}

	void Editor::onBtPresetNext() const
	{
		if (getPatchManager())
			getPatchManager()->selectNextPreset(m_controller.getCurrentPart());
	}

	void Editor::updateStepColumnDimming()
	{
		auto* param = m_controller.getParameter("PatLength", m_controller.getCurrentPart());

		if (!param)
			return;

		// PatLength is zero based: 0 selects a single step, 31 the full 32
		const auto length = static_cast<int32_t>(param->getUnnormalizedValue()) + 1;

		if (length == m_stepColumnsDimmedUpTo)
			return;

		m_stepColumnsDimmedUpTo = length;

		for (int32_t i = 0; i < static_cast<int32_t>(m_stepColumns.size()); ++i)
		{
			if (auto* col = m_stepColumns[i])
				col->SetClass("stepInactive", i >= length);
		}
	}

	void Editor::updateSeqRunLed()
	{
		if (!m_btSeqPlayLed)
			return;

		const auto running = dynamic_cast<AudioPluginAudioProcessor&>(getProcessor()).isSeqRunning();

		if (running == m_seqRunLedState)
			return;

		m_seqRunLedState = running;
		juceRmlUi::ElemButton::setChecked(m_btSeqPlayLed, running);
	}

	void Editor::setNoteLearnArmed(const std::string& _paramName, const bool _armed)
	{
		const auto it = m_seqLearnButtons.find(_paramName);

		if (it != m_seqLearnButtons.end())
			juceRmlUi::ElemButton::setChecked(it->second, _armed);
	}

	void Editor::toggleNoteLearn(const std::string& _paramName)
	{
		auto& processor = dynamic_cast<AudioPluginAudioProcessor&>(getProcessor());

		// disarm whatever was armed before, only one step can wait for a note
		if (!m_armedLearnParam.empty())
		{
			setNoteLearnArmed(m_armedLearnParam, false);

			const auto wasArmed = m_armedLearnParam;
			m_armedLearnParam.clear();

			if (wasArmed == _paramName)
			{
				processor.cancelNoteLearn();
				return;
			}
		}

		m_armedLearnParam = _paramName;
		setNoteLearnArmed(_paramName, true);
		processor.startNoteLearn(_paramName);
	}

	void Editor::updateNoteLearn()
	{
		if (m_seqLearnButtons.empty())
			return;

		std::string paramName;
		uint8_t note;

		if (!dynamic_cast<AudioPluginAudioProcessor&>(getProcessor()).consumeLearnedNote(paramName, note))
			return;

		setNoteLearnArmed(paramName, false);

		if (m_armedLearnParam == paramName)
			m_armedLearnParam.clear();

		if (auto* param = m_controller.getParameter(paramName, m_controller.getCurrentPart()))
			param->setUnnormalizedValueNotifyingHost(static_cast<int>(note), pluginLib::Parameter::Origin::Ui);
	}
}
