#include "rmlParameterToElementsBinding.h"

#include "rmlParameterBinding.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemKnob.h"
#include "juceRmlUi/rmlInterfaces.h"

#include "juce_events/juce_events.h"

namespace rmlPlugin
{
	ParameterToElementsBinding::ParameterToElementsBinding(RmlParameterBinding& _binding, pluginLib::Parameter* _parameter, Rml::Element* _firstElement) : m_binding(_binding), m_parameter(_parameter)
	{
		m_listener.set(_parameter, [this](pluginLib::Parameter* /*_p*/)
		{
			onParameterValueChanged();
		});

		if (m_parameter->getDescription().isSoftKnob())
		{
			auto* softknob = _binding.getController().getSoftknob(m_parameter);
			if (softknob)
			{
				m_onSoftKnobTargetChanged.set(softknob->onBind, [this](const pluginLib::Parameter* _param)
				{
					if (!_param)
						return;

					juceRmlUi::RmlInterfaces::ScopedAccess access(m_binding.getRmlComponent());

					// a new range or step makes the elements clamp and snap their value, which is not a user edit
					IgnoreChangeEvents ignore(*this);
					setElementsParameterDefaults(_param);
					updateElementsFromParameter();
				});
			}
		}

		addElement(_firstElement);
	}

	ParameterToElementsBinding::~ParameterToElementsBinding()
	{
		while (!m_elements.empty())
		{
			auto it = m_elements.begin();
			(*it)->RemoveEventListener(Rml::EventId::Change, this);
		}
	}

	bool ParameterToElementsBinding::addElement(Rml::Element* _element)
	{
		if (!m_elements.insert(_element).second)
			return false;

		auto targetParam = m_parameter;

		if (m_parameter->getDescription().isSoftKnob())
		{
			const auto softknob = m_binding.getController().getSoftknob(m_parameter);

			if (softknob)
			{
				auto* target = softknob->getTargetParameter();
				if (target)
					targetParam = target;
			}
		}

		setElementParameterDefaults(_element, targetParam);

		setElementValue(_element, m_parameter);

		_element->AddEventListener(Rml::EventId::Change, this);

		return true;
	}

	bool ParameterToElementsBinding::removeElement(Rml::Element* _element)
	{
		if (m_elements.erase(_element) <= 0)
			return false;

		_element->RemoveEventListener(Rml::EventId::Change, this);

		return true;
	}

	void ParameterToElementsBinding::onParameterValueChanged()
	{
		if (juce::MessageManager::getInstance()->isThisTheMessageThread())
		{
			updateElementsFromParameter();
		}
		else
		{
			juce::MessageManager::callAsync([this, alive = std::weak_ptr(m_alive)]()
			{
				if (!alive.expired())
					updateElementsFromParameter();
			});
		}
	}

	void ParameterToElementsBinding::updateElementsFromParameter()
	{
		// a parameter change comes from the message loop without the access lock, and the render thread walks these
		// elements. RmlUi's own change events already hold it, the lock is recursive
		juceRmlUi::RmlInterfaces::ScopedAccess access(m_binding.getRmlComponent());

		IgnoreChangeEvents ignore(*this);

		for (auto* element : m_elements)
		{
			if (!element)
				continue;
			setElementValue(element, m_parameter);
		}
	}

	void ParameterToElementsBinding::setElementParameterDefaults(Rml::Element* _element, const pluginLib::Parameter* _parameter)
	{
		const auto& desc = _parameter->getDescription();
		const auto& range = desc.range;

		// parammin / parammax narrow an element to part of the range, for a parameter whose remaining values are
		// named options set by other elements (a pan knob next to RND / ALT buttons). A value outside shows clamped
		const auto min = std::max(range.getStart(), _element->GetAttribute<int>("parammin", range.getStart()));
		const auto max = std::min(range.getEnd(), _element->GetAttribute<int>("parammax", range.getEnd()));

		_element->SetAttribute("min", min);
		_element->SetAttribute("max", max);
		_element->SetAttribute("default", _parameter->getDefault());
		_element->SetAttribute("step", _parameter->getDescription().step);
	}

	void ParameterToElementsBinding::setElementsParameterDefaults(const pluginLib::Parameter* _parameter) const
	{
		for (auto* element : m_elements)
			setElementParameterDefaults(element, _parameter);
	}

	void ParameterToElementsBinding::ProcessEvent(Rml::Event& _event)
	{
		if (_event == Rml::EventId::Change)
		{
			if (m_ignoreChangeEvents > 0)
				return;

			const auto* element = _event.GetTargetElement();

			if (!element)
				return;

			const auto v = getElementValue(element, m_parameter);

			if (m_parameter->getUnnormalizedValue() == v)
				return;

			m_binding.registerPendingGesture(m_parameter);

			m_parameter->setUnnormalizedValueNotifyingHost(v, pluginLib::Parameter::Origin::Ui);

			// update other elements
			if (m_elements.size() > 1)
				updateElementsFromParameter();
		}
	}

	void ParameterToElementsBinding::OnDetach(Rml::Element* _element)
	{
		EventListener::OnDetach(_element);

		m_elements.erase(_element);
	}

	int ParameterToElementsBinding::getElementValue(const Rml::Element* _element, const pluginLib::Parameter* _default)
	{
		const auto floatValue = juceRmlUi::ElemValue::getValue(_element, static_cast<float>(_default->getUnnormalizedValue()));
		const pluginLib::ParamValue v = static_cast<pluginLib::ParamValue>(std::round(floatValue));

		if (isReversed(_element))
		{
			const auto& desc = _default->getDescription();
			const auto& range = desc.range;
			return range.getEnd() - (v - range.getStart());
		}
		return v;
	}

	void ParameterToElementsBinding::setElementValue(Rml::Element* _element, const pluginLib::Parameter* _source)
	{
		const auto currentValue = getElementValue(_element, _source);

		const auto newValue = _source->getUnnormalizedValue();

		if (newValue == currentValue)
			return;

		if (isReversed(_element))
		{
			const auto& desc = _source->getDescription();
			const auto& range = desc.range;
			const auto v = range.getEnd() - (newValue - range.getStart());
			juceRmlUi::ElemValue::setValue(_element, static_cast<float>(v));
			juceRmlUi::RmlComponent::requestUpdate(_element);
			return;
		}

		juceRmlUi::ElemValue::setValue(_element, static_cast<float>(newValue));
		juceRmlUi::RmlComponent::requestUpdate(_element);
	}

	bool ParameterToElementsBinding::isReversed(const Rml::Element* _element)
	{
		return juceRmlUi::ElemKnob::isReversed(_element);
	}

	ParameterToElementsBinding::IgnoreChangeEvents::IgnoreChangeEvents(ParameterToElementsBinding& _owner) : m_owner(_owner)
	{
		++m_owner.m_ignoreChangeEvents;
	}

	ParameterToElementsBinding::IgnoreChangeEvents::~IgnoreChangeEvents()
	{
		assert(m_owner.m_ignoreChangeEvents > 0);
		--m_owner.m_ignoreChangeEvents;
	}
}
