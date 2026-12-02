#include "jadeToneEnable.h"

#include "juceRmlUi/rmlEventListener.h"

#include "jucePluginLib/controller.h"
#include "jucePluginLib/parameter.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/Event.h"

namespace jadeJucePlugin
{
	ToneEnable::ToneEnable(pluginLib::Controller& _controller, const std::array<Rml::Element*, 4>& _buttons,
		const std::array<Rml::Element*, 4>& _rowSwitches, const std::array<Rml::Element*, 4>& _soloRows,
		const std::array<Rml::Element*, 4>& _mirrorButtons, const std::array<Rml::Element*, 4>& _soloCards)
		: m_controller(_controller), m_buttons(_buttons), m_mirrorButtons(_mirrorButtons)
	{
		m_layerTone = m_controller.getParameter("PatchLayerTone", 0);
		if (!m_layerTone)
			return;

		for (uint32_t i = 0; i < m_buttons.size(); ++i)
		{
			if (!m_buttons[i])
				continue;

			juceRmlUi::EventListener::Add(m_buttons[i], Rml::EventId::Click, [this, i](Rml::Event& _event) { toggle(i, _event); });
		}
		for (uint32_t i = 0; i < _rowSwitches.size(); ++i)
		{
			if (!_rowSwitches[i])
				continue;
			juceRmlUi::EventListener::Add(_rowSwitches[i], Rml::EventId::Click, [this, i](Rml::Event& _event) { toggle(i, _event); });
		}
		for (uint32_t i = 0; i < m_mirrorButtons.size(); ++i)
		{
			if (m_mirrorButtons[i])
				juceRmlUi::EventListener::Add(m_mirrorButtons[i], Rml::EventId::Click, [this, i](Rml::Event& _event) { toggle(i, _event); });
		}
		for (uint32_t i = 0; i < _soloRows.size(); ++i)
		{
			if (_soloRows[i])
				juceRmlUi::EventListener::Add(_soloRows[i], Rml::EventId::Dblclick, [this, i](Rml::Event& _event) { toggleSolo(i, _event); });
		}
		for (uint32_t i = 0; i < _soloCards.size(); ++i)
		{
			auto* card = _soloCards[i];
			if (!card)
				continue;
			juceRmlUi::EventListener::Add(card, Rml::EventId::Dblclick, [this, i, card](Rml::Event& _event)
			{
				// a card holds its tone's ON switch: a double-click there is two
				// toggles, not an audition
				for (auto* e = _event.GetTargetElement(); e && e != card; e = e->GetParentNode())
				{
					if (e == m_buttons[i])
						return;
				}
				toggleSolo(i, _event);
			});
		}

		m_layerToneListener.set(m_layerTone->onValueChanged, [this](pluginLib::Parameter*)
		{
			const auto mask = static_cast<uint32_t>(m_layerTone->getUnnormalizedValue());
			const bool ownWrite = m_pendingOwnMask == static_cast<int>(mask);
			const auto origin = m_layerTone->getChangeOrigin();
			m_pendingOwnMask = -1;

			// Selecting another tone republishes the panel's live record with a UI
			// origin. That is part of the same audition: keep the mask captured
			// before the FIRST solo so A -> B -> B restores the pre-A state, not A.
			// A preset/host change really does replace that state and must end it.
			if (!ownWrite && origin != pluginLib::Parameter::Origin::Ui)
				m_soloTone = -1;
			updateStyle();
		});

		updateStyle();
	}

	void ToneEnable::toggleSolo(const uint32_t _tone, Rml::Event& _event)
	{
		if (_event.GetParameter("button", 0) != 0)
			return;
		// The wide hardware-style tone rows are the audition targets. Keeping
		// this off the separate ON/OFF switches means a double-click can never
		// be interpreted as a trailing enable toggle.
		_event.StopPropagation();

		uint32_t target;
		if (m_soloTone == static_cast<int>(_tone))
		{
			target = m_preSoloMask;
			m_soloTone = -1;
		}
		else
		{
			if (m_soloTone < 0)
				m_preSoloMask = static_cast<uint32_t>(m_layerTone->getUnnormalizedValue());
			m_soloTone = static_cast<int>(_tone);
			target = 1u << _tone;
		}

		m_pendingOwnMask = static_cast<int>(target);
		m_layerTone->setUnnormalizedValueNotifyingHost(static_cast<int>(target), pluginLib::Parameter::Origin::Ui);
	}

	void ToneEnable::toggle(const uint32_t _tone, Rml::Event& _event)
	{
		// The on dot lives inside the tone tab, so never let its click select the tab.
		_event.StopPropagation();

		const auto mask = static_cast<uint32_t>(m_layerTone->getUnnormalizedValue());
		const auto bit = 1u << _tone;
		// A direct ON/OFF edit ends the audition session. Tone-to-tone solo
		// changes do not come through here, so they continue to share the mask
		// captured before the first solo.
		m_soloTone = -1;

		m_pendingOwnMask = static_cast<int>(mask ^ bit);
		m_layerTone->setUnnormalizedValueNotifyingHost(static_cast<int>(mask ^ bit), pluginLib::Parameter::Origin::Ui);
	}

	void ToneEnable::updateStyle() const
	{
		const auto mask = static_cast<uint32_t>(m_layerTone->getUnnormalizedValue());

		for (uint32_t i = 0; i < m_buttons.size(); ++i)
		{
			if (!m_buttons[i])
				continue;

			const auto on = (mask & (1u << i)) != 0;
			m_buttons[i]->SetClass("toneOn", on);

			// the whole tab dims when its tone is off, so "which tones sound" is
			// readable at a glance and not just from the dot
			if (auto* tab = m_buttons[i]->GetParentNode())
				tab->SetClass("toneOff", !on);
		}

		for (uint32_t i = 0; i < m_mirrorButtons.size(); ++i)
		{
			if (m_mirrorButtons[i])
				m_mirrorButtons[i]->SetClass("toneOn", (mask & (1u << i)) != 0);
		}
	}
}
