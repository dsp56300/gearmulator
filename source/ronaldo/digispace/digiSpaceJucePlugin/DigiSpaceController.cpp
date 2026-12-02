#include "DigiSpaceController.h"

#include <algorithm>
#include <cstdlib>
#include <span>

#include "DigiSpaceProcessor.h"

#include "digiSpaceLib/patch.h"
#include "jucePluginLib/parametervaluelist.h"

namespace digiSpaceJucePlugin
{
	namespace
	{
		// A knob is its pot's ADC reading; it shows the 0..99 the unit displays for it.
		class KnobFormatter final : public pluginLib::ValueFormatter
		{
		public:
			std::string toText(const int _value) const override
			{
				return std::to_string(digiSpaceLib::knobDisplay(unsigned(std::max(_value, 0))));
			}
			int toValue(const std::string& _text) const override
			{
				return digiSpaceLib::knobAdc(unsigned(std::clamp(std::atoi(_text.c_str()), 0, 99)));
			}
		};

		std::shared_ptr<const pluginLib::ValueFormatter> createFormatter(const juce::var& _toText, int, int)
		{
			if (_toText["formatter"].toString() == "knob")
				return std::make_shared<KnobFormatter>();
			return {};
		}
	}

	DigiSpaceController::DigiSpaceController(DigiSpaceProcessor& _processor)
		: pluginLib::Controller(_processor, "parameterDescriptions_digispace.json", createFormatter)
	{
		registerParams(_processor);
	}

	void DigiSpaceController::sendParameterChange(const pluginLib::Parameter& _parameter, const pluginLib::ParamValue _value,
		pluginLib::Parameter::Origin _origin)
	{
		const auto index = _parameter.getDescription().index;
		if (_origin == pluginLib::Parameter::Origin::Ui || _origin == pluginLib::Parameter::Origin::HostAutomation)
			static_cast<DigiSpaceProcessor&>(getProcessor()).tempoSync().select(uint8_t(index), 0);
		if (index >= digiSpaceLib::ParamCount)
			return;
		const auto sysex = digiSpaceLib::remote::makeSetParam(digiSpaceLib::Param(index), static_cast<uint16_t>(_value));
		sendSysEx(pluginLib::SysEx(sysex.begin(), sysex.end()));
	}

	bool DigiSpaceController::parseSysexMessage(const pluginLib::SysEx& _sysex, synthLib::MidiEventSource)
	{
		const auto message = digiSpaceLib::remote::parse(_sysex);
		if (!message)
			return false;
		if (const auto* set = std::get_if<digiSpaceLib::remote::SetParam>(&*message))
			setFromDevice(static_cast<uint8_t>(set->param), set->value);
		else if (const auto* patch = std::get_if<digiSpaceLib::Patch>(&*message))
			applyPatch(*patch);
		else if (const auto* meter = std::get_if<digiSpaceLib::remote::InputMeter>(&*message))
			m_inputMeterLeds = meter->leds;
		return true;
	}

	// Straight from the device: it answers a patch request only once the host processes audio, and hosts read the
	// parameters and show the editor before that (Logic does not process an idle track at all). Every knob read 0
	// until then. No program change notice: the host reads the parameters after loading a state anyway, and on AU
	// the notice makes a factory preset current, which the host may then load.
	void DigiSpaceController::onStateLoaded()
	{
		// A patch the device sent before the load would replace the loaded one when it is parsed
		discardQueuedMidiMessages();
		std::vector<uint8_t> state; // two header bytes, then the device's patch message
		if (!getProcessor().getPlugin().getState(state, synthLib::StateTypeGlobal) || state.size() <= 2)
			return;
		const auto message = digiSpaceLib::remote::parse(std::span<const uint8_t>(state).subspan(2));
		if (const auto* patch = message ? std::get_if<digiSpaceLib::Patch>(&*message) : nullptr)
			applyPatch(*patch);
	}

	void DigiSpaceController::recallMemory(const digiSpaceLib::Patch& _memory)
	{
		static_cast<DigiSpaceProcessor&>(getProcessor()).tempoSync().clear();
		auto patch = _memory;
		const auto current = snapshot();
		// INPUT and BALANCE are physical controls, not stored in the unit's memories.
		patch.set(digiSpaceLib::Param::InputLevel, current[digiSpaceLib::Param::InputLevel]);
		patch.set(digiSpaceLib::Param::Balance, current[digiSpaceLib::Param::Balance]);
		applyPatch(patch);
		const auto sysex = digiSpaceLib::remote::makePatch(patch);
		sendSysEx(pluginLib::SysEx(sysex.begin(), sysex.end()));
		getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
	}

	digiSpaceLib::Patch DigiSpaceController::snapshot() const
	{
		digiSpaceLib::Patch patch;
		for (size_t i = 0; i < digiSpaceLib::ParamCount; ++i)
		{
			const auto& params = findSynthParam(0, 0, static_cast<uint8_t>(i));
			if (!params.empty())
				patch.set(digiSpaceLib::Param(i), params.front()->getUnnormalizedValue());
		}
		return patch;
	}

	// A whole patch is a preset change: no host notification per parameter.
	void DigiSpaceController::applyPatch(const digiSpaceLib::Patch& _patch) const
	{
		for (size_t i = 0; i < digiSpaceLib::ParamCount; ++i)
		{
			for (auto* p : findSynthParam(0, 0, static_cast<uint8_t>(i)))
				p->setValueFromSynth(_patch[digiSpaceLib::Param(i)], pluginLib::Parameter::Origin::PresetChange);
		}
	}

	void DigiSpaceController::setFromDevice(const uint8_t _index, const int _value) const
	{
		for (auto* p : findSynthParam(0, 0, _index))
			p->setValueFromSynth(_value, pluginLib::Parameter::Origin::Midi);
	}
}
