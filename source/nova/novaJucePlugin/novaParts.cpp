#include "novaParts.h"

#include "novaController.h"
#include "novaEditor.h"
#include "novaPartButton.h"
#include "novaPluginProcessor.h"

#include "novaLib/novafrontpanel.h"	// nova::KeyCode - the demo track selector forwards the part keys

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlInplaceEditor.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/juceRmlComponent.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/StringUtilities.h"

#include <algorithm>
#include <string>

namespace novaJucePlugin
{
	namespace
	{
		// The factory demos of the model, which its first part buttons select while one plays; the rest stay dimmed.
		// The firmware starts demos 1-3 on the Supernova II and 1-2 on the Nova II and none from the buttons after
		// them (its OS 2.0 readme: "Two Part select buttons will now flash").
		uint8_t demoCount(const Editor& _editor)
		{
			const auto* rom = _editor.getNovaProcessor().getSelectedRom();
			return rom && rom->getDeviceType() == nova::DeviceType::Nova2 ? 2 : 3;
		}
	}

	Parts::Parts(Editor& _editor, Controller& _controller)
		: m_editor(_editor)
		, m_controller(_controller)
	{
		for(uint8_t i=0; i<static_cast<uint8_t>(m_parts.size()); ++i)
		{
			auto& part = m_parts[i];

			// The part-select toggle (top control row). Present on all pages.
			if(auto* btn = _editor.findChild("partSelect" + std::to_string(i), false))
			{
				part.button = std::make_unique<NovaPartButton>(btn, _editor, *this);
				part.button->initalize(i);
			}

			// The MIDI-activity ring overlaid on the part-select toggle. Optional - only present once the skin
			// provides it. Hidden until the timer lights it (see timerCallback).
			if(auto* led = _editor.findChild("partMidiActive" + std::to_string(i), false))
			{
				part.midiActive = led;
				juceRmlUi::helper::setVisible(led, false);
			}

			// The per-part program-name field (performance page). Optional - only present once the skin
			// provides it. It is a PartButton too (drag/drop) and renames the program in place on double-click.
			if(auto* name = _editor.findChild("partProgramName" + std::to_string(i), false))
			{
				part.name = name;
				part.nameButton = std::make_unique<NovaPartButton>(name, _editor, *this);
				part.nameButton->initalize(i);

				juceRmlUi::EventListener::Add(name, Rml::EventId::Dblclick, [this, i](Rml::Event& _event)
				{
					_event.StopPropagation();
					renamePart(i);
				});
			}
		}

		m_onCurrentPartChanged.set(m_controller.onCurrentPartChanged, [this](const uint8_t&)
		{
			updateUiState();
		});
		m_onModeChanged.set(m_controller.evModeChanged, [this](const bool&)
		{
			updateUiState();
		});
		m_onProgramNameChanged.set(m_controller.onProgramNameChanged, [this](const uint8_t& _part)
		{
			updatePartName(_part);
		});

		// While a demo plays the LCD names the track it is on as "(n)". Follow that instead of only lighting
		// what was last pressed, so the buttons stay right when the demo moves on by itself.
		m_onLcdChanged.set(m_controller.evLcdChanged, [this](const std::array<char, 44>& _lcd)
		{
			if(!isDemoTrackSelect())
				return;

			for(size_t i=0; i+2 < _lcd.size(); ++i)
			{
				if(_lcd[i] != '(' || _lcd[i+2] != ')')
					continue;

				const auto digit = _lcd[i+1];
				if(digit < '1' || digit > static_cast<char>('0' + demoCount(m_editor)))
					continue;

				const auto demoPart = static_cast<uint8_t>(digit - '1');
				if(demoPart == m_demoPart)
					return;

				m_demoPart = demoPart;
				updateUiState();
				return;
			}
		});

		// Per-part MIDI-activity LEDs: accumulate activity flags from the controller and refresh the rings on a
		// timer, so brief bursts stay visible and sustained MIDI keeps them lit. Only when the skin has the rings.
		if(std::any_of(m_parts.begin(), m_parts.end(), [](const Part& _p){ return _p.midiActive != nullptr; }))
		{
			m_onPartMidiActivity.set(m_controller.onPartMidiActivity, [this](const uint8_t& _part)
			{
				if(_part < m_midiActivity.size())
					m_midiActivity[_part] = true;
			});

			startTimer(1000 / 20);	// 20 Hz refresh / ~50 ms decay
		}

		updateUiState();
	}

	Parts::~Parts() = default;

	bool Parts::isPerformanceMode() const
	{
		return m_controller.isPerformanceMode();
	}

	void Parts::onDemoPlayingChanged()
	{
		m_demoPart = 0;		// the demo always (re)starts on its first track
		updateUiState();
	}

	bool Parts::isDemoTrackSelect() const
	{
		// The demo is a program-mode feature; in performance mode the buttons stay part selectors.
		return !m_controller.isPerformanceMode() && m_editor.isDemoPlaying();
	}

	void Parts::selectPart(const uint8_t _part)
	{
		// While the factory demo plays, the hardware wires these buttons to its demo track selector rather
		// than to part selection, so forward the press to the front panel (KeyPart1-8, consecutive) instead.
		// There is nothing to select in program mode anyway, and this is the only way to switch demo track
		// from the plugin.
		if(isDemoTrackSelect())
		{
			if(_part >= demoCount(m_editor))
				return;

			// Light it right away for immediate feedback; the LCD listener confirms (or corrects) it once the
			// device reports which track it actually moved to.
			m_demoPart = _part;
			m_controller.pressFrontPanelButton(static_cast<uint8_t>(nova::KeyCode::KeyPart1 + _part));
			updateUiState();
			return;
		}

		// UI-side selection only (deliberately not pushed to the device - see novaEditor). Program mode plays
		// a single program, so the selection stays at part 0.
		if(!m_controller.isPerformanceMode())
			return;
		m_controller.setCurrentPart(_part);
		updateUiState();
	}

	void Parts::updateUiState()
	{
		const bool perf = m_controller.isPerformanceMode();
		const bool demo = isDemoTrackSelect();
		// In demo mode the buttons show the demo track; otherwise the selected part (part 0 in program mode).
		const auto cur = demo ? m_demoPart : (perf ? m_controller.getCurrentPart() : static_cast<uint8_t>(0));

		for(uint8_t i=0; i<static_cast<uint8_t>(m_parts.size()); ++i)
		{
			const auto& part = m_parts[i];
			if(part.button)
			{
				// Only the demo tracks are selectable while a demo plays; otherwise part selection is
				// performance-mode only.
				const bool enabled = demo ? (i < demoCount(m_editor)) : perf;
				part.button->setChecked(i == cur);
				part.button->getElement()->SetClass("disabled", !enabled);
			}
			updatePartName(i);
		}
	}

	void Parts::updatePartName(const uint8_t _part) const
	{
		if(_part >= m_parts.size())
			return;
		const auto& part = m_parts[_part];
		if(part.name)
			part.name->SetInnerRML(Rml::StringUtilities::EncodeRml(m_controller.getProgramName(_part)));
	}

	void Parts::renamePart(const uint8_t _part) const
	{
		if(_part >= m_parts.size())
			return;
		const auto& part = m_parts[_part];
		if(!part.name)
			return;
		new juceRmlUi::InplaceEditor(part.name, m_controller.getProgramName(_part),
			[this, _part](const std::string& _newName)
			{
				m_controller.setProgramName(_part, _newName);
			});
	}

	void Parts::timerCallback()
	{
		bool changed = false;
		Rml::Element* anyLed = nullptr;

		for(uint8_t i=0; i<static_cast<uint8_t>(m_parts.size()); ++i)
		{
			auto* led = m_parts[i].midiActive;
			if(!led)
				continue;
			anyLed = led;
			changed |= juceRmlUi::helper::setVisible(led, m_midiActivity[i]);
			m_midiActivity[i] = false;
		}

		if(changed && anyLed)
			juceRmlUi::RmlComponent::requestUpdate(anyLed);
	}
}
