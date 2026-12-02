#include "sxxEditor.h"

#include <algorithm>

#include <juceRmlPlugin/skinConverter/skinConverterOptions.h>

#include "sxxController.h"
#include "sxxLcd.h"
#include "sxxLcdMainParam.h"
#include "sxxLcdSmall.h"
#include "sxxMeterLeds.h"
#include "sxxMidiLed.h"
#include "sxxPatchManager.h"
#include "sxxPluginProcessor.h"

#include "baseLib/filesystem.h"

#include "sxxLib/romloader.h"
#include "sxxLib/frontPanel.h"
#include "sxxLib/srv330sysex.h"

#include "jucePluginEditorLib/pluginProcessor.h"
#include "jucePluginEditorLib/patchmanager/patchmanager.h"
#include "juceRmlUi/rmlElemButton.h"

#include "juceRmlUi/rmlElemComboBox.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlInterfaces.h"
#include "juceRmlUi/rmlMenu.h"

#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/StringUtilities.h"

namespace juceRmlUi
{
	class ElemButton;
}

namespace sxxJucePlugin
{
	namespace
	{
		// Strip every " (Type ...)" suffix so an algorithm shows its base structure name.
		std::string stripAlgorithmType(std::string_view _name)
		{
			std::string s(_name);
			for (std::string::size_type p; (p = s.find(" (Type")) != std::string::npos;)
			{
				const auto e = s.find(')', p);
				if (e == std::string::npos)
					break;
				s.erase(p, e - p + 1);
			}
			return s;
		}
	}

	Editor::Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: jucePluginEditorLib::Editor(_processor, _skin)
		, m_controller(dynamic_cast<Controller&>(_processor.getController()))
	{
	}
	void Editor::updateRom()
	{
		const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());

		if(auto* romName = findChild("romName", false))
		{
			// Only this device's ROM: the processor already filtered them by model and hands its first one to the
			// device, so anything else would name a firmware that is not the one running.
			const auto* proc = dynamic_cast<const Processor*>(&getProcessor());
			const auto& roms = proc->getRoms();

			romName->SetInnerRML(Rml::StringUtilities::EncodeRml(roms.empty() ? std::string("<No ROM found>") : roms.front().getName()));
		}

		// Restrict the algorithm dropdown to algorithms a factory program can produce.
		// The SRV-330's algorithm is program-bound (you recall a program that uses it),
		// and only ~33 of the firmware's 58 internal (structure x Type) algorithm slots
		// have a factory program. The other 25 are un-programmed variant slots that can't
		// be selected on the real unit either (the algorithm is never directly editable),
		// so they are hidden entries: left out of the menu and the wheel - every entry
		// shown actually loads - but still named when a patch from elsewhere uses one.
		//
		// SRV-330 only: the names come from its own table and the pruning is about its
		// structure x Type slots. The SDE-330 and SDX-330 list exactly their reachable
		// algorithms in the parameter description, which is what the combo shows by
		// default - overriding that here labelled them with SRV-330 reverb names.
		if (m_controller.getModel() == sxxLib::DeviceType::Srv)
		{
			if (auto* algoCombo = findChild<juceRmlUi::ElemComboBox>("AlgorithmNumber", false))
			{
				if (auto* proc = dynamic_cast<Processor*>(&getProcessor()))
				{
					std::vector<juceRmlUi::ElemComboBox::Entry> entries;
					for (uint8_t a = 0; a < static_cast<uint8_t>(sxxLib::srv330::Algorithm::Count); ++a)
					{
						const bool reachable = proc->findFirstProgramByAlgorithm(a) >= 0;
						entries.push_back({stripAlgorithmType(sxxLib::srv330::algorithmName(static_cast<sxxLib::srv330::Algorithm>(a))), a, !reachable});
					}
					algoCombo->setCollapseDuplicates(true);
					if (!entries.empty())
						algoCombo->setEntries(entries);
				}
			}
		}
	}

	void Editor::hideNotesNotInForce()
	{
		Rml::ElementList combos;
		getRmlRootElement()->GetElementsByTagName(combos, "combo");

		for (auto* element : combos)
		{
			auto* combo = dynamic_cast<juceRmlUi::ElemComboBox*>(element);
			const auto name = element->GetAttribute<Rml::String>("param", "");
			if (!combo || name.rfind("Note", 0) != 0)
				continue;

			const auto* parameter = m_controller.getParameter(name, 0);
			if (!parameter)
				continue;

			// as the parameter binding fills a combo, with 0 kept for display only
			std::vector<juceRmlUi::ElemComboBox::Entry> entries;
			const auto& range = parameter->getDescription().range;
			for (int value = range.getStart(); value <= range.getEnd(); ++value)
			{
				const auto text = parameter->getText(parameter->convertTo0to1(static_cast<float>(value)), 0);
				entries.push_back({text.toStdString(), value, value == 0});
			}
			combo->setEntries(entries);
		}
	}

	void Editor::create()
	{
		jucePluginEditorLib::Editor::create();

		updateRom();
		m_onFirmwareChanged.set(getProcessor().evFirmwareChanged, [this](uint32_t) { updateRom(); });

		if (auto* lcd = findChild("lcdSmall"))
		{
			m_lcdSmall.reset(new SxxLcdSmall(lcd));
		}

		if (auto* lcd = findChild("lcd"))
		{
			m_lcd.reset(new SxxLcd(lcd, m_lcdSmall.get(), static_cast<Processor&>(getProcessor())));
			m_lcdMainParam.reset(new LcdMainParam(lcd, m_controller));
		}

		m_meterLeds.reset(new MeterLeds(*this, m_controller));
		m_midiLed.reset(new MidiLed(*this, m_controller));
		m_tempoUi = std::make_unique<jucePluginEditorLib::TempoSyncUi>(*this, static_cast<Processor&>(getProcessor()).tempoSync());

		if (m_controller.getModel() == sxxLib::DeviceType::Sde)
			hideNotesNotInForce();

		onPartChanged.set(m_controller.onCurrentPartChanged, [this](const uint8_t& _part)
		{
			setCurrentPart(_part);
		});

		// Of the unit's own panel only BYPASS is left, with its LED. The plugin browses its patches itself, the
		// firmware's menus are not offered
		addButton("btBypass", sxxLib::ButtonType::SwitchTypeBypass);

		// SAVE stores the current program in the patch manager, in a new or an existing user bank
		addClick("btSave", [this](Rml::Event& _event)
		{
			// in a window of its own: folded, the editor is too short for the menu
			juceRmlUi::Menu menu;
			auto* bt = _event.GetCurrentElement();
			if (auto* pm = getPatchManager(); bt && pm && pm->createSaveMenuEntries(menu, 0, "Program", 0))
				menu.openPopupWindow(bt, bt->GetAbsoluteOffset(Rml::BoxArea::Border), bt->GetBox().GetSize(Rml::BoxArea::Border));
		});

		installProgramScroll();

		m_onSettingsOpened.set(onSettingsOpened, [this] { unfoldForSettings(); });

		m_onLedMask.set(m_controller.getFrontPanel().evLedMask, [this](const std::vector<bool>& _leds)
		{
			if (_leds.size() <= sxxLib::frontPanel::LedBypass)
				return;
			const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());
			if (const auto btBypass = findChild<juceRmlUi::ElemButton>("btBypass", false))
				btBypass->SetPseudoClass("ledOn", _leds[sxxLib::frontPanel::LedBypass]);
		});

		// about five seconds for the browser to list the factory presets, the ROM is read in the background
		m_factoryPresetsTicks = 500;
		startTimer(10);
	}

	void Editor::unfoldForSettings()
	{
		auto* doc = getDocument();
		if (!doc || !doc->IsClassSet("folded"))
			return;

		// the class right away, the variable for the project and for triplex.lua
		doc->SetClass("folded", false);
		getProcessor().getSkinVariables().set("folded", int64_t{0}, pluginLib::SkinVariables::Scope::Instance);

		if (auto* page = findChild("page_1_param", false))
			selectTabWithElement(page);
	}

	void Editor::timerCallback()
	{
		auto& processor = getProcessor();

		if (m_factoryPresetsTicks)
		{
			auto* pm = dynamic_cast<PatchManager*>(getPatchManager());
			if (!pm || pm->showFactoryPresets())
				m_factoryPresetsTicks = 0;
			else
				--m_factoryPresetsTicks;
		}

		// a drag loads a preset at most every 200 ms, the unit needs the time to switch, the last one it asked for
		// always loads
		if (m_programTarget >= 0)
		{
			const auto now = juce::Time::getMillisecondCounterHiRes();
			if (now - m_lastProgramLoadMs >= 200.0)
			{
				static_cast<Processor&>(processor).loadFactoryProgram(m_programTarget);
				m_programTarget = -1;
				m_lastProgramLoadMs = now;
			}
		}

		if (processor.isNonRealtime())
			return;

		m_idleMidi.clear();
		processor.getPlugin().serviceIdle(m_idleMidi, [&processor] { return !processor.isNonRealtime(); });
		if (!m_idleMidi.empty())
			m_controller.enqueueMidiMessages(m_idleMidi);
	}

	void Editor::installProgramScroll()
	{
		auto* digits = findChild("lcdSmall", false);
		if (!digits)
			return;

		// Drag events, not mouse moves: RmlUi sends a move to the element under the pointer only, and above the
		// window there is none. A drag keeps going to the element it started on. Up is the next preset, like the
		// wheel turned up
		juceRmlUi::EventListener::Add(digits, Rml::EventId::Dragstart, [this](Rml::Event& _event)
		{
			m_programDragY = juceRmlUi::helper::getMousePos(_event).y;
		});

		juceRmlUi::EventListener::Add(digits, Rml::EventId::Drag, [this](Rml::Event& _event)
		{
			constexpr float kPxPerStep = 12.0f;
			const auto y = juceRmlUi::helper::getMousePos(_event).y;
			const auto steps = static_cast<int>((m_programDragY - y) / kPxPerStep);
			if (steps == 0)
				return;
			m_programDragY -= static_cast<float>(steps) * kPxPerStep;
			stepProgram(steps);
		});

		juceRmlUi::EventListener::Add(digits, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
		{
			const auto delta = juceRmlUi::helper::getMouseWheelDelta(_event).y;
			if (delta == 0.0f)
				return;
			stepProgram(delta < 0.0f ? 1 : -1);
			_event.StopPropagation();
		});

		m_onDisplayProgramChanged.set(static_cast<Processor&>(getProcessor()).evDisplayProgramChanged, [this]
		{
			const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());
			updateProgramModified();
		});
		updateProgramModified();
	}

	void Editor::stepProgram(const int _steps)
	{
		auto& proc = static_cast<Processor&>(getProcessor());
		const auto count = proc.getNumPrograms();
		if (proc.isProgramModified() || count <= 0)
			return;

		// a patch that is no factory preset starts at the first one
		const auto from = m_programTarget >= 0 ? m_programTarget : (proc.getDisplayProgramNumber() >= 0 ? proc.getCurrentProgram() : -1);
		const auto to = from < 0 ? 0 : std::clamp(from + _steps, 0, count - 1);
		if (to != from)
			m_programTarget = to;
	}

	void Editor::updateProgramModified()
	{
		const bool modified = static_cast<Processor&>(getProcessor()).isProgramModified();
		if (auto* mark = findChild("programModified", false))
			mark->SetClass("shown", modified);
		if (auto* digits = findChild("lcdSmall", false))
			digits->SetClass("programLocked", modified);
	}

	void Editor::initSkinConverterOptions(rmlPlugin::skinConverter::SkinConverterOptions& _skinConverterOptions)
	{
		jucePluginEditorLib::Editor::initSkinConverterOptions(_skinConverterOptions);

		_skinConverterOptions.idReplacements.insert({"ContainerPatchManager", "container-patchmanager"});
	}

	Editor::~Editor()
	{
		stopTimer();
	}

	void Editor::addButton(const std::string& _name, sxxLib::ButtonType _type)
	{
		const auto bt = findChild<juceRmlUi::ElemButton>(_name);

		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mousedown, [this, _type](Rml::Event& _event)
		{
			toggleButton(_type, true);
		});

		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mouseup, [this, _type](Rml::Event& _event)
		{
			toggleButton(_type, false);
		});
	}

	void Editor::toggleButton(sxxLib::ButtonType _type, bool _pressed)
	{
		m_controller.sendButton(_type, _pressed);

		// Front-panel edits don't trigger any MIDI from the SRV-330 firmware (manual
		// §2 — only EXP-pedal CC and MIDI-THRU bypass are transmitted). Schedule a
		// delayed pull of the edit buffer so any parameter changes the user makes via
		// UP/DOWN/EDIT/etc. eventually show up in the JUCE editor. Repeated button
		// presses within the delay window coalesce to a single refresh.
		m_controller.requestEditBufferDelayed();
	}
}
