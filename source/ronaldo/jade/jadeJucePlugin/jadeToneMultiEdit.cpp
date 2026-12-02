#include "jadeToneMultiEdit.h"

#include "juceRmlUi/rmlEventListener.h"

#include "jucePluginLib/controller.h"
#include "jucePluginLib/parameterlinks.h"
#include "jucePluginLib/parameterdescriptions.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/Event.h"

namespace jadeJucePlugin
{
	namespace
	{
		std::string toneName(const uint32_t _tone)
		{
			return "Tone" + std::string(1, static_cast<char>('A' + _tone));
		}
	}

	ToneMultiEdit::ToneMultiEdit(pluginLib::Controller& _controller, const std::array<Rml::Element*, 4>& _tabs)
		: m_controller(_controller), m_tabs(_tabs)
	{
		// per-tone param suffixes (each name minus its "ToneA" prefix), gathered once
		for (const auto& desc : m_controller.getParameterDescriptions().getDescriptions())
		{
			if (desc.name.rfind("ToneA", 0) == 0)
				m_suffixes.push_back(desc.name.substr(5));
		}

		// One capture-phase listener on the tabs' common ancestor (the tone bar): a
		// listener on the tab itself would be a target-phase listener, and
		// StopPropagation there does not block the TabGroup's own tab listener. On an
		// ancestor it fires first. The tabs need not share a parent (jadeBeely puts
		// A/B and C/D in separate panels).
		auto contains = [](const Rml::Element* _ancestor, const Rml::Element* _e)
		{
			for (; _e; _e = _e->GetParentNode())
			{
				if (_e == _ancestor)
					return true;
			}
			return false;
		};

		Rml::Element* bar = nullptr;
		for (auto* t : m_tabs)
		{
			if (t)
			{
				bar = t->GetParentNode();
				break;
			}
		}
		for (auto* t : m_tabs)
		{
			while (bar && t && !contains(bar, t))
				bar = bar->GetParentNode();
		}
		if (bar)
			juceRmlUi::EventListener::Add(bar, Rml::EventId::Click, [this](Rml::Event& _event) { onBarClick(_event); }, true);
	}

	ToneMultiEdit::~ToneMultiEdit()
	{
		clearLinks();
	}

	void ToneMultiEdit::onBarClick(Rml::Event& _event)
	{
		// which tone tab was clicked? The target may be one of the tab's own
		// children (the letter / wave-name spans), so walk up to the tab.
		uint32_t toneIdx = 0;
		bool onTab = false;
		for (auto* e = _event.GetTargetElement(); e && !onTab; e = e->GetParentNode())
		{
			for (uint32_t i = 0; i < m_tabs.size(); ++i)
			{
				if (m_tabs[i] && m_tabs[i] == e)
				{
					toneIdx = i;
					onTab = true;
					break;
				}
			}
		}
		if (!onTab)
			return;

		if (_event.GetParameter("shift_key", 0) != 0)
		{
			_event.StopPropagation();   // swallow before it reaches the tab -> no page switch
			if (toneIdx != m_primary)
			{
				if (!m_secondary.erase(toneIdx))
					m_secondary.insert(toneIdx);
			}
		}
		else
		{
			// plain click: new primary, drop the secondaries (let the TabGroup switch)
			m_primary = toneIdx;
			m_secondary.clear();
		}

		rebuildLinks();
		updateStyle();
	}

	void ToneMultiEdit::clearLinks()
	{
		auto& links = m_controller.getParameterLinks();
		for (const auto& link : m_links)
			links.remove(link.first, link.second);
		m_links.clear();
	}

	void ToneMultiEdit::rebuildLinks()
	{
		clearLinks();
		if (m_secondary.empty())
			return;

		auto& links = m_controller.getParameterLinks();
		const auto primary = toneName(m_primary);

		for (const auto& suffix : m_suffixes)
		{
			auto* src = m_controller.getParameter(primary + suffix, 0);
			if (!src)
				continue;
			for (const auto sec : m_secondary)
			{
				auto* dst = m_controller.getParameter(toneName(sec) + suffix, 0);
				if (dst && links.add(src, dst, false))   // false: propagate FUTURE deltas, don't snap now
					m_links.emplace_back(src, dst);
			}
		}
	}

	void ToneMultiEdit::updateStyle() const
	{
		for (uint32_t i = 0; i < m_tabs.size(); ++i)
		{
			if (m_tabs[i])
				m_tabs[i]->SetClass("toneSecondary", m_secondary.count(i) != 0);
		}
	}
}
