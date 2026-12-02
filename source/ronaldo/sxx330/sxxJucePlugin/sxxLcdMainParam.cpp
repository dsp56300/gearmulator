#include "sxxLcdMainParam.h"

#include "sxxController.h"

#include "jucePluginLib/parameter.h"

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"

#include <algorithm>
#include <cstdlib>

namespace sxxJucePlugin
{
	namespace
	{
		// a short list steps slowly enough to pick a value, a long range has to cross in a reasonable drag
		constexpr int g_shortRange = 24;
		constexpr float g_pxPerStepShort = 12.0f;
		constexpr float g_pxPerStepLong = 4.0f;

		// A long range steps by about 2% of the value, at most 1/250 of the range: rates, times and delays are fine
		// grained where they are small (Rate 0.01 Hz to 40 Hz in steps of 0.01 Hz) and still cross their range
		constexpr int g_relativeStep = 50;
		constexpr int g_coarseSteps = 250;
	}

	LcdMainParam::LcdMainParam(Rml::Element* _lcd, Controller& _controller)
		: m_controller(_controller), m_prm(_controller.getParameter("[PRM]", 0))
	{
		auto* doc = _lcd ? _lcd->GetOwnerDocument() : nullptr;
		if (!doc)
			return;

		{
			auto area = doc->CreateElement("div");
			area->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
			area->SetProperty(Rml::PropertyId::Left, Rml::Property(0.0f, Rml::Unit::PERCENT));
			area->SetProperty(Rml::PropertyId::Top, Rml::Property(50.0f, Rml::Unit::PERCENT));
			area->SetProperty(Rml::PropertyId::Width, Rml::Property(100.0f, Rml::Unit::PERCENT));
			area->SetProperty(Rml::PropertyId::Height, Rml::Property(50.0f, Rml::Unit::PERCENT));
			area->SetClass("lcdMainParam", true);
			m_area = _lcd->AppendChild(std::move(area));
		}

		// the listeners stay with the document, which may go before this or after it
		const std::weak_ptr<bool> alive = m_alive;

		juceRmlUi::EventListener::Add(m_area, Rml::EventId::Mousedown, [this, alive](Rml::Event& _event)
		{
			if (alive.expired() || juceRmlUi::helper::isContextMenu(_event))
				return;
			auto* param = getShownParameter();
			if (!param)
				return;
			endDrag();
			m_dragParam = param;
			m_dragParam->pushChangeGesture();
			m_dragY = juceRmlUi::helper::getMousePos(_event).y;
			_event.StopPropagation();
		});

		// a double click on the parameter is two drags that did not move, not a rename of the patch
		juceRmlUi::EventListener::Add(m_area, Rml::EventId::Dblclick, [this, alive](Rml::Event& _event)
		{
			if (!alive.expired() && getShownParameter())
				_event.StopPropagation();
		});

		juceRmlUi::EventListener::Add(m_area, Rml::EventId::Mousescroll, [this, alive](Rml::Event& _event)
		{
			if (alive.expired())
				return;
			auto* param = getShownParameter();
			const auto delta = juceRmlUi::helper::getMouseWheelDelta(_event).y;
			if (!param || delta == 0.0f)
				return;
			step(*param, delta < 0.0f ? 1 : -1, juceRmlUi::helper::getKeyModShift(_event));
			_event.StopPropagation();
		});

		// up raises the value, like the wheel turned up
		juceRmlUi::EventListener::Add(doc, Rml::EventId::Mousemove, [this, alive](Rml::Event& _event)
		{
			if (alive.expired() || !m_dragParam)
				return;
			const auto span = m_dragParam->getDescription().range.getLength();
			const auto pxPerStep = span <= g_shortRange ? g_pxPerStepShort : g_pxPerStepLong;
			const auto y = juceRmlUi::helper::getMousePos(_event).y;
			const auto steps = static_cast<int>((m_dragY - y) / pxPerStep);
			if (steps == 0)
				return;
			m_dragY -= static_cast<float>(steps) * pxPerStep;
			step(*m_dragParam, steps, juceRmlUi::helper::getKeyModShift(_event));
		});

		juceRmlUi::EventListener::Add(doc, Rml::EventId::Mouseup, [this, alive](Rml::Event&)
		{
			if (!alive.expired())
				endDrag();
		});
	}

	LcdMainParam::~LcdMainParam()
	{
		endDrag();
	}

	pluginLib::Parameter* LcdMainParam::getShownParameter() const
	{
		if (!m_prm)
			return nullptr;

		// its value texts are the names of the parameters. [CTL], [NAM] and [PRM] open pages, nothing to edit
		const auto name = m_prm->getCurrentValueAsText().toStdString();
		if (name.empty() || name.front() == '[')
			return nullptr;
		return m_controller.getParameter(name, 0);
	}

	void LcdMainParam::step(pluginLib::Parameter& _param, const int _steps, const bool _fine) const
	{
		// shift steps one value at a time through a long range
		const auto& range = _param.getDescription().range;
		const auto current = _param.getUnnormalizedValue();
		const auto increment = _fine ? 1 : std::max(1, std::min(range.getLength() / g_coarseSteps, std::abs(current) / g_relativeStep));
		const auto value = std::clamp(current + _steps * increment, range.getStart(), range.getEnd());
		if (value != current)
			_param.setUnnormalizedValueNotifyingHost(value, pluginLib::Parameter::Origin::Ui);
	}

	void LcdMainParam::endDrag()
	{
		if (!m_dragParam)
			return;
		m_dragParam->popChangeGesture();
		m_dragParam = nullptr;
	}
}
