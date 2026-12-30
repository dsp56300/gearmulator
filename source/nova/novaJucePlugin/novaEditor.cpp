#include "novaEditor.h"

#include "novaLcd.h"
#include "novaModMatrix.h"
#include "novaParts.h"
#include "novaPatchManager.h"
#include "novaPluginProcessor.h"
#include "novaSettingsDspAudio.h"

#include "jucePluginEditorLib/firmwareSelector.h"
#include "jucePluginEditorLib/pluginDataModel.h"
#include "jucePluginEditorLib/pluginProcessor.h"
#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlElemComboBox.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlMenu.h"
#include "RmlUi/Core.h"

#include "jucePluginEditorLib/patchmanager/patchmanager.h"

#include "novaController.h"
#include "novaLib/novafrontpanel.h"

#include "baseLib/filesystem.h"
#include "jucePluginLib/pluginVersion.h"
#include "juceUiLib/messageBox.h"

#include <string>

namespace novaJucePlugin
{
	namespace
	{
		std::string romDisplayName(const nova::Rom* _rom)
		{
			if(!_rom || !_rom->isValid())
				return "no ROM loaded";
			return baseLib::filesystem::getFilenameWithoutPath(_rom->filename());
		}

		// Lets the skin hide what the loaded device does not have, e.g. parts 7 and 8 on the six-part Nova II
		const char* deviceModelName(const nova::Rom* _rom)
		{
			return _rom && _rom->getDeviceType() == nova::DeviceType::Nova2 ? "Nova2" : "Sn2";
		}
	}

	Editor::Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
	: jucePluginEditorLib::Editor(_processor, _skin)
	, m_processor(dynamic_cast<NovaAudioProcessor&>(_processor))
	, m_controller(dynamic_cast<Controller&>(_processor.getController()))
	{
	}

	Editor::~Editor()
	{
		m_parts.reset();
		m_modMatrix.reset();
		m_romSelector.reset();
		m_lcd.reset();
	}

	void Editor::showRomNotice()
	{
		const auto* rom = m_processor.getSelectedRom();
		if(!rom || rom->hasFactoryPresets())
			return;

		// once per ROM
		constexpr auto key = "romNoticeShown";
		const auto name = juce::String(baseLib::filesystem::getFilenameWithoutPath(rom->filename()));
		auto& config = m_processor.getConfig();
		if(config.getValue(key, "") == name)
			return;
		config.setValue(key, name);
		config.saveIfNeeded();

		genericUI::MessageBox::showOk(genericUI::MessageBox::Icon::Info, m_processor.getProperties().name,
			"The ROM '" + name.toStdString() + "' is an OS update. It has the operating system of the synth but no factory data.\n\n"
			"You can play, edit and load your own sounds. The factory programs, performances, drum maps and arpeggiator patterns are missing, "
			"and the factory demo does not play correctly.");
	}

	void Editor::create()
	{
		jucePluginEditorLib::Editor::create();

		auto* doc = getRmlComponent()->getDocument();
		if(!doc)
			return;

		showRomNotice();

		if(auto* lcdElement = doc->GetElementById("lcd"))
			m_lcd = std::make_unique<NovaLcd>(m_controller, lcdElement);

		if(auto* binding = getRmlParameterBinding())
			m_modMatrix = std::make_unique<NovaModMatrix>(m_controller, *binding, *doc);

		// Part-select buttons (top row) and the per-part program-name fields (performance page) are managed by
		// Parts: both are PartButtons (drag/drop + clipboard copy-paste of part patches), the name fields show
		// the part's program name and rename it in place on double-click, and part selection is UI-owned (the
		// device's own selection is intentionally NOT synced back - it would clobber the user's choice, e.g.
		// during the Write button's dump refresh). In program mode the buttons are dimmed and selection stays
		// at part 0.
		m_parts = std::make_unique<Parts>(*this, m_controller);

		auto onModeChanged = [this, doc](const bool _perfMode)
		{
			if(auto* prog = doc->GetElementById("btnProg"))
				juceRmlUi::ElemButton::setChecked(prog, !_perfMode);
			if(auto* perf = doc->GetElementById("btnPerf"))
				juceRmlUi::ElemButton::setChecked(perf, _perfMode);

			// Part settings do not exist in program mode, the hardware disables them there (BUG-10392)
			if(auto* overlay = doc->GetElementById("perfOnlyOverlay"))
				overlay->SetClass("visible", !_perfMode);

			// Controls that only work in program mode hide themselves in performance mode (see .perfMode in the skin)
			doc->SetClass("perfMode", _perfMode);

			// Leaving performance mode selects part 0 (Parts updates the buttons via its own subscriptions).
			if(!_perfMode)
				m_controller.setCurrentPart(0);
		};

		m_onModeChanged.set(m_controller.evModeChanged, onModeChanged);

		// Set initial state
		onModeChanged(m_controller.isPerformanceMode());

		// The oscillator section's Solo, done by the firmware as on the hardware (BUG-10375): a button presses the
		// source's select key and Solo, and is lit when the firmware lights both the Solo LED and that source's.
		struct SoloButton { const char* id; nova::KeyCode source; };
		static constexpr SoloButton soloButtons[] =
		{
			{"soloOsc1", nova::KeyCode::KeySourceOsc1},
			{"soloOsc2", nova::KeyCode::KeySourceOsc2},
			{"soloOsc3", nova::KeyCode::KeySourceOsc3},
			{"soloRing13", nova::KeyCode::KeySourceRing1x3},
			{"soloRing23", nova::KeyCode::KeySourceRing2x3},
			{"soloNoise", nova::KeyCode::KeySourceNoise}
		};
		for(const auto& b : soloButtons)
		{
			if(auto* el = doc->GetElementById(b.id))
			{
				juceRmlUi::EventListener::AddClick(el, [this, source = b.source]
				{
					m_controller.toggleOscSolo(static_cast<uint8_t>(source));
				});
			}
		}
		auto onPanelLedsChanged = [this, doc](uint8_t)
		{
			const bool soloOn = m_controller.isPanelLedOn(static_cast<uint8_t>(nova::KeyCode::KeySolo));
			for(const auto& b : soloButtons)
			{
				if(auto* el = doc->GetElementById(b.id))
				{
					const bool on = soloOn && m_controller.isPanelLedOn(static_cast<uint8_t>(b.source));
					juceRmlUi::ElemButton::setChecked(el, on);
				}
			}
		};
		m_onPanelLedsChanged.set(m_controller.evPanelLedsChanged, onPanelLedsChanged);
		onPanelLedsChanged(0);

		// Wire front panel button clicks
		auto addButtonHandler = [&](const char* _id, nova::KeyCode _keyCode)
		{
			if(auto* el = doc->GetElementById(_id))
			{
				juceRmlUi::EventListener::AddClick(el, [this, _keyCode]
				{
					m_controller.sendFrontPanelButton(static_cast<uint8_t>(_keyCode), true);
					// Delayed release after 100ms
					m_controller.callAfterDelay(100, [_keyCode](Controller& _c)
					{
						_c.sendFrontPanelButton(static_cast<uint8_t>(_keyCode), false);
					});
				});
			}
		};

		// Prog/Perf buttons only send the front-panel key. The dump re-fetch is driven solely by the
		// LCD-based mode detection in novaController (which requests the correct dump once the mode is
		// confirmed), so the button must NOT request anything itself — a fixed-delay request here raced
		// the mode detection and could fetch the wrong dump.
		addButtonHandler("btnProg", nova::KeyCode::KeyProgram);
		addButtonHandler("btnPerf", nova::KeyCode::KeyPerformance);
		for(const auto& [id, offset] : {std::pair{"btnPrev", -1}, std::pair{"btnNext", 1}})
		{
			if(auto* el = doc->GetElementById(id))
			{
				juceRmlUi::EventListener::AddClick(el, [this, offset = offset]
				{
					if(auto* pm = dynamic_cast<PatchManager*>(getPatchManager()))
						pm->step(m_controller.getCurrentPart(), offset);
				});
			}
		}
		// Write opens the patch manager's save menu (store the current program into a user bank),
		// mirroring the Save/Store button in the Virus and Nord editors. It no longer presses a
		// hardware key — the device edit buffer is captured via the patch manager instead.
		if(auto* el = doc->GetElementById("btnWrite"))
		{
			juceRmlUi::EventListener::Add(el, Rml::EventId::Click, [this](Rml::Event& _event)
			{
				auto* pm = getPatchManager();
				if(!pm)
					return;

				// Refresh the controller's state mirror from the device first, so edits made since the
				// last dump are captured in the saved patch. The device answers from its coherent cache
				// (typically within one audio callback) and the response is parsed while the menu — a
				// non-blocking popup — stays open. Mirrors the Virus editor's pre-request on save.
				m_controller.requestCurrentProgramDump();

				juceRmlUi::Menu menu;
				pm->createSaveMenuEntries(menu, "Program");

				// In performance mode also offer to store the whole arrangement (the performance/multi
				// setup plus all 8 part programs) as a single patch.
				if(m_controller.isPerformanceMode())
					pm->createSaveMenuEntries(menu, m_controller.getCurrentPart(), "Arrangement", PatchManager::g_userDataArrangement);

				menu.runModal(_event);
			});
		}
		// In drum mode a "Drum Mode" overlay covers the program page: a drum map's sound parameters can't be
		// edited per drum in a way that survives switching drums (the firmware recalls each slot) and can't be
		// automated (a drum is a note, not a channel), so the page is covered rather than left exposed as broken.
		m_onDrumModeChanged.set(m_controller.evDrumModeChanged, [doc](const bool& _drum)
		{
			if(auto* overlay = doc->GetElementById("drumModeOverlay"))
				overlay->SetClass("visible", _drum);
		});
		if(auto* overlay = doc->GetElementById("drumModeOverlay"))
			overlay->SetClass("visible", m_controller.isDrumMode());   // initial state

		// Plugin version and the firmware ROM that was loaded, shown next to the tab buttons like the other
		// synths do. With more than one ROM found, the ROM name becomes a dropdown that switches the device, like
		// the ROM selector of Osirus.
		if(auto* versionNumber = findChild("VersionNumber", false))
			versionNumber->SetInnerRML(Rml::StringUtilities::EncodeRml("v" + pluginLib::Version::getVersionString()));

		auto* romName = findChild("RomName", false);
		auto* romSelector = findChild<juceRmlUi::ElemComboBox>("RomSelector", false);

		if(romSelector)
			m_romSelector = std::make_unique<jucePluginEditorLib::FirmwareSelector>(*this, romSelector);

		m_onRomChanged.set(m_processor.evFirmwareChanged, [this, romName, romSelector](uint32_t)
		{
			// a project that is loaded selects its ROM from outside of the UI
			const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());

			// a reboot that found another ROM turns the name into the dropdown
			const auto selectable = romSelector && m_processor.getFirmwareNames().size() > 1;
			if(romSelector)
				romSelector->SetClass("visible", selectable);
			if(romName)
				romName->SetClass("hidden", selectable);

			const auto* rom = m_processor.getSelectedRom();
			if(romName)
				romName->SetInnerRML(Rml::StringUtilities::EncodeRml(romDisplayName(rom)));
			if(const auto& model = getPluginDataModel())
				model->set("deviceModel", deviceModelName(rom));
		});

		// Osc Width has no function unless the waveform is Square or Double Saw (BUG-10247), so dim the knob
		// for Saw / In 1 / In 2. The bound parameter belongs to the currently displayed part, so rebind on a
		// part change and refresh right away.
		bindOscWidthListeners();
		m_onCurrentPartChanged.set(m_controller.onCurrentPartChanged, [this](const uint8_t&)
		{
			bindOscWidthListeners();
		});

		// Demo: toggle start/stop
		// Start: Global -> Find -> part button 1 (enters demo mode, starts first demo)
		// Stop: Find (stops demo and exits demo mode)
		if(auto* el = doc->GetElementById("btnDemo"))
		{
			juceRmlUi::EventListener::AddClick(el, [this]
			{
				auto pressRelease = [this](nova::KeyCode _key, int _delayMs)
				{
					const auto send = [this, _key](const int _ms, const bool _pressed)
					{
						m_controller.callAfterDelay(_ms, [_key, _pressed](Controller& _c)
						{
							_c.sendFrontPanelButton(static_cast<uint8_t>(_key), _pressed);
						});
					};
					send(_delayMs, true);
					send(_delayMs + 100, false);
				};

				if(!m_demoPlaying)
				{
					m_demoPlaying = true;
					pressRelease(nova::KeyCode::KeyGlobal, 0);
					pressRelease(nova::KeyCode::KeyFind, 300);
					pressRelease(nova::KeyCode::KeyPart1, 600);	// part button 1 = the first demo
				}
				else
				{
					m_demoPlaying = false;
					pressRelease(nova::KeyCode::KeyFind, 0);
					// Return to normal display by re-entering current mode
					const auto modeKey = m_controller.isPerformanceMode()
						? nova::KeyCode::KeyPerformance : nova::KeyCode::KeyProgram;
					pressRelease(modeKey, 300);
				}

				// The part buttons double as the demo's track selector while it plays, so they have to be
				// enabled/dimmed as the demo starts and stops (program mode dims them otherwise).
				if(m_parts)
					m_parts->onDemoPlayingChanged();
			});
		}
	}

	void Editor::bindOscWidthListeners()
	{
		const auto part = m_controller.getCurrentPart();

		for(size_t i=0; i<m_onOscTypeChanged.size(); ++i)
		{
			auto* param = m_controller.getParameter("Osc" + std::to_string(i + 1) + "Type", part);
			if(!param)
				continue;
			m_onOscTypeChanged[i].set(param, [this](pluginLib::Parameter*)
			{
				updateOscWidthActive();
			});
		}

		updateOscWidthActive();
	}

	void Editor::updateOscWidthActive()
	{
		auto* comp = getRmlComponent();
		if(!comp)
			return;
		auto* doc = comp->getDocument();
		if(!doc)
			return;

		const auto part = m_controller.getCurrentPart();

		for(size_t i=0; i<m_onOscTypeChanged.size(); ++i)
		{
			auto* param = m_controller.getParameter("Osc" + std::to_string(i + 1) + "Type", part);
			if(!param)
				continue;

			// Waveforms: 0 = Square, 1 = Saw, 2 = In 1, 3 = In 2, 4 = Double Saw. Only the two pulse-based
			// ones have a width to modulate.
			const auto type = param->getUnnormalizedValue();
			const bool hasWidth = type == 0 || type == 4;

			if(auto* el = doc->GetElementById("osc" + std::to_string(i + 1) + "Width"))
				el->SetClass("inactive", !hasWidth);
		}
	}

	void Editor::initPluginDataModel(jucePluginEditorLib::PluginDataModel& _model)
	{
		jucePluginEditorLib::Editor::initPluginDataModel(_model);

		// updated when another ROM gets selected, see create()
		_model.set("deviceModel", deviceModelName(m_processor.getSelectedRom()));
	}

	std::unique_ptr<jucePluginEditorLib::SettingsDeviceSpecific> Editor::createDeviceSpecificSettings(const std::string& _templateName, Rml::Element* _root)
	{
		if(_templateName == "tus_settings_dspaudio_BlueGiant")
			return std::make_unique<SettingsDspAudio>(m_processor, _root);
		return jucePluginEditorLib::Editor::createDeviceSpecificSettings(_templateName, _root);
	}

	void Editor::onFocusedParameterChanged(const std::string& _name, const std::string& _value)
	{
		if(m_lcd)
			m_lcd->setCurrentParameter(_name, _value);
	}
}
