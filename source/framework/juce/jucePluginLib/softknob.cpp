#include "softknob.h"

#include <cassert>

#include "controller.h"

namespace pluginLib
{
	SoftKnob::SoftKnob(const Controller& _controller, const uint8_t _part, const uint32_t _parameterIndex)
		: m_controller(_controller)
		, m_part(_part)
	{
		m_sourceParam = _controller.getParameter(_parameterIndex, _part);
		assert(m_sourceParam);

		const auto& desc = m_sourceParam->getDescription();

		m_targetSelect = _controller.getParameter(desc.softKnobTargetSelect, _part);
		assert(m_targetSelect);

		m_targetSelectListener.set(m_targetSelect, [this](auto*)
		{
			onTargetChanged();
		});

		if(!desc.softKnobGlobalSelect.empty())
		{
			m_globalSelect = _controller.getParameter(desc.softKnobGlobalSelect, _part);
			assert(m_globalSelect);

			m_globalSelectListener.set(m_globalSelect, [this](auto*)
			{
				onTargetChanged();
			});
		}

		if(!desc.softKnobMode.empty())
		{
			m_mode = _controller.getParameter(desc.softKnobMode, _part);
			assert(m_mode);

			m_modeListener.set(m_mode, [this](auto*)
			{
				onTargetChanged();
			});
		}

		m_sourceParamListener.set(m_sourceParam, [this](auto*)
		{
			onSourceValueChanged();
		});

		bind();
	}

	SoftKnob::~SoftKnob()
	{
		m_targetParamListener.reset();
		m_sourceParamListener.reset();
		m_targetSelectListener.reset();
		m_globalSelectListener.reset();
		m_modeListener.reset();
	}

	SoftKnob::Mode SoftKnob::getMode() const
	{
		return m_mode ? static_cast<Mode>(m_mode->getUnnormalizedValue()) : Mode::Single;
	}

	void SoftKnob::update()
	{
		if(findTarget() != m_targetParam)
			bind();
		else if(m_targetParam)
			followTargetValue();
	}

	void SoftKnob::onTargetChanged()
	{
		update();
	}

	void SoftKnob::onSourceValueChanged()
	{
		// Notifications arrive later, on the message thread, while a host automates either parameter on the audio thread.
		// Answering a change that came from the other side would put an older value back over a newer one
		if(m_sourceParam->getChangeOrigin() == Parameter::Origin::Derived)
			return;

		const auto v = m_sourceParam->getUnnormalizedValue();

		if(m_targetParam)
		{
			m_targetParam->setUnnormalizedValue(v, Parameter::Origin::Derived);

			m_forwardedValue = m_targetParam->getUnnormalizedValue();

			// the target has a smaller range
			if(m_forwardedValue != v)
				followTargetValue();
		}
		else if(getMode() == Mode::Midi)
		{
			m_controller.sendSoftKnobMidi(*m_sourceParam, v);
		}
	}

	void SoftKnob::onTargetValueChanged()
	{
		assert(m_targetParam);

		const auto isAnswer = m_targetParam->getChangeOrigin() == Parameter::Origin::Derived && m_targetParam->getUnnormalizedValue() == m_forwardedValue;

		m_forwardedValue.reset();

		if(!isAnswer)
			followTargetValue();
	}

	void SoftKnob::followTargetValue() const
	{
		m_sourceParam->setUnnormalizedValue(m_targetParam->getUnnormalizedValue(), Parameter::Origin::Derived);
	}

	const Parameter* SoftKnob::getTargetSelect() const
	{
		switch(getMode())
		{
		case Mode::Single:
			// the first entry is no target
			if(m_globalSelect && m_targetSelect->getUnnormalizedValue() == m_targetSelect->getDescription().range.getStart())
				return m_globalSelect;
			return m_targetSelect;
		case Mode::Global:
			return m_globalSelect;
		case Mode::Midi:
		default:
			return nullptr;
		}
	}

	Parameter* SoftKnob::findTarget() const
	{
		const auto* targetSelect = getTargetSelect();
		if(!targetSelect)
			return nullptr;

		const auto* valueList = m_controller.getParameterDescriptions().getValueList(m_sourceParam->getDescription().softKnobTargetList);
		if(!valueList)
			return nullptr;

		const auto& targets = valueList->texts;

		const auto targetIndex = targetSelect->getUnnormalizedValue();

		if(targetIndex < 0 || targetIndex >= static_cast<int>(targets.size()))
			return nullptr;

		const auto& targetName = targets[targetIndex];
		if(targetName.empty() || !m_controller.isValueAvailable(*targetSelect, targetIndex))
			return nullptr;

		return m_controller.getParameter(targetName, m_part);
	}

	void SoftKnob::bind()
	{
		m_targetParamListener.reset();
		m_forwardedValue.reset();

		m_targetParam = findTarget();

		if(m_targetParam)
		{
			m_targetParamListener.set(m_targetParam, [this](Parameter*)
			{
				onTargetValueChanged();
			});
		}

		onBind(m_targetParam);

		if(m_targetParam)
			followTargetValue();
	}
}
