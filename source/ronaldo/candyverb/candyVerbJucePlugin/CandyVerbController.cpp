#include "CandyVerbController.h"

#include <span>

#include "CandyVerbProcessor.h"

#include "candyVerbLib/patch.h"

namespace candyVerbJucePlugin
{
	CandyVerbController::CandyVerbController(CandyVerbProcessor& _processor)
		: pluginLib::Controller(_processor, "parameterDescriptions_candyverb.json")
	{
		registerParams(_processor);
	}

	void CandyVerbController::sendParameterChange(const pluginLib::Parameter& _parameter, const pluginLib::ParamValue _value,
		pluginLib::Parameter::Origin _origin)
	{
		const auto index = _parameter.getDescription().index;
		if (_origin == pluginLib::Parameter::Origin::Ui || _origin == pluginLib::Parameter::Origin::HostAutomation)
			static_cast<CandyVerbProcessor&>(getProcessor()).tempoSync().select(uint8_t(index), 0);
		if (index >= candyVerbLib::ParamCount)
			return;
		const auto sysex = candyVerbLib::remote::makeSetParam(candyVerbLib::Param(index), static_cast<uint16_t>(_value));
		sendSysEx(pluginLib::SysEx(sysex.begin(), sysex.end()));
	}

	bool CandyVerbController::parseSysexMessage(const pluginLib::SysEx& _sysex, synthLib::MidiEventSource)
	{
		const auto message = candyVerbLib::remote::parse(_sysex);
		if (!message)
			return false;
		if (const auto* set = std::get_if<candyVerbLib::remote::SetParam>(&*message))
			setFromDevice(static_cast<uint8_t>(set->param), set->value);
		else if (const auto* patch = std::get_if<candyVerbLib::Patch>(&*message))
			applyPatch(*patch);
		else if (const auto* meter = std::get_if<candyVerbLib::remote::InputMeter>(&*message))
			m_inputMeterLeds = meter->leds;
		return true;
	}

	// Straight from the device: it answers a patch request only once the host processes audio, and hosts read the
	// parameters and show the editor before that (Logic does not process an idle track at all). Every knob read 0
	// until then. No program change notice: the host reads the parameters after loading a state anyway, and on AU
	// the notice makes program 1 the current preset, which Logic then loads over the state.
	void CandyVerbController::onStateLoaded()
	{
		// A patch the device sent before the load would replace the loaded one when it is parsed
		discardQueuedMidiMessages();
		std::vector<uint8_t> state; // two header bytes, then the device's patch message
		if (!getProcessor().getPlugin().getState(state, synthLib::StateTypeGlobal) || state.size() <= 2)
			return;
		const auto message = candyVerbLib::remote::parse(std::span<const uint8_t>(state).subspan(2));
		if (const auto* patch = message ? std::get_if<candyVerbLib::Patch>(&*message) : nullptr)
			applyPatch(*patch);
	}

	// Set on the knobs at once and sent to the device as one patch: a host that does not process the track (Logic,
	// idle) would otherwise keep the old values until playback, and save them. The host reads all parameters again
	// instead of recording each one, and AU hosts show the program.
	void CandyVerbController::recallMemory(const candyVerbLib::sysex::Parameters& _memory)
	{
		static_cast<CandyVerbProcessor&>(getProcessor()).tempoSync().clear();
		auto patch = snapshot();
		patch.recall(_memory);
		applyPatch(patch);
		const auto sysex = candyVerbLib::remote::makePatch(patch);
		sendSysEx(pluginLib::SysEx(sysex.begin(), sysex.end()));
		getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
	}

	candyVerbLib::Patch CandyVerbController::snapshot() const
	{
		candyVerbLib::Patch patch;
		for (size_t i = 0; i < candyVerbLib::ParamCount; ++i)
		{
			const auto& params = findSynthParam(0, 0, static_cast<uint8_t>(i));
			if (!params.empty())
				patch.set(candyVerbLib::Param(i), params.front()->getUnnormalizedValue());
		}
		return patch;
	}

	// A whole patch is a preset change: no host notification per parameter.
	void CandyVerbController::applyPatch(const candyVerbLib::Patch& _patch) const
	{
		for (size_t i = 0; i < candyVerbLib::ParamCount; ++i)
		{
			for (auto* p : findSynthParam(0, 0, static_cast<uint8_t>(i)))
				p->setValueFromSynth(_patch[candyVerbLib::Param(i)], pluginLib::Parameter::Origin::PresetChange);
		}
	}

	void CandyVerbController::setFromDevice(const uint8_t _index, const int _value) const
	{
		for (auto* p : findSynthParam(0, 0, _index))
			p->setValueFromSynth(_value, pluginLib::Parameter::Origin::Midi);
	}
}
