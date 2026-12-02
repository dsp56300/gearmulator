#include "Ol3sEditor.h"

#include "Ol3sController.h"
#include "Ol3sLcd.h"
#include "Ol3sProcessor.h"

#include "ol3sLib/frontPanel.h"

#include "jucePluginEditorLib/pluginProcessor.h"
#include "jucePluginEditorLib/patchmanager/patchmanager.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlElemComboBox.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlInterfaces.h"
#include "juceRmlUi/rmlMenu.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/Elements/ElementFormControlInput.h"
#include "RmlUi/Core/StringUtilities.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ol3sJucePlugin
{
	Ol3sEditor::Ol3sEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: jucePluginEditorLib::Editor(_processor, _skin)
		, m_controller(dynamic_cast<Ol3sController&>(_processor.getController()))
	{
	}

	Ol3sEditor::~Ol3sEditor()
	{
		stopTimer();
		cancelPendingUpdate();
	}

	void Ol3sEditor::timerCallback()
	{
		if (m_pushBusy)
			servicePush();

		m_idleMidi.clear();
		auto& processor = getProcessor();
		if (processor.isNonRealtime())
			return;
		processor.getPlugin().serviceIdle(m_idleMidi, [&processor] { return !processor.isNonRealtime(); });
		if (!m_idleMidi.empty())
			m_controller.enqueueMidiMessages(m_idleMidi);
	}

	void Ol3sEditor::updateRomName()
	{
		if (auto* rom = findChild("romName", false))
		{
			const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());
			const auto& processor = static_cast<Ol3sProcessor&>(getProcessor());
			rom->SetInnerRML(Rml::StringUtilities::EncodeRml(processor.getSelectedRom().getName()));
		}
	}

	void Ol3sEditor::create()
	{
		jucePluginEditorLib::Editor::create();
		startTimer(10);

		if (auto* lcdElem = findChild("lcd"))
		{
			m_lcd.reset(new Ol3sLcd(m_controller, *getRmlComponent(), lcdElem));
		}

		// LED overlays / button LEDs start off; the device's first LED SysEx
		// lights them. UTILITY / CONTROL 1 are also front-panel LED buttons whose
		// lit state comes from the firmware (P4DR), not a local toggle.
		m_valueLed   = findChild("encoderLed");
		m_overloadL  = findChild("overloadL");
		m_overloadR  = findChild("overloadR");
		m_btUtility  = findChild("btUtility");
		m_btControl1 = findChild("btControl1");
		updateLeds(0);

		m_onLedMask.set(m_controller.getFrontPanel().evLedMask, [this](const std::vector<bool>& _leds)
		{
			uint8_t mask = 0;
			for (size_t i = 0; i < std::min<size_t>(_leds.size(), boss::frontPanel::LedCount); ++i)
				mask |= static_cast<uint8_t>(_leds[i] ? 1u << i : 0);
			const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());
			updateLeds(mask);
		});

		// Ask the device to push its current LCD + LED state, so the editor
		// doesn't sit on the blank all-pixels-on default until the firmware next
		// repaints the display.
		std::vector<synthLib::SMidiEvent> req;
		synthLib::fp::sendRequestState(req);
		m_controller.sendFrontPanel(std::move(req));

		addButton("btExit",        ButtonBit::Exit);

		// WRITE saves the current patch into the patch manager instead of pressing
		// the hardware button. Front-panel edits already refresh the cached edit
		// buffer; ask for it once more anyway; the patch is only read when a menu
		// entry is picked, so the reply lands long before then.
		addClick("btWrite", [this](Rml::Event& _event)
		{
			auto* pm = getPatchManager();
			if (!pm)
				return;
			_event.StopPropagation();

			m_controller.requestEditBuffer();

			juceRmlUi::Menu menu;
			if (!pm->createSaveMenuEntries(menu, 0, "Patch", 0))
				return;

			auto* bt = _event.GetCurrentElement();
			auto pos = bt->GetAbsoluteOffset(Rml::BoxArea::Border);
			pos.y += bt->GetBox().GetSize().y;
			menu.runModal(bt, pos);
		});

		// The EFFECT LED is the indicator for the knob's push switch, so its hit
		// region drives the same bit as a click on the knob (installEncoder).
		addButton("btEncPushLed",  ButtonBit::EncoderPush);
		addButton("btParamLeft",   ButtonBit::ParamLeft);
		addButton("btParamRight",  ButtonBit::ParamRight);
		addButton("btUtility",     ButtonBit::Utility);
		addButton("btControl1",    ButtonBit::Control1);

		if (auto* encoder = findChild("encoder", false))
			installEncoder(encoder);

		// The INPUT volume knob needs no wiring here: it binds to the
		// plugin-only InputVolume parameter (param attribute in the skin),
		// which Ol3sController sends as a front panel frame.

		// bottom bar: loaded ROM name (version + donate are handled in the skin), also of one a reboot found
		updateRomName();
		m_onFirmwareChanged.set(getProcessor().evFirmwareChanged, [this](uint32_t) { updateRomName(); });

		for (size_t i = 0; i < m_assigns.size(); ++i)
		{
			auto& a = m_assigns[i];
			const auto number = std::to_string(i + 1);
			const auto prefix = "Assign" + number;
			a.row = findChild("assignRow" + number, false);
			a.target = findChild<juceRmlUi::ElemComboBox>("assignTarget" + number, false);
			a.mode = findChild<juceRmlUi::ElemComboBox>("assignMode" + number, false);
			a.range = {findChild("assignMin" + number, false), findChild("assignMax" + number, false)};
			a.rangeText = {findChild("assignMinValue" + number, false), findChild("assignMaxValue" + number, false)};
			a.targetParam = m_controller.getParameter(prefix + "Target", 0);
			a.sourceParam = m_controller.getParameter(prefix + "Source", 0);
			a.modeParam = m_controller.getParameter(prefix + "Mode", 0);
			a.rangeParam = {m_controller.getParameter(prefix + "Min", 0), m_controller.getParameter(prefix + "Max", 0)};
			if (!a.target || !a.mode || !a.range[0] || !a.range[1] || !a.targetParam || !a.sourceParam ||
				!a.modeParam || !a.rangeParam[0] || !a.rangeParam[1])
			{
				a.target = nullptr;
				continue;
			}

			const auto write = [this](pluginLib::Parameter* _parameter, const int _value)
			{
				if (!m_updatingAssigns)
					_parameter->setUnnormalizedValueNotifyingHost(_value, pluginLib::Parameter::Origin::Ui);
			};
			juceRmlUi::EventListener::Add(a.target, Rml::EventId::Change, [&a, write](Rml::Event&)
			{
				write(a.targetParam, static_cast<int>(a.target->getValue()));
			});
			juceRmlUi::EventListener::Add(a.mode, Rml::EventId::Change, [&a, write](Rml::Event&)
			{
				write(a.modeParam, static_cast<int>(a.mode->getValue()));
			});
			for (size_t k = 0; k < 2; ++k)
			{
				juceRmlUi::EventListener::Add(a.range[k], Rml::EventId::Change, [&a, k, write](Rml::Event&)
				{
					const auto* input = dynamic_cast<Rml::ElementFormControlInput*>(a.range[k]);
					if (input)
					{
						const auto value = std::lround(std::strtof(input->GetValue().c_str(), nullptr));
						write(a.rangeParam[k], static_cast<int>(value));
					}
				});
			}

			const std::array<pluginLib::Parameter*, 5> watched = {a.targetParam, a.sourceParam, a.modeParam,
				a.rangeParam[0], a.rangeParam[1]};
			for (size_t k = 0; k < watched.size(); ++k)
				a.listeners[k].set(watched[k], [this, &a](pluginLib::Parameter*) { updateAssign(a); });
		}

		if (auto* algorithm = m_controller.getParameter("Algorithm", 0))
		{
			m_algorithmListener.set(algorithm, [this](pluginLib::Parameter*)
			{
				triggerAsyncUpdate();
			});
		}

		updateAssigns();
	}

	void Ol3sEditor::addButton(const std::string& _name, const ButtonBit _bit)
	{
		auto* bt = findChild<juceRmlUi::ElemButton>(_name, false);
		if (!bt)
			return;

		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mousedown,
			[this, _bit](Rml::Event&) { toggleButton(_bit, true); });
		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mouseup,
			[this, _bit](Rml::Event&) { toggleButton(_bit, false); });
	}

	void Ol3sEditor::toggleButton(const ButtonBit _bit, const bool _pressed)
	{
		const auto mask = static_cast<uint16_t>(_bit);

		// a button's index is its bit
		uint32_t index = 0;
		while (!((mask >> index) & 1))
			++index;
		std::vector<synthLib::SMidiEvent> midi;
		synthLib::fp::sendButton(midi, index, _pressed);
		m_controller.sendFrontPanel(std::move(midi));
		if (!_pressed)
			m_controller.requestEditBuffer();
	}

	void Ol3sEditor::installEncoder(Rml::Element* _encoder)
	{
		// The NUMBER/VALUE knob: drag up/down or scroll to turn it, click to
		// push it. Push goes out on the click, not on mouse down, so a drag
		// never presses it.
		_encoder->SetProperty(Rml::PropertyId::Drag, Rml::Style::Drag::Drag);

		juceRmlUi::EventListener::Add(_encoder, Rml::EventId::Mousedown, [this](Rml::Event& _event)
		{
			if (juceRmlUi::helper::isContextMenu(_event))
				return;
			m_encoderDragged = false;
			m_encoderDragAccum = 0.0f;
			m_encoderDragStartY = m_encoderDragLastY = juceRmlUi::helper::getMousePos(_event).y;
		});

		juceRmlUi::EventListener::Add(_encoder, Rml::EventId::Drag, [this](Rml::Event& _event)
		{
			const float y = juceRmlUi::helper::getMousePos(_event).y;
			if (!m_encoderDragged)
			{
				if (std::fabs(m_encoderDragStartY - y) < kEncoderDragThreshold)
					return;
				m_encoderDragged = true;
				m_encoderDragLastY = y;
			}
			const float movement = m_encoderDragLastY - y;	// up = clockwise
			m_encoderDragLastY = y;
			turnEncoder(toDetents(movement, kEncoderPixelsPerDetent, juceRmlUi::helper::getKeyModShift(_event),
				m_encoderDragAccum));
		});

		juceRmlUi::EventListener::Add(_encoder, Rml::EventId::Click, [this](Rml::Event& _event)
		{
			if (juceRmlUi::helper::isContextMenu(_event) || m_encoderDragged)
				return;
			++m_pendingPushes;
			servicePush();
		});

		juceRmlUi::EventListener::Add(_encoder, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
		{
			_event.StopPropagation();
			const auto wheel = juceRmlUi::helper::getMouseWheelDelta(_event);
			turnEncoder(toDetents(-wheel.y, 1.0f, juceRmlUi::helper::getKeyModShift(_event), m_encoderWheelAccum));
		});
	}

	int Ol3sEditor::toDetents(const float _movement, const float _perDetent, const bool _fine, float& _accumulator)
	{
		constexpr float kFineGain = 0.25f;
		_accumulator += _movement * (_fine ? kFineGain : 1.0f) / _perDetent;
		const auto detents = static_cast<int>(_accumulator);
		_accumulator -= static_cast<float>(detents);
		return detents;
	}

	void Ol3sEditor::turnEncoder(const int _detents)
	{
		if (!_detents)
			return;
		// The device queues the steps and pulses the encoder IRQ once per step.
		std::vector<synthLib::SMidiEvent> midi;
		synthLib::fp::sendEncoder(midi, 0, _detents);
		m_controller.sendFrontPanel(std::move(midi));
		m_controller.requestEditBuffer();
	}

	void Ol3sEditor::servicePush()
	{
		// A click presses the switch for kPushHoldMs and leaves it released as
		// long before the next one: a press and release arriving in the same
		// audio block would be gone before the firmware scans the panel.
		const auto now = juce::Time::getMillisecondCounter();
		if (m_pushBusy && static_cast<int32_t>(now - m_pushPhaseEnd) < 0)
			return;
		if (m_pushHeld)
		{
			m_pushHeld = false;
			m_pushPhaseEnd = now + kPushHoldMs;
			toggleButton(ButtonBit::EncoderPush, false);
			return;
		}
		m_pushBusy = m_pendingPushes > 0;
		if (!m_pushBusy)
			return;
		--m_pendingPushes;
		m_pushHeld = true;
		m_pushPhaseEnd = now + kPushHoldMs;
		toggleButton(ButtonBit::EncoderPush, true);
	}

	void Ol3sEditor::handleAsyncUpdate()
	{
		// the render thread walks the elements this fills
		juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());
		updateAssigns();
	}

	boss::ol3s::Algorithm Ol3sEditor::getAlgorithm() const
	{
		const auto* parameter = m_controller.getParameter("Algorithm", 0);
		return static_cast<boss::ol3s::Algorithm>(std::clamp(parameter ? parameter->getUnnormalizedValue() : 0, 0,
			static_cast<int>(boss::ol3s::kAlgorithmCount - 1)));
	}

	void Ol3sEditor::updateAssigns()
	{
		for (auto& a : m_assigns)
			updateAssign(a);
	}

	void Ol3sEditor::updateAssign(AssignRow& _row)
	{
		if (!_row.target)
			return;

		using Entries = std::vector<juceRmlUi::ElemComboBox::Entry>;

		// select _value, adding it as a plain number when the list lacks it
		const auto fill = [](juceRmlUi::ElemComboBox& _combo, Entries _entries, const int _value)
		{
			const auto it = std::find_if(_entries.begin(), _entries.end(), [_value](const auto& _e)
			{
				return _e.value == _value;
			});
			const auto index = static_cast<size_t>(std::distance(_entries.begin(), it));
			if (it == _entries.end())
				_entries.push_back({std::to_string(_value), _value});
			_combo.setEntries(_entries);
			_combo.setSelectedIndex(index, false);
		};

		const auto& targets = m_controller.getAssignTargets(getAlgorithm());
		const auto targetValue = _row.targetParam->getUnnormalizedValue();
		const auto sourceValue = _row.sourceParam->getUnnormalizedValue();
		const auto modeValue = _row.modeParam->getUnnormalizedValue();

		// Replacing entries or ranges can clamp a control's value, which fires
		// Change; that must not reach the parameters.
		m_updatingAssigns = true;

		Entries entries;
		for (size_t v = 0; v < targets.size(); ++v)
			entries.push_back({targets[v].name, static_cast<int>(v)});
		if (targets.empty())	// no ROM tables: plain target numbers
		{
			for (int v = 0; v <= _row.targetParam->getDescription().range.getEnd(); ++v)
				entries.push_back({std::to_string(v), v});
		}
		fill(*_row.target, entries, targetValue);

		// Min / Max run 0..max of the target, shown the way the unit shows them;
		// a value past the range (left by a target change, as on the unit) keeps
		// its text until it is edited
		boss::ol3s::AssignTarget target;
		if (targetValue >= 0 && static_cast<size_t>(targetValue) < targets.size())
			target = targets[static_cast<size_t>(targetValue)];
		const bool assigned = target.format != boss::ol3s::AssignValueFormat::None;
		if (_row.row)
			_row.row->SetClass("unassigned", !assigned);

		for (size_t k = 0; k < 2; ++k)
		{
			const auto value = _row.rangeParam[k]->getUnnormalizedValue();
			const int max = std::max<int>(target.max, 1);
			_row.range[k]->SetAttribute("max", max);
			if (auto* input = dynamic_cast<Rml::ElementFormControlInput*>(_row.range[k]))
				input->SetValue(std::to_string(std::clamp(value, 0, max)));
			if (_row.rangeText[k])
				_row.rangeText[k]->SetInnerRML(Rml::StringUtilities::EncodeRml(
					assigned ? boss::ol3s::AssignTargets::formatValue(target, value) : std::string("-")));
		}

		// Mode names follow the source: the footswitch jacks name the pedal
		// type, Exp Pedal has no mode, and everything else reads mode 1 as
		// Momentary
		const bool footswitch = sourceValue >= 1 && sourceValue <= 4;
		const bool expPedal = sourceValue == 5;
		if (footswitch)
			entries = {{"FS-5L Latch", 0}, {"FS-5U Momentary", 1}, {"FS-5U Latch", 2}};
		else if (expPedal)
			entries = {{"-", modeValue}};
		else
			entries = {{"Momentary", 0}, {"Latch", 2}, {"Momentary", 1}};
		_row.mode->setCollapseDuplicates(true);
		fill(*_row.mode, entries, modeValue);
		_row.mode->SetClass("disabled", expPedal);

		m_updatingAssigns = false;
	}

	void Ol3sEditor::updateLeds(const uint8_t _leds)
	{
		if (_leds == m_lastLeds)
			return;
		m_lastLeds = _leds;

		// The three front-panel LEDs are on the firmware's P4DR: each bit drives
		// one LED transistor directly. b0 = UTILITY, b1 = CONTROL 1, b2 = the
		// EFFECT/encoder LED. b3/b4 are the computed OVERLOAD L/R.
		constexpr uint8_t kUtilityLedBit  = 0x01;	// P4DR b0
		constexpr uint8_t kControl1LedBit = 0x02;	// P4DR b1
		constexpr uint8_t kEffectLedBit   = 0x04;	// P4DR b2 (encoder / effect)
		constexpr uint8_t kOverloadLBit   = 0x08;	// computed input peak, L
		constexpr uint8_t kOverloadRBit   = 0x10;	// computed input peak, R

		const auto setLed = [](Rml::Element* _e, const bool _on)
		{
			if (_e)
				_e->SetProperty("opacity", _on ? "1" : "0");
		};

		setLed(m_valueLed,  (_leds & kEffectLedBit) != 0);
		setLed(m_overloadL, (_leds & kOverloadLBit) != 0);
		setLed(m_overloadR, (_leds & kOverloadRBit) != 0);

		if (m_btUtility)
			juceRmlUi::ElemButton::setChecked(m_btUtility, (_leds & kUtilityLedBit) != 0);
		if (m_btControl1)
			juceRmlUi::ElemButton::setChecked(m_btControl1, (_leds & kControl1LedBit) != 0);
	}
}
