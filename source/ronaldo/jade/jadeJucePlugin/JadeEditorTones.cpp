#include "JadeEditor.h"

#include <algorithm>

#include "JadeController.h"
#include "jadeToneDragButton.h"
#include "jadeToneEnable.h"
#include "jadeToneMultiEdit.h"
#include "jadeLib/jadetypes.h"

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlMenu.h"
#include "RmlUi/Core/Element.h"

namespace jadeJucePlugin
{
	void Editor::handleToneRowPress(const uint32_t button, const bool shift)
	{
		// Dblclick follows the second press; ToneEnable handles solo there.
		const auto nowMs = juce::Time::getMillisecondCounterHiRes();
		const bool secondPress = !shift && button == m_lastToneRowDownButton &&
			nowMs - m_lastToneRowDownMs < 500.0;
		m_lastToneRowDownMs = secondPress ? 0.0 : nowMs;
		m_lastToneRowDownButton = button;
		if (secondPress)
			return;

		if (shift)
		{
			// Cancel any pending single-tone retry before pressing the chord.
			++m_toneSelectGen;
			m_selectedToneButtons.insert(button);
			for (const auto b : m_selectedToneButtons)
				m_controller.sendButton(b, true);
			juce::Timer::callAfterDelay(30, [this, buttons = m_selectedToneButtons, alive = m_alive]
			{
				if (!*alive)
					return;
				for (const auto b : buttons)
					m_controller.sendButton(b, false);
			});
			return;
		}

		m_selectedToneButtons = {button};
		const auto gen = ++m_toneSelectGen;

		if (!m_onPlayScreen || m_controller.getPlayMode() != Controller::PlayMode::Patch)
		{
			m_pendingToneSelect = 0;
			sendToneSelectChecked(button, gen, 0);
			return;
		}

		// Muted tones can only be selected after the firmware enters the WG page.
		m_pendingToneSelect = button;
		pressToneSelectF2(gen, 0);
	}

	void Editor::bindToneControls()
	{
		using B = jadeLib::Button;
		std::array<Rml::Element*, 4> toneRows{};
		const B buttons[] = {B::ToneSelectA, B::ToneSelectB, B::ToneSelectC, B::ToneSelectD};
		for (uint32_t tone = 0; tone < toneRows.size(); ++tone)
		{
			auto* row = findChild(std::string("btToneSelect") + static_cast<char>('A' + tone), false);
			if (!row)
				continue;
			toneRows[tone] = row;
			m_toneControls.push_back(row);
			const auto button = static_cast<uint32_t>(buttons[tone]);
			juceRmlUi::EventListener::Add(row, Rml::EventId::Mousedown, [this, button, tone](Rml::Event& event)
			{
				switch (event.GetParameter("button", 0))
				{
				case 0:
					handleToneRowPress(button, event.GetParameter("shift_key", 0) != 0);
					break;
				case 1:
				{
					event.StopPropagation();
					juceRmlUi::Menu menu;
					addToneMenuEntries(menu, tone);
					menu.runModal(event);
					break;
				}
				}
			});
		}

		for (uint32_t tone = 0; tone < toneRows.size(); ++tone)
		{
			const char letter = static_cast<char>('A' + tone);
			for (const auto* prefix : {"toneInt", "edToneInt"})
				if (auto* element = findChild(std::string(prefix) + letter, false))
					m_toneInt[tone].push_back(element);
			for (const auto* prefix : {"toneName", "edToneName"})
				if (auto* element = findChild(std::string(prefix) + letter, false))
					m_toneName[tone].push_back(element);
		}

		std::array<Rml::Element*, 4> toneSwitchButtons{};
		const char* toneSwitchIds[] = {"btToneSwitchA", "btToneSwitchB", "btToneSwitchC", "btToneSwitchD"};
		for (uint32_t i = 0; i < toneSwitchButtons.size(); ++i)
		{
			if (auto* e = findChild(toneSwitchIds[i], false))
			{
				toneSwitchButtons[i] = e;
				m_toneControls.push_back(e);
			}
		}

		// tone tabs (btTone0-3): right-click menu + drag-to-copy.
		std::array<Rml::Element*, 4> toneTabs{};
		std::array<Rml::Element*, 4> toneOnButtons{};
		for (uint32_t toneIdx = 0; toneIdx < 4; ++toneIdx)
		{
			auto* tab = findChild("btTone" + std::to_string(toneIdx), false);
			if (!tab)
				continue;
			toneTabs[toneIdx] = tab;
			toneOnButtons[toneIdx] = findChild("btToneOn" + std::to_string(toneIdx), false);

			m_toneControls.push_back(tab);
			if (toneOnButtons[toneIdx])
				m_toneControls.push_back(toneOnButtons[toneIdx]);

			juceRmlUi::EventListener::Add(tab, Rml::EventId::Mousedown, [this, toneIdx](Rml::Event& _event)
			{
				if (_event.GetParameter("button", 0) != 1)
					return;
				_event.StopPropagation();
				juceRmlUi::Menu menu;
				addToneMenuEntries(menu, toneIdx);
				menu.runModal(_event);
			});

			// drag a tone tab onto another to copy the tone there
			m_toneDragButtons.push_back(std::make_unique<ToneDragButton>(tab, *this, toneIdx));
		}

		m_toneMultiEdit = std::make_unique<ToneMultiEdit>(m_controller, toneTabs);

		// jadeBeely's QUICK TONE EDIT boxes repeat the four ON buttons
		std::array<Rml::Element*, 4> toneOnMirrors{};
		for (uint32_t toneIdx = 0; toneIdx < 4; ++toneIdx)
			toneOnMirrors[toneIdx] = findChild("btQteToneOn" + std::to_string(toneIdx), false);

		m_toneEnable = std::make_unique<ToneEnable>(m_controller, toneOnButtons, toneSwitchButtons, toneRows, toneOnMirrors, toneTabs);
	}

	namespace
	{
		const char* toneSectionName(const std::string& suffix, bool inWaveGroup)
		{
			const auto starts = [&suffix](const char* prefix) { return suffix.rfind(prefix, 0) == 0; };
			if (starts("Tvf")) return "TVF";
			if (starts("Tva")) return "TVA";
			if (starts("Lfo1")) return "LFO1";
			if (starts("Lfo2")) return "LFO2";
			if (starts("Cs1") || starts("Cs2") || suffix == "VelocityCurve" || suffix == "HoldControlSw")
				return "CTRL";
			return inWaveGroup ? "WG" : "";
		}

		// a tone's parameters by section, names without the "ToneX" prefix
		std::vector<std::string> toneSection(const pluginLib::Controller& _controller, const std::string& _section)
		{
			std::vector<std::string> res;
			bool inWg = true;
			for (const auto& desc : _controller.getParameterDescriptions().getDescriptions())
			{
				const auto& name = desc.name;
				if (name.rfind("ToneA", 0) != 0)
					continue;
				const auto suffix = name.substr(5);
				if (suffix.rfind("Tvf", 0) == 0)
					inWg = false;
				if (_section == toneSectionName(suffix, inWg))
					res.push_back(suffix);
			}
			return res;
		}
	}

	void Editor::copyToneParams(const uint32_t _source, const uint32_t _target, const std::vector<std::string>& _suffixes) const
	{
		const std::string src = std::string("Tone") + static_cast<char>('A' + _source);
		const std::string dst = std::string("Tone") + static_cast<char>('A' + _target);
		for (const auto& suffix : _suffixes)
		{
			auto* from = m_controller.getParameter(src + suffix, 0);
			auto* to = m_controller.getParameter(dst + suffix, 0);
			if (from && to)
				to->setUnnormalizedValueNotifyingHost(from->getUnnormalizedValue(), pluginLib::Parameter::Origin::Ui);
		}
	}

	void Editor::copyPatchToneParams(const uint32_t _source, const uint32_t _target, const std::vector<std::string>& _prefixes) const
	{
		for (const auto& prefix : _prefixes)
		{
			auto* from = m_controller.getParameter(prefix + static_cast<char>('A' + _source), 0);
			auto* to = m_controller.getParameter(prefix + static_cast<char>('A' + _target), 0);
			if (from && to)
				to->setUnnormalizedValueNotifyingHost(from->getUnnormalizedValue(), pluginLib::Parameter::Origin::Ui);
		}
	}

	void Editor::openToneCopyMenu(const uint32_t _source, const uint32_t _target, const Rml::Element* _parent, const Rml::Vector2f& _position)
	{
		juceRmlUi::Menu menu;
		menu.addEntry("Copy Entire Tone", [this, _source, _target]
		{
			std::vector<uint8_t> bytes;
			if (m_controller.getToneBytes(_source, bytes))
				m_controller.sendToneBytes(_target, bytes);
		});
		menu.addSeparator();
		const std::pair<const char*, const char*> sections[] = {
			{"Copy WG", "WG"}, {"Copy TVF", "TVF"}, {"Copy TVA", "TVA"},
			{"Copy LFO1", "LFO1"}, {"Copy LFO2", "LFO2"}, {"Copy Control 1/2", "CTRL"}};
		for (const auto& [label, section] : sections)
		{
			menu.addEntry(label, [this, _source, _target, section = std::string(section)]
			{
				copyToneParams(_source, _target, toneSection(m_controller, section));
			});
		}
		menu.addSeparator();
		menu.addEntry("Copy Key Range", [this, _source, _target]
		{
			copyPatchToneParams(_source, _target, {"PatchKeyRangeLow", "PatchKeyRangeHigh"});
		});
		menu.addEntry("Copy Velocity Range", [this, _source, _target]
		{
			copyPatchToneParams(_source, _target, {"PatchVeloRange", "PatchVeloPoint", "PatchVeloFade"});
		});
		menu.runModal(_parent, _position);
	}

	void Editor::setupPaletteRows()
	{
		Rml::ElementList rows;
		getRmlRootElement()->QuerySelectorAll(rows, ".palRow");
		for (auto* row : rows)
		{
			uint32_t tone = 4;
			for (uint32_t t = 0; t < 4; ++t)
			{
				if (row->IsClassSet(std::string("palRow") + static_cast<char>('A' + t)))
					tone = t;
			}
			auto* sec = row->GetParentNode();
			while (sec && !sec->IsClassSet("palSec"))
				sec = sec->GetParentNode();
			if (tone > 3 || !sec)
				continue;

			juceRmlUi::EventListener::Add(row, Rml::EventId::Mousedown, [this, row, tone](Rml::Event& _event)
			{
				if (!juceRmlUi::helper::isContextMenu(_event))
					return;
				// a control keeps its own menu (MIDI learn, lock, ...)
				for (auto* e = _event.GetTargetElement(); e && e != row; e = e->GetParentNode())
				{
					if (e->HasAttribute("param"))
						return;
				}
				_event.StopPropagation();

				const std::string prefix = std::string("Tone") + static_cast<char>('A' + tone);

				// the row's parameters, in document order and each once: {name, name
				// without the tone and the LFO / CTRL number}. Without the number, a row
				// of LFO 1 matches one of LFO 2, CTRL 1 one of CTRL 2.
				std::vector<std::pair<std::string, std::string>> params;
				std::vector<Rml::Element*> stack{row};
				while (!stack.empty())
				{
					auto* e = stack.back();
					stack.pop_back();
					const auto name = e->GetAttribute<Rml::String>("param", "");
					if (name.rfind(prefix, 0) == 0)
					{
						auto key = name.substr(prefix.size());
						if ((key.rfind("Lfo", 0) == 0 && key.size() > 3) || (key.rfind("Cs", 0) == 0 && key.size() > 2))
						{
							const auto digit = key[0] == 'L' ? 3u : 2u;
							if (key[digit] >= '0' && key[digit] <= '9')
								key[digit] = '#';
						}
						const bool seen = std::any_of(params.begin(), params.end(), [&name](const auto& _p) { return _p.first == name; });
						if (!seen)
							params.emplace_back(name, key);
					}
					for (int i = e->GetNumChildren() - 1; i >= 0; --i)
						stack.push_back(e->GetChild(i));
				}

				juceRmlUi::Menu menu;
				menu.addEntry("Copy Row", [this, params]
				{
					m_paletteClipboard = {};
					for (const auto& [name, key] : params)
					{
						if (auto* p = m_controller.getParameter(name, 0))
							m_paletteClipboard.values.emplace_back(key, p->getUnnormalizedValue());
					}
				});

				const auto& values = m_paletteClipboard.values;
				const bool canPaste = !values.empty() && values.size() == params.size() &&
					std::all_of(params.begin(), params.end(), [&values](const auto& _p)
					{
						return std::any_of(values.begin(), values.end(), [&_p](const auto& _v) { return _v.first == _p.second; });
					});
				menu.addEntry("Paste Row", canPaste, false, [this, params]
				{
					for (const auto& [name, key] : params)
					{
						for (const auto& [k, value] : m_paletteClipboard.values)
						{
							if (k != key)
								continue;
							if (auto* p = m_controller.getParameter(name, 0))
								p->setUnnormalizedValueNotifyingHost(value, pluginLib::Parameter::Origin::Ui);
							break;
						}
					}
				});
				menu.runModal(_event);
			});
		}
	}

	void Editor::addToneMenuEntries(juceRmlUi::Menu& _menu, const uint32_t _toneIdx)
	{
		_menu.addEntry("Init Tone", [this, _toneIdx]
		{
			m_controller.initTone(_toneIdx);
		});
		_menu.addSeparator();
		_menu.addEntry("Copy Tone", [this, _toneIdx]
		{
			m_controller.copyTone(_toneIdx);
		});
		_menu.addEntry("Paste Tone", m_controller.hasToneClipboard(), false, [this, _toneIdx]
		{
			m_controller.pasteTone(_toneIdx);
		});
		_menu.addSeparator();
		_menu.addEntry("Copy Tone as Text", [this, _toneIdx]
		{
			const auto json = m_controller.toneToJson(_toneIdx);
			if (!json.empty())
				juce::SystemClipboard::copyTextToClipboard(juce::String(json));
		});
		const bool canPaste = m_controller.isToneJson(juce::SystemClipboard::getTextFromClipboard().toStdString());
		_menu.addEntry("Paste Tone from Text", canPaste, false, [this, _toneIdx]
		{
			m_controller.toneFromJson(_toneIdx, juce::SystemClipboard::getTextFromClipboard().toStdString());
		});
	}
}
