#pragma once

#include <cstdint>
#include <optional>

#include "parameterlistener.h"
#include "types.h"

namespace pluginLib
{
	class Controller;

	class SoftKnob
	{
	public:
		// the values of the mode parameter
		enum class Mode : uint8_t
		{
			Single,		// the target the preset selects, the global one if it selects none
			Global,		// the global target, whatever the preset selects
			Midi		// no target, the knob sends a MIDI controller, see Controller::sendSoftKnobMidi()
		};

		baseLib::Event<Parameter*> onBind;	// nullptr if there is no target

		SoftKnob(const Controller& _controller, uint8_t _part, uint32_t _parameterIndex);
		~SoftKnob();

		SoftKnob(const SoftKnob&) = delete;
		SoftKnob(SoftKnob&&) = delete;
		SoftKnob& operator = (const SoftKnob&) = delete;
		SoftKnob& operator = (SoftKnob&&) = delete;

		bool isValid() const { return m_sourceParam != nullptr && m_targetSelect != nullptr; }
		bool isBound() const { return m_targetParam != nullptr; }

		Parameter* getParameter() const { return m_sourceParam; }
		Parameter* getTargetParameter() const { return m_targetParam; }

		Mode getMode() const;

		// follow the current target select value and target value now instead of waiting for their change notifications
		void update();

	private:
		const Parameter* getTargetSelect() const;
		Parameter* findTarget() const;
		void onTargetChanged();
		void onSourceValueChanged();
		void onTargetValueChanged();
		void followTargetValue() const;

		void bind();

		const Controller& m_controller;
		const uint8_t m_part;

		Parameter* m_sourceParam = nullptr;
		Parameter* m_targetSelect = nullptr;
		Parameter* m_globalSelect = nullptr;	// optional
		Parameter* m_mode = nullptr;			// optional
		Parameter* m_targetParam = nullptr;

		// what the target made of the last value of the knob, until the target notified that change
		std::optional<ParamValue> m_forwardedValue;

		ParameterListener m_sourceParamListener;
		ParameterListener m_targetSelectListener;
		ParameterListener m_globalSelectListener;
		ParameterListener m_modeListener;
		ParameterListener m_targetParamListener;
	};
}
