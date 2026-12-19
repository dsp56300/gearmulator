#include "jeEditor.h"

#include "jeAssign.h"
#include "jeController.h"
#include "jeLcd.h"
#include "jePartButton.h"
#include "jePartSelect.h"
#include "jePatchManager.h"
#include "jePluginProcessor.h"

#include "baseLib/filesystem.h"

#include "jeLib/je8080devices.h"

#include "jucePluginEditorLib/firmwareSelector.h"
#include "jucePluginEditorLib/frontPanel.h"
#include "jucePluginEditorLib/pluginDataModel.h"
#include "jucePluginEditorLib/pluginProcessor.h"

#include "juceRmlUi/rmlElemComboBox.h"

#include <functional>
#include <mutex>
#include <set>
#include <utility>

namespace jeJucePlugin
{
	namespace
	{
		// guards the ROM change callbacks that are queued to the message thread
		std::mutex& instancesMutex() { static std::mutex mutex; return mutex; }
		std::set<Editor*>& instances() { static std::set<Editor*> set; return set; }

		const char* getDeviceModelName(const jeLib::Rom& _rom)
		{
			return _rom.getDeviceType() == jeLib::DeviceType::Keyboard ? "keyboard" : "rack";
		}
	}

	Editor::Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: jucePluginEditorLib::Editor(_processor, _skin)
		, m_controller(dynamic_cast<Controller&>(_processor.getController()))
	{
		std::lock_guard lock(instancesMutex());
		instances().insert(this);
	}
	void Editor::create()
	{
		jucePluginEditorLib::Editor::create();

		m_firmwareSelector.reset(new jucePluginEditorLib::FirmwareSelector(*this, findChild<juceRmlUi::ElemComboBox>("romselector")));

		// the firmware selector follows a ROM switch on its own, the device model of the skin follows it here. A state
		// restored by the host switches the ROM on the host's thread
		m_onFirmwareChanged.set(getJeProcessor().evFirmwareChanged, [this](uint32_t)
		{
			juce::MessageManager::callAsync([this]
			{
				std::lock_guard lock(instancesMutex());
				if (instances().find(this) != instances().end())
					onFirmwareChanged();
			});
		});

		if (auto* lcd = findChild("lcd"))
			m_lcd.reset(new JeLcd(*this, lcd));

		jucePluginEditorLib::FrontPanel::Binding binding;
		binding.lcdCols = 20;
		binding.lcdRows = 2;
		binding.lcdSink = [this](const std::vector<uint8_t>& _cells)
		{
			if (m_lcd)
				m_lcd->setDeviceText(_cells);
		};
		binding.cgRamSink = [this](const std::array<uint8_t, 64>& _cgRam)
		{
			if (m_lcd)
				m_lcd->setCgRam(_cgRam);
		};
		m_frontPanel.reset(new jucePluginEditorLib::FrontPanel(*this, std::move(binding)));

		m_partSelect.reset(new PartSelect(*this));

		const auto writeButtons = findChildren("btWrite");

		for (auto* writeButton : writeButtons)
		{
			m_writeButtons.emplace_back(std::make_unique<JePartButton>(writeButton, *this));
			m_writeButtons.back()->initalize(static_cast<uint8_t>(JePart::Performance));

			juceRmlUi::EventListener::Add(writeButton, Rml::EventId::Click, [this](Rml::Event& _event)
			{
				onBtWrite(_event);
			});
		}

		m_assign.reset(new JeAssign(*this));

		for (const auto inc : {false, true})
		{
			auto* bt = findChild(inc ? "btInc" : "btDec", false);
			if (!bt)
				continue;

			juceRmlUi::EventListener::Add(bt, Rml::EventId::Mousedown, [this, inc](Rml::Event&) { onStepPressed(inc); });
			juceRmlUi::EventListener::Add(bt, Rml::EventId::Mouseup, [this](Rml::Event&) { onStepReleased(); });
			juceRmlUi::EventListener::Add(bt, Rml::EventId::Mouseout, [this](Rml::Event&) { onStepReleased(); });
		}

		addClick("btEdit", [this](Rml::Event& _event)
		{
			juceRmlUi::Menu menu;
			menu.addEntry("Rename Performance...", [this]
			{
				m_lcd->renamePerformance();
			});

			_event.StopPropagation();
			menu.runModal(_event);
		});

		addClick("btMenu", [this](Rml::Event& _event)
		{
			juceRmlUi::Menu menu;
			menu.addEntry("Rename Performance...", [this]
			{
				m_lcd->renamePerformance();
			});

			menu.addSeparator();

			createWritePatchesMenu(menu);

			_event.StopPropagation();
			menu.runModal(_event);
		});
	}

	void Editor::initPluginDataModel(jucePluginEditorLib::PluginDataModel& _model)
	{
		jucePluginEditorLib::Editor::initPluginDataModel(_model);

		_model.set("deviceModel", getDeviceModelName(getJeProcessor().getSelectedRom()));
	}

	Editor::~Editor()
	{
		{
			std::lock_guard lock(instancesMutex());
			instances().erase(this);
		}

		releaseButtons();

		m_firmwareSelector.reset();
		m_assign.reset();
		m_partSelect.reset();
		m_frontPanel.reset();
		m_lcd.reset();
	}

	void Editor::onFocusedParameterChanged(const std::string& _name, const std::string& _value)
	{
		// null while the base create() runs and in a skin without LCD
		if (m_lcd)
			m_lcd->setParameterDisplay(_name, _value);
	}

	AudioPluginAudioProcessor& Editor::getJeProcessor() const
	{
		return static_cast<AudioPluginAudioProcessor&>(getProcessor());
	}

	void Editor::onFirmwareChanged()
	{
		getPluginDataModel()->set("deviceModel", getDeviceModelName(getJeProcessor().getSelectedRom()));
	}

	void Editor::onStepPressed(const bool _inc)
	{
		auto* pm = getPatchManager();
		const auto part = pm->getCurrentPart();

		if (pm->getState().isValid(part))
		{
			if (_inc)
				pm->selectNextPreset(part);
			else
				pm->selectPrevPreset(part);
			return;
		}

		onStepReleased();

		// the two models scan their panel keys in different matrices
		if (getJeProcessor().getSelectedRom().getDeviceType() == jeLib::DeviceType::Rack)
			m_heldStepButton = _inc ? jeLib::je8080::kSwitch_Inc : jeLib::je8080::kSwitch_Dec;
		else
			m_heldStepButton = _inc ? jeLib::devices::kSwitch_ValueUp : jeLib::devices::kSwitch_ValueDown;

		m_controller.sendButton(*m_heldStepButton, true);
	}

	void Editor::onStepReleased()
	{
		if (!m_heldStepButton)
			return;

		m_controller.sendButton(*m_heldStepButton, false);
		m_heldStepButton.reset();

		// the synth stepped while the button was down, the editor reads back what it plays now
		m_controller.sendSystemRequest();
		m_controller.sendTempPerformanceRequest();
	}

	void Editor::initContextMenu(juceRmlUi::Menu& _menu)
	{
		// whether the demo plays is only known from the LCD
		if (!m_lcd || !getJeProcessor().getSelectedRom().isValid())
			return;

		juceRmlUi::Menu demo;

		for (uint32_t song = 1; song <= (isRack() ? 16u : 8u); ++song)
			demo.addEntry("Song " + std::to_string(song), [this, song] { playDemo(song); });

		// the JP-8080 has its songs 1 to 8 on the bank keys and 9 to 16 on the number keys
		demo.setItemsPerColumn(8);

		_menu.addSeparator();
		_menu.addSubMenu("Demo Songs", std::move(demo));

		if (!m_lcd->isDemo())
			return;

		_menu.addEntry("Stop Demo", [this]
		{
			const uint32_t button = isRack() ? jeLib::je8080::kSwitch_Exit : jeLib::devices::kSwitch_Exit;
			tapButtons({button});
		});
	}

	void Editor::onDemoChanged(const bool _playing)
	{
		if (!_playing)
		{
			// the demo played performances of its own, the editor reads back what the synth plays now
			m_controller.sendSystemRequest();
			m_controller.sendTempPerformanceRequest();
			return;
		}

		// the demo starts with song 1 and plays the songs in a row, picking one goes there. After the chord is released
		const auto song = std::exchange(m_pendingDemoSong, 0);
		if (song > 1)
			tapButtons({getDemoSongButton(song)}, 300);
	}

	bool Editor::isRack() const
	{
		// the two models scan their panel keys in different matrices
		return getJeProcessor().getSelectedRom().getDeviceType() == jeLib::DeviceType::Rack;
	}

	void Editor::playDemo(const uint32_t _song)
	{
		if (m_lcd->isDemo())
		{
			tapButtons({getDemoSongButton(_song)});
			return;
		}

		m_pendingDemoSong = _song;

		if (isRack())
			tapButtons({jeLib::je8080::kSwitch_Shift, jeLib::je8080::kSwitch_Exit});
		else
			tapButtons({jeLib::devices::kSwitch_Rec, jeLib::devices::kSwitch_Hold});
	}

	uint32_t Editor::getDemoSongButton(const uint32_t _song) const
	{
		// the JP-8080 picks songs 9 to 16 with its number keys, they follow the bank keys
		return isRack() ? jeLib::je8080::kSwitch_Bank1 + _song - 1 : jeLib::devices::g_numberKeys[_song - 1];
	}

	void Editor::tapButtons(const std::vector<uint32_t>& _buttons, const int _delay)
	{
		const auto later = [this](const int _ms, std::function<void()> _func)
		{
			juce::Timer::callAfterDelay(_ms, [this, func = std::move(_func)]
			{
				std::lock_guard lock(instancesMutex());
				if (instances().find(this) != instances().end())
					func();
			});
		};

		later(_delay, [this, _buttons]
		{
			releaseButtons();
			for (const auto button : _buttons)
				m_controller.sendButton(button, true);
			m_tappedButtons = _buttons;
		});

		later(_delay + 200, [this] { releaseButtons(); });
	}

	void Editor::releaseButtons()
	{
		// the editor may go away while a button is down, it must not stay down on the device
		for (const auto button : m_tappedButtons)
			m_controller.sendButton(button, false);
		m_tappedButtons.clear();
	}

	void Editor::onBtWrite(Rml::Event& _event) const
	{
		auto* pm = getPatchManager();
		if (!pm)
			return;

		_event.StopPropagation();

		juceRmlUi::Menu menu;

		createWritePatchesMenu(menu);

		menu.runModal(_event);
	}

	bool Editor::createWritePatchesMenu(juceRmlUi::Menu& _menu) const
	{
		auto* pm = getPatchManager();
		if (!pm)
			return false;

		juceRmlUi::Menu menuLower;
		juceRmlUi::Menu menuUpper;
		juceRmlUi::Menu menuPerformance;

		const auto numUpper = pm->createSaveMenuEntries(menuUpper, 0, "Patch Upper", 0);
		const auto numLower = pm->createSaveMenuEntries(menuLower, 1, "Patch Lower", 1);
		const auto numPerformance = pm->createSaveMenuEntries(menuPerformance, 0, "Performance", 2);

		if (numUpper)
			_menu.addSubMenu("Patch Upper", std::move(menuUpper));
		if (numLower)
			_menu.addSubMenu("Patch Lower", std::move(menuLower));
		if (numPerformance)
			_menu.addSubMenu("Performance", std::move(menuPerformance));

		return numUpper + numLower + numPerformance > 0;
	}
}
