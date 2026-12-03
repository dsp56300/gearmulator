#include "JadePluginEditorState.h"

#include "JadeController.h"

#include "jadeLib/jadetypes.h"
#include "jadeLib/romloader.h"

#include <functional>
#include <string>
#include "juceRmlUi/rmlMenu.h"

#include "JadeEditor.h"
#include "JadeProcessor.h"

#include "skins.h"

namespace jadeJucePlugin
{
	namespace
	{
		// Jade FX plays its audio input through the effects and no notes, its skin shows only those. Each build
		// offers its own skins, which the FX build keeps under its own config keys (both share Jade.xml)
		constexpr const char* g_fxSkinFile = "jadeBeelyFx.rml";

		std::vector<jucePluginEditorLib::Skin> skinsForBuild(const AudioPluginAudioProcessor& _processor)
		{
			const bool fx = !_processor.getProperties().isSynth;
			std::vector<jucePluginEditorLib::Skin> skins;
			for (const auto& skin : g_includedSkins)
			{
				if ((skin.filename == g_fxSkinFile) == fx)
					skins.push_back(skin);
			}
			return skins;
		}
	}

	PluginEditorState::PluginEditorState(AudioPluginAudioProcessor& _processor)
		: jucePluginEditorLib::PluginEditorState(_processor, _processor.getController(), skinsForBuild(_processor))
	{
		if (!_processor.getProperties().isSynth)
			setSkinConfigSuffix("FX");
		loadDefaultSkin();
	}

	PluginEditorState::~PluginEditorState()
	{
		*m_alive = false;
	}

	jucePluginEditorLib::Editor* PluginEditorState::createEditor(const jucePluginEditorLib::Skin& _skin)
	{
		return new Editor(m_processor, _skin);
	}
}

namespace jadeJucePlugin
{
	void PluginEditorState::initContextMenu(juceRmlUi::Menu& _menu)
	{
		jucePluginEditorLib::PluginEditorState::initContextMenu(_menu);

		auto& controller = dynamic_cast<Controller&>(m_processor.getController());

		// (no leading separator - the default menu already adds one before
		// invoking this hook)

		// Librarian: exchange the temp patch with a real device on the plugin's
		// own MIDI ports (settings), not the DAW MIDI routing.
		_menu.addEntry("Init Patch", [&controller]
		{
			controller.initTempPatch();
		});
		_menu.addEntry("Send Patch to MIDI", [this, &controller]
		{
			// Force a fresh snapshot even though ordinary front-panel edits are
			// mirrored live. The device answers asynchronously, so wait for it.
			controller.requestTempPatch();

			auto sendDumps = [this, &controller, alive = m_alive]
			{
				if (!*alive)
					return;
				std::vector<synthLib::SysexBuffer> dumps;
				if (!controller.getTempPatchDumps(dumps))
					return;
				for (auto& d : dumps)
				{
					synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor);
					ev.sysex = std::move(d);
					m_processor.getMidiPorts().send(ev);
				}
			};

			juce::Timer::callAfterDelay(350, sendDumps);
		});
		_menu.addEntry("Receive Patch from MIDI", [this]
		{
			// Ask the hardware for its temp patch; the reply arrives on the MIDI
			// input and flows into the emulated device (and the state mirror)
			// like any other incoming dump.
			synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor);
			ev.sysex = jadeLib::sysex::buildRQ1(
				jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0), jadeLib::sysex::PatchSize);
			m_processor.getMidiPorts().send(ev);
		});

		// Jade FX plays no notes: no wave cards to fit, no demo songs to play
		if (!m_processor.getProperties().isSynth)
		{
			_menu.addSeparator();
			_menu.addEntry("Reboot Device", [this]
			{
				m_processor.rebootDevice();
			});
			return;
		}

		_menu.addSeparator();
		
		// Expansion slots. The hardware has one SR-JV board slot and one data
		// card slot (SO-PCM1 / SO-JD80 share it), so each menu is a single
		// choice over what the ROM folder holds. Picking an entry refits that
		// slot, which recreates — and so reboots — the emulated device.
		{
			auto& proc = dynamic_cast<AudioPluginAudioProcessor&>(m_processor);

			const auto addSlotMenu = [&_menu](const std::string& _title,
				const std::vector<jadeLib::ExpansionFile>& _cards, const uint32_t _selected,
				std::function<void(uint32_t)> _select)
			{
				juceRmlUi::Menu sub;

				sub.addEntry("None", _selected == AudioPluginAudioProcessor::kNoCard,
					[_select] { _select(AudioPluginAudioProcessor::kNoCard); });

				if (!_cards.empty())
					sub.addSeparator();

				for (uint32_t i = 0; i < static_cast<uint32_t>(_cards.size()); ++i)
				{
					auto name = _cards[i].name;
					const auto dot = name.find_last_of('.');
					if (dot != std::string::npos)
						name = name.substr(0, dot);

					sub.addEntry(name, _selected == i, [_select, i] { _select(i); });
				}

				_menu.addSubMenu(_title, std::move(sub));
			};

			addSlotMenu("Expansion Board", proc.getSrjvCards(), proc.getSelectedSrjvCard(),
				[&proc](const uint32_t _i) { proc.selectSrjvCard(_i); });

			addSlotMenu("PCM Data Card", proc.getPcmCards(), proc.getSelectedPcmCard(),
				[&proc](const uint32_t _i) { proc.selectPcmCard(_i); });

			// Stack: the hardware's way to more voices, several units that share
			// the notes. Each one is a whole emulated unit on a CPU core of its
			// own; picking an entry recreates the device with that many.
			juceRmlUi::Menu stack;
			const auto units = proc.getStackUnits();

			stack.addEntry("Off (" + std::to_string(jadeLib::g_voicesPerUnit) + " voices)", units == 1,
				[&proc] { proc.selectStackUnits(1); });
			stack.addSeparator();

			for (uint32_t u = 2; u <= jadeLib::g_stackMaxUnits; ++u)
			{
				stack.addEntry(std::to_string(u) + " Units (" + std::to_string(u * jadeLib::g_voicesPerUnit) + " voices)",
					units == u, [&proc, u] { proc.selectStackUnits(u); });
			}

			_menu.addSubMenu("Stack Mode", std::move(stack));
		}

		_menu.addSeparator();

		_menu.addEntry("Demo Songs", [&controller, alive = m_alive]
		{
			// ROM Play is entered by chording Down + Exit on the panel
			controller.sendButton(static_cast<uint32_t>(jadeLib::Button::CursorDown), true);
			controller.sendButton(static_cast<uint32_t>(jadeLib::Button::Exit), true);
			juce::Timer::callAfterDelay(60, [&controller, alive]
			{
				if (!*alive)
					return;
				controller.sendButton(static_cast<uint32_t>(jadeLib::Button::Exit), false);
				controller.sendButton(static_cast<uint32_t>(jadeLib::Button::CursorDown), false);
			});
		});

		_menu.addEntry("Reboot Device", [this]
		{
			m_processor.rebootDevice();
		});
	}
}
