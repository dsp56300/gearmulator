#include "JadeEditor.h"

#include "JadeController.h"
#include "JadeLcd.h"
#include "jadeLib/jadeSysex.h"
#include "jadeLib/jadetypes.h"

#include "jucePluginEditorLib/patchmanager/patchmanager.h"
#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlEventListener.h"
#include "RmlUi/Core/Element.h"

namespace jadeJucePlugin
{
	namespace
	{
		using B = jadeLib::Button;
		using L = jadeLib::Led;

		// Front-panel momentary buttons: RML element id → jadeLib::Button.
		struct ButtonMap { const char* id; B button; };
		constexpr ButtonMap g_buttons[] =
		{
			// soft keys below the LCD
			{"btF1", B::F1}, {"btF2", B::F2}, {"btF3", B::F3},
			{"btF4", B::F4}, {"btF5", B::F5}, {"btF6", B::F6},
			{"btExit", B::Exit},
			// value entry
			{"btDec", B::Dec}, {"btInc", B::Inc},
			// cursor
			{"btCursorUp", B::CursorUp}, {"btCursorDown", B::CursorDown},
			{"btCursorLeft", B::CursorLeft}, {"btCursorRight", B::CursorRight},
			// mode
			{"btPatchMode", B::Patch}, {"btRhythmMode", B::Rhythm},
		};

		// Part lamps 1–4 show tone switches, and 5–8 show tone selection.
		struct LedMap { L led; const char* id; };
		constexpr LedMap g_leds[] =
		{
			{L::Patch, "btPatchMode"}, {L::Rhythm, "btRhythmMode"},
			{L::Part1, "btToneSwitchA"}, {L::Part2, "btToneSwitchB"},
			{L::Part3, "btToneSwitchC"}, {L::Part4, "btToneSwitchD"},
			{L::Part5, "btToneSelectA"}, {L::Part6, "btToneSelectB"},
			{L::Part7, "btToneSelectC"}, {L::Part8, "btToneSelectD"},
		};
	}

	void Editor::bindLcd()
	{
		if (auto* lcdElem = findChild("lcd", false))
		{
			m_lcd = std::make_unique<JadeLcd>(*lcdElem, m_controller);

			// LCD name editing supports the temporary patch and rhythm kit.
			m_lcd->setPatchNameDoubleClickHandler([this]
			{
				if (!m_onPlayScreen || m_controller.getPlayMode() == Controller::PlayMode::Performance)
					return false;
				if (!m_lcd->getPatchNameArea())
					return false;
				openPatchNameEditor(m_lcd->getPatchNameArea());
				return true;
			});

			m_lcd->setCommonPatchNameHandler(
				[this] { return m_onPatchCommonGeneral; },
				[this]
				{
					if (m_lcd->getCommonPatchNameArea())
						openPatchNameEditor(m_lcd->getCommonPatchNameArea());
				});

			m_lcd->setValueStepHandler([this](const int _delta) { return handleValueStep(_delta); });

			// On a play screen each step can load an entire patch or expansion.
			m_lcd->setValueGestureFilter([this] { return !m_onPlayScreen; });

			m_lcd->setFkeyHoverHandler([this](const int _slot) { setFkeyHover(_slot); });

			juceRmlUi::EventListener::Add(lcdElem, Rml::EventId::Mousedown, [this](Rml::Event& _event)
			{
				if (_event.GetParameter("button", 0) != 1)
					return;
				_event.StopPropagation();
				m_controller.sendButton(static_cast<uint32_t>(B::Exit), true);
				juce::Timer::callAfterDelay(30, [this, alive = m_alive]
				{
					if (*alive)
						m_controller.sendButton(static_cast<uint32_t>(B::Exit), false);
				});
			});
		}
	}

	void Editor::bindPanelButtons()
	{
		for (const auto& b : g_buttons)
		{
			if (b.button == B::Inc || b.button == B::Dec)
				addValueButton(b.id, b.button == B::Inc ? 1 : -1);
			else
				addButton(b.id, static_cast<uint32_t>(b.button));
		}
		// Cache the F-key buttons so hovering the LCD's soft-key row can light
		// them (setFkeyHover). Optional per skin.
		for (uint32_t i = 0; i < m_fkeyButtons.size(); ++i)
			m_fkeyButtons[i] = findChild("btF" + std::to_string(i + 1), false);

		// Cache the lamp-LED elements and subscribe to the device's LED bitmap.
		m_ledElements.assign(static_cast<size_t>(L::Count), {});
		for (const auto& l : g_leds)
		{
			if (auto* e = findChild(l.id, false))
				m_ledElements[static_cast<size_t>(l.led)].push_back(e);
		}

		m_ledsChangedListener.set(m_controller.getSysexRemote().evLedsChanged,
			[this](const uint32_t _bitmap) { updateLeds(_bitmap); });

		updateLeds(0);
	}

	bool Editor::handleValueStep(const int _delta)
	{
		// Only a play screen selects a SOUND with the value controls; every other
		// screen edits a parameter field, which is the firmware's job. Bail out
		// there so nothing changes for normal editing.
		if (!m_onPlayScreen || _delta == 0)
			return false;

		// On a play screen the value controls never reach the firmware. Its own
		// cursor would change the program behind the browser's back - a full
		// load per step, clobbering the live temp record - which then misleads
		// prev/next and WRITE. They step the BROWSER when its neighbouring entry
		// is the right kind for the current mode, and are swallowed otherwise
		// (returning true consumes the press).
		auto* pm = getPatchManager();
		if (!pm)
			return true;

		// The browser lists patches and rhythm sets but no performances, and
		// activating an entry makes the unit follow it (activatePatch switches
		// modes to match the dump) - so stepping onto the wrong kind would drop
		// the user out of the mode they are in. Swallow those: select a matching
		// entry in the browser to step from instead.
		const auto mode = m_controller.getPlayMode();

		if (mode == Controller::PlayMode::Performance)
			return true;

		const auto part = pm->getCurrentPart();

		const auto neighbour = pm->getState().getNeighbourPreset(part, _delta > 0 ? 1 : -1).first;
		if (!neighbour)
			return true;
		if (jadeLib::sysex::isRhythmDump(neighbour->sysex) != (mode == Controller::PlayMode::Rhythm))
			return true;

		// Every step is a full patch load (dump + program change, occasionally an
		// expansion refit that reboots the board), so a single event must never
		// queue up an unbounded run of them.
		constexpr int kMaxStepsPerEvent = 4;

		for (int i = 0, steps = std::min(std::abs(_delta), kMaxStepsPerEvent); i < steps; ++i)
		{
			const bool ok = _delta > 0 ? pm->selectNextPreset(part) : pm->selectPrevPreset(part);
			if (!ok)
				break;	// nothing to step to, or the load itself failed
		}
		return true;
	}

	void Editor::addValueButton(const std::string& _id, const int _delta)
	{
		auto* bt = findChild<juceRmlUi::ElemButton>(_id, false);
		if (!bt)
			return;

		if (bt->HasAttribute("disabled"))
			return;

		const auto button = static_cast<uint32_t>(_delta > 0 ? B::Inc : B::Dec);

		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mousedown, [this, _delta, button](Rml::Event&)
		{
			m_valueButtonConsumed = handleValueStep(_delta);
			if (!m_valueButtonConsumed)
				m_controller.sendButton(button, true);
		});
		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mouseup, [this, button](Rml::Event&)
		{
			// A press the browser took never reached the device, so its release
			// must not either - otherwise the firmware sees a stray key-up.
			if (m_valueButtonConsumed)
			{
				m_valueButtonConsumed = false;
				return;
			}
			m_controller.sendButton(button, false);
		});
	}

	void Editor::addButton(const std::string& _id, const uint32_t _button)
	{
		auto* bt = findChild<juceRmlUi::ElemButton>(_id, false);
		if (!bt)
			return;

		// Skin-disabled buttons ("coming soon") stay inert.
		if (bt->HasAttribute("disabled"))
			return;

		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mousedown, [this, _button](Rml::Event&)
		{
			m_controller.sendButton(_button, true);
		});
		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mouseup, [this, _button](Rml::Event&)
		{
			m_controller.sendButton(_button, false);
		});
	}

	void Editor::sendToneSelect(const uint32_t _button)
	{
		m_controller.sendButton(_button, true);
		juce::Timer::callAfterDelay(30, [this, _button, alive = m_alive]
		{
			if (*alive)
				m_controller.sendButton(_button, false);
		});
	}

	void Editor::sendToneSelectChecked(const uint32_t _button, const uint32_t _gen, const int _attempt)
	{
		sendToneSelect(_button);

		// Confirm via the select lamp (Part5-8 mirror the tone-select state); a
		// swallowed tap leaves it unlit, so resend. Selecting the already-
		// selected tone finds its lamp lit from the start - instant success.
		juce::Timer::callAfterDelay(350, [this, _button, _gen, _attempt, alive = m_alive]
		{
			if (!*alive || m_toneSelectGen != _gen)
				return;

			const auto idx = _button - static_cast<uint32_t>(B::ToneSelectA);
			const auto bit = 1u << (static_cast<uint32_t>(L::Part5) + idx);
			if ((m_lastLeds & bit) != 0 || _attempt >= 2)
				return;

			sendToneSelectChecked(_button, _gen, _attempt + 1);
		});
	}

	void Editor::pressToneSelectF2(const uint32_t _gen, const int _attempt)
	{
		const auto f2 = static_cast<uint32_t>(B::F2);
		m_controller.sendButton(f2, true);
		juce::Timer::callAfterDelay(30, [this, f2, alive = m_alive]
		{
			if (*alive)
				m_controller.sendButton(f2, false);
		});

		// Watchdog: a busy firmware (patch dump parse, page redraw) can sleep
		// through the tap. Retry the tap itself; only once the retries are
		// spent is the select sent into the play screen as a last resort
		// (where muted tones drop it).
		juce::Timer::callAfterDelay(350, [this, _gen, _attempt, alive = m_alive]
		{
			if (!*alive || m_toneSelectGen != _gen || !m_pendingToneSelect)
				return;

			if (!m_onPlayScreen)
				return;	// page switch landed; updateLeds fires the select

			if (_attempt < 2)
			{
				pressToneSelectF2(_gen, _attempt + 1);
				return;
			}

			const auto button = m_pendingToneSelect;
			m_pendingToneSelect = 0;
			sendToneSelectChecked(button, _gen, 0);
		});
	}

	void Editor::updateLeds(const uint32_t _bitmap)
	{
		if (_bitmap == m_lastLeds)
			return;
		m_lastLeds = _bitmap;

		// Bit 24: the firmware is on one of the three per-mode play screens (see
		// Jade::computeLedBitmap). Controller reads the mode out of bits 25-26 of
		// this same bitmap, so getPlayMode() and this flag never disagree.
		m_onPlayScreen = (_bitmap & (1u << 24)) != 0;
		m_onPatchCommonGeneral = (_bitmap & (1u << 27)) != 0;

		// A tone select clicked on the play screen waits for the F2 page switch
		// (see the tone row click handler): send it only once the firmware
		// reports the play screen gone, with a small settle so the new page's
		// key handling is in place.
		if (!m_onPlayScreen && m_pendingToneSelect)
		{
			const auto button = m_pendingToneSelect;
			const auto gen = m_toneSelectGen;
			m_pendingToneSelect = 0;
			juce::Timer::callAfterDelay(30, [this, button, gen, alive = m_alive]
			{
				if (*alive)
					sendToneSelectChecked(button, gen, 0);
			});
		}

		for (size_t i = 0; i < m_ledElements.size(); ++i)
		{
			const bool lit = (_bitmap & (1u << i)) != 0;
			for (auto* e : m_ledElements[i])
				juceRmlUi::ElemButton::setChecked(e, lit);
		}

		// Tone rows: a row whose tone is switched OFF gets the "off"
		// class so its artwork dims. The row element is the tone SELECT button
		// (Part5-8 lamps); the on/off state is the tone SWITCH lamp (Part1-4).
		for (uint32_t i = 0; i < 4; ++i)
		{
			const bool on = (_bitmap & (1u << (static_cast<uint32_t>(L::Part1) + i))) != 0;
			for (auto* row : m_ledElements[static_cast<size_t>(L::Part5) + i])
				row->SetClass("off", !on);
		}
	}

	void Editor::setFkeyHover(const int _slot)
	{
		// Borrow the button's own :hover look rather than inventing a second
		// highlight, so every skin gets this for free. The pointer is over the
		// LCD, never over these buttons, so the context's own hover chain has
		// no say here and cannot fight us for the pseudo class.
		const auto set = [this](const int _index, const bool _hover)
		{
			if (_index >= 0 && m_fkeyButtons[static_cast<size_t>(_index)])
				m_fkeyButtons[static_cast<size_t>(_index)]->SetPseudoClass("hover", _hover);
		};

		if (_slot == m_hoveredFkey)
			return;

		set(m_hoveredFkey, false);
		m_hoveredFkey = _slot;
		set(m_hoveredFkey, true);
	}
}
