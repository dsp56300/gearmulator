#include "VirusController.h"

#include <algorithm>
#include <fstream>

#include "ParameterNames.h"
#include "VirusProcessor.h"

#include "virusLib/microcontrollerTypes.h"

#include "VirusEditor.h"

using MessageType = virusLib::SysexMessageType;

namespace virus
{
    constexpr const char* g_midiPacketNames[] =
    {
	    "requestsingle",
	    "requestmulti",
	    "requestsinglebank",
	    "requestmultibank",
	    "requestarrangement",
	    "requestglobal",
	    "requesttotal",
	    "requestcontrollerdump",
	    "parameterchange",
	    "singledump",
	    "multidump",
	    "singledump_C",
    };

    static_assert(std::size(g_midiPacketNames) == static_cast<size_t>(Controller::MidiPacketType::Count));

    const char* midiPacketName(Controller::MidiPacketType _type)
    {
	    return g_midiPacketNames[static_cast<uint32_t>(_type)];
    }

    // the pages of a single, the others hold the multi and the global settings
    static bool isSinglePage(const uint8_t _page)
    {
	    switch (_page)
	    {
	    case virusLib::PAGE_A:
	    case virusLib::PAGE_B:
	    case virusLib::PAGE_6E:
	    case virusLib::PAGE_6F:
		    return true;
	    default:
		    return false;
	    }
    }

    Controller::Controller(VirusProcessor& p, const virusLib::DeviceModel _defaultModel, unsigned char deviceId)
		: pluginLib::Controller(p, virusLib::isTIFamily(_defaultModel) ? "parameterDescriptions_TI.json" : "parameterDescriptions_C.json")
		, m_processor(p)
		, m_defaultModel(_defaultModel)
		, m_deviceId(deviceId)
		, m_onRomChanged(p.evFirmwareChanged)
    {
     	registerParams(p);

		// add lambda to enforce updating patches when virus switches from/to multi/single.
        const auto paramIdx = getParameterIndexByName(g_paramPlayMode);
		auto* parameter = getParameter(paramIdx);
        if(parameter)
		{
			m_multiMode = isMultiMode();

			parameter->onValueChanged.addListener([this](pluginLib::Parameter*)
			{
				m_multiMode = isMultiMode();

				const uint8_t prg = isMultiMode() ? 0x0 : virusLib::SINGLE;
				requestSingle(0, prg);
                requestMulti(0, prg);

				if (onMsgDone)
				{
					onMsgDone();
				}
			});
		}

		m_clockTempo = getParameter(g_paramClockTempo, 0);
		if(m_clockTempo)
		{
			m_clockTempoValue = m_clockTempo->getUnnormalizedValue();

			m_onClockTempoChanged.set(m_clockTempo->onValueChanged, [this](const pluginLib::Parameter* _param)
			{
				m_clockTempoValue = _param->getUnnormalizedValue();
			});
		}

		// ABC models have different factory presets depending on the used ROM, but for the TI we have all presets from all models loaded anyway so no need to replace them at runtime
		if(isTIFamily(m_processor.getModel()))
		{
			requestRomBanks();
		}
		else
		{
			m_onRomChanged = [this](uint32_t)
			{
				requestRomBanks();
			};
		}
	}

    Controller::~Controller() = default;

	void Controller::setHostClockTempo(const int _value)
	{
		// The parameter must not be touched here. Whenever it differs from the host tempo, as long as the host tells
		// one, the message thread sets it to the host tempo again
		m_hostClockTempo.store(_value, std::memory_order_relaxed);

		if(m_clockTempoValue.load(std::memory_order_relaxed) != _value)
			triggerAsyncUpdate();
	}

	void Controller::handleAsyncUpdate()
	{
		const auto value = m_hostClockTempo.load(std::memory_order_relaxed);

		if(!m_clockTempo || value < 0 || m_clockTempo->getUnnormalizedValue() == value)
			return;

		m_clockTempo->setUnnormalizedValue(value, pluginLib::Parameter::Origin::HostAutomation);
		m_clockTempoValue = m_clockTempo->getUnnormalizedValue();
	}

    bool Controller::parseSysexMessage(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source)
	{
        std::string name;
    	pluginLib::MidiPacket::Data data;
        pluginLib::MidiPacket::ParamValues parameterValues;

		if(_msg.size() > 6 && _msg[6] == virusLib::DUMP_EMU_SYNTHSTATE)
		{
			if(!m_frontpanelState.fromMidiEvent(_msg))
				return false;

			// The same LEDs as the Leds class draws, without its brightness curve. The A/B/C drive LFO 1 and 2, the
			// TI all three and the logo, the Snow only its logo, with the tempo
			const auto model = m_processor.getModel();
			const auto ti = virusLib::isTIFamily(model);
			const auto snow = model == virusLib::DeviceModel::Snow;
			const auto& fp = m_frontpanelState;

			auto setLed = [this](const size_t _index, const bool _driven, const float _phase)
			{
				m_ledBrightness[_index].store(_driven ? 1.0f - std::clamp(_phase, 0.0f, 1.0f) : -1.0f, std::memory_order_relaxed);
			};

			setLed(0, !snow, fp.m_lfoPhases[0]);
			setLed(1, !snow, fp.m_lfoPhases[1]);
			setLed(2, ti && !snow, fp.m_lfoPhases[2]);
			setLed(3, ti, snow ? fp.m_bpm : fp.m_logo);

			onFrontPanelStateChanged(m_frontpanelState);
			return true;
		}

        if(parseMidiPacket(name,  data, parameterValues, _msg))
        {
            const auto deviceId = data[pluginLib::MidiDataType::DeviceId];

            if(deviceId != m_deviceId && deviceId != virusLib::OMNI_DEVICE_ID)
                return false; // not intended to this device!

            if(name == midiPacketName(MidiPacketType::SingleDump) || name == midiPacketName(MidiPacketType::SingleDump_C))
                parseSingle(_msg, data, parameterValues);
            else if(name == midiPacketName(MidiPacketType::MultiDump))
                parseMulti(_msg, data, parameterValues);
            else if(name == midiPacketName(MidiPacketType::ParameterChange))
	            parseParamChange(data, _source);
            else
            {
		        LOG("Controller: Begin unhandled SysEx! --");
		        printMessage(_msg);
		        LOG("Controller: End unhandled SysEx! --");
				return false;
            }
			return true;
        }

        LOG("Controller: Begin unknown SysEx! --");
        printMessage(_msg);
        LOG("Controller: End unknown SysEx! --");
		return false;
    }

    bool Controller::parseControllerMessage(const synthLib::SMidiEvent& e)
    {
		return parseControllerDump(e);
    }

    void Controller::parseParamChange(const pluginLib::MidiPacket::Data& _data, synthLib::MidiEventSource _source)
    {
    	const auto page  = _data.find(pluginLib::MidiDataType::Page)->second;
		const auto part  = _data.find(pluginLib::MidiDataType::Part)->second;
		const auto index = _data.find(pluginLib::MidiDataType::ParameterIndex)->second;
		const auto value = _data.find(pluginLib::MidiDataType::ParameterValue)->second;

        const auto& partParams = findSynthParam(part == virusLib::SINGLE ? 0 : part, page, index);

		if (!partParams.empty() && partParams.front()->getDescription().name == g_paramPlayMode)
		{
			// always allow play mode change as the UI will update based on the play mode parameter, we must not
			// drop it even if sent from the synth as it would desync the UI
		}
		else if (!partParams.empty() && partParams.front()->getDescription().isNonPartSensitive())
		{
			// always allow global parameters (e.g. Master Volume) as they are only delivered
			// via parameter change messages, never via single/multi dumps
		}
		else if(_source == synthLib::MidiEventSource::Device)
		{
			// The TI OS reports a parameter change that reached it as a front panel command, while ours reach it as MIDI
			// (Microcontroller::sendParameterChange). Ignore reports anyway, a host stops its automation of a parameter
			// it thinks we edited
			return;
		}

		// The device sends these when it answers a request of ours, after a state load for example, or echoes a change.
		// None of them is an edit, a host turns off automation of a parameter reported as edited (EMU-82)
		const auto fromDevice = _source == synthLib::MidiEventSource::Device;
		const auto origin = fromDevice ? pluginLib::Parameter::Origin::PresetChange : midiEventSourceToParameterOrigin(_source);

		auto apply = [&](pluginLib::Parameter* _param)
		{
			_param->setValueFromSynth(value, origin);
		};

    	if (partParams.empty() && part != 0 && part != virusLib::SINGLE)
		{
            // ensure it's not global
			const auto& globalParams = findSynthParam(0, page, index);
			if (globalParams.empty())
			{
                jassertfalse;
                return;
            }
            for (const auto& param : globalParams)
            {
				if (!param->getDescription().isNonPartSensitive())
				{
					jassertfalse;
					return;
				}
            }
			for (const auto& param : globalParams)
				apply(param);
		}
		for (const auto& param : partParams)
			apply(param);

		// the host reads the values again if one changed, it was not notified of the change
		if (fromDevice)
			onPresetParametersChanged();

		// TODO:
        /**
         If a
        global  parameter  or  a  Multi  parameter  is  ac-
        cessed,  which  is  not  part-sensitive  (e.g.  Input
        Boost  or  Multi  Delay  Time),  the  part  number  is
        ignored
         */
    }
	
    juce::StringArray Controller::getSinglePresetNames(virusLib::BankNumber _bank) const
    {
		if (_bank == virusLib::BankNumber::EditBuffer)
		{
			jassertfalse;
			return {};
		}

		const auto bank = virusLib::toArrayIndex(_bank);

        if (bank >= m_singles.size() || bank < 0)
        {
            jassertfalse;
            return {};
        }

        juce::StringArray bankNames;
        for (auto i = 0; i < 128; i++)
            bankNames.add(m_singles[bank][i].name);
        return bankNames;
    }

    std::string Controller::getSinglePresetName(const pluginLib::MidiPacket::ParamValues& _values) const
    {
        return getParamString("SingleName%u", kNameLength, _values);
    }

    std::string Controller::getSinglePresetName(const pluginLib::MidiPacket::AnyPartParamValues& _values) const
    {
        return getParamString("SingleName%u", kNameLength, _values);
    }

    std::string Controller::getMultiPresetName(const pluginLib::MidiPacket::ParamValues& _values) const
    {
        return getParamString("MultiName%u", kNameLength, _values);
    }

	void Controller::setSinglePresetName(const uint8_t _part, const juce::String& _name) const
	{
		setParamString("SingleName%u", kNameLength, _part, _name.toStdString(), ' ');
	}

	std::string Controller::getMultiPresetName() const
	{
		return getParamString("MultiName%u", kNameLength, 0);
	}

	void Controller::setMultiPresetName(const juce::String& _name) const
	{
		setParamString("MultiName%u", kNameLength, 0, _name.toStdString(), ' ');
	}

    bool Controller::isMultiMode() const
	{
		return getParameter(g_paramPlayMode, 0)->getUnnormalizedValue();
	}

	void Controller::setPlayMode(const uint8_t _playMode)
	{
		auto* param = getParameter(getParameterIndexByName(g_paramPlayMode));

		param->setUnnormalizedValueNotifyingHost(_playMode, pluginLib::Parameter::Origin::Ui);

		// we send this directly here as we request a new arrangement below, we don't want to wait on juce to inform the knob to have changed
		sendParameterChange(*param, _playMode, pluginLib::Parameter::Origin::Ui);

		evPlayModeSet(_playMode);

		requestArrangement();
	}

	std::string Controller::getCurrentPartPresetName(const uint8_t _part) const
	{
		return getParamString("SingleName%u", kNameLength, _part);
	}

	void Controller::setCurrentPartPreset(uint8_t _part, const virusLib::BankNumber _bank, uint8_t _prg)
	{
    	if(_bank == virusLib::BankNumber::EditBuffer || _prg > m_singles[0].size())
    	{
			jassertfalse;
			return;
    	}

    	const auto bank = virusLib::toArrayIndex(_bank);

		if (bank >= m_singles.size())
		{
			jassertfalse;
			return;
		}

		const uint8_t pt = isMultiMode() ? _part : virusLib::SINGLE;

		sendParameterChange(MessageType::PARAM_CHANGE_C, pt, virusLib::PART_BANK_SELECT, virusLib::toMidiByte(_bank));
		sendParameterChange(MessageType::PARAM_CHANGE_C, pt, virusLib::PART_PROGRAM_CHANGE, _prg);

		requestSingle(toMidiByte(virusLib::BankNumber::EditBuffer), pt);

		m_currentBank[_part] = _bank;
		m_currentProgram[_part] = _prg;
        m_currentPresetSource[_part] = PresetSource::Rom;
	}

	void Controller::setCurrentPartPresetSource(uint8_t _part, PresetSource _source)
	{
        m_currentPresetSource[_part] = _source;

		if(_part == 0)
			m_presetSourceMultiMode = isMultiMode();
	}

	virusLib::BankNumber Controller::getCurrentPartBank(const uint8_t _part) const
    {
	    return m_currentBank[_part];
    }

	uint8_t Controller::getCurrentPartProgram(const uint8_t _part) const
    {
	    return m_currentProgram[_part];
    }

	Controller::PresetSource Controller::getCurrentPartPresetSource(uint8_t _part) const
	{
		// part 0 is the single in single mode and the first part in multi mode: after a switch of the play mode it
		// plays another patch than the patch manager loaded
		if(_part == 0 && m_currentPresetSource[0] == PresetSource::Browser && m_presetSourceMultiMode != isMultiMode())
			return PresetSource::Unknown;

        return m_currentPresetSource[_part];
	}

	bool Controller::parseSingle(pluginLib::MidiPacket::Data& _data, pluginLib::MidiPacket::AnyPartParamValues& _parameterValues, const pluginLib::SysEx& _msg) const
	{
        MidiPacketType unused;
        return parseSingle(_data, _parameterValues, _msg, unused);
	}

	bool Controller::parseSingle(pluginLib::MidiPacket::Data& _data, pluginLib::MidiPacket::AnyPartParamValues& _parameterValues, const pluginLib::SysEx& _msg, MidiPacketType& usedPacketType) const
	{
        const auto packetName = midiPacketName(MidiPacketType::SingleDump);

    	auto* m = getMidiPacket(packetName);

    	if(!m)
            return false;

    	usedPacketType = MidiPacketType::SingleDump;

        if(_msg.size() > m->size())
        {
	        pluginLib::SysEx temp;
            temp.insert(temp.begin(), _msg.begin(), _msg.begin() + (m->size()-1));
            temp.push_back(0xf7);
	    	return parseMidiPacket(*m, _data, _parameterValues, temp);
        }

		if(_msg.size() < m->size())
        {
			const auto* mc = getMidiPacket(midiPacketName(MidiPacketType::SingleDump_C));
	    	if(!mc)
	            return false;
            usedPacketType = MidiPacketType::SingleDump_C;
	    	return parseMidiPacket(*mc, _data, _parameterValues, _msg);
        }

    	return parseMidiPacket(*m, _data, _parameterValues, _msg);
    }

	std::vector<uint8_t> Controller::getPartsForMidiChannel(const uint8_t _channel)
	{
		std::vector<uint8_t> parts;
		if(isMultiMode())
		{
			for(uint8_t p=0; p<getPartCount(); ++p)
			{
				const auto idx = getParameterIndexByName(g_paramPartMidiChannel);

				if(idx == pluginLib::Controller::InvalidParameterIndex)
					continue;

				const auto v = getParameter(idx, p);
				if(v->getUnnormalizedValue() == _channel)
					parts.push_back(p);
			}
		}
		else
		{
			const auto idx = getParameterIndexByName(g_paramMidiChannel);

			if(idx == pluginLib::Controller::InvalidParameterIndex)
				return parts;

			const auto v = getParameter(idx, 0);
			if(v->getUnnormalizedValue() == _channel)
				parts.push_back(0);
		}
		return parts;
	}

	bool Controller::getLedBrightness(const std::string& _name, float& _brightness) const
	{
		static constexpr const char* g_ledNames[] = {"lfo1", "lfo2", "lfo3", "logo"};

		for(size_t i=0; i<std::size(g_ledNames); ++i)
		{
			if(_name != g_ledNames[i])
				continue;

			_brightness = m_ledBrightness[i].load(std::memory_order_relaxed);
			return _brightness >= 0.0f;
		}
		return false;
	}

	void Controller::parseSingle(const pluginLib::SysEx& _msg, const pluginLib::MidiPacket::Data& _data, const pluginLib::MidiPacket::ParamValues& _parameterValues)
	{
        SinglePatch patch;

        patch.bankNumber = virusLib::fromMidiByte(_data.find(pluginLib::MidiDataType::Bank)->second);
        patch.progNumber = _data.find(pluginLib::MidiDataType::Program)->second;

        patch.name = getSinglePresetName(_parameterValues);

        patch.data = _msg;

		if (patch.bankNumber == virusLib::BankNumber::EditBuffer)
		{
            if(patch.progNumber == virusLib::SINGLE)
                m_singleEditBuffer = patch;
            else
                m_singleEditBuffers[patch.progNumber] = patch;

			// virus sends also the single buffer not matter what's the mode. (?? no, both is requested, so both is sent)
			// instead of keeping both, we 'encapsulate' this into first channel.
			// the logic to maintain this is done by listening the global single/multi param.
			if (isMultiMode() && patch.progNumber == virusLib::SINGLE)
				return;
			if (!isMultiMode() && patch.progNumber == 0x0)
				return;

			const uint8_t ch = patch.progNumber == virusLib::SINGLE ? 0 : patch.progNumber;

			const auto isStateSync = m_pendingStateSyncs[ch] > 0;
			if(isStateSync)
				--m_pendingStateSyncs[ch];

            const auto locked = isStateSync ? std::unordered_set<std::string>() : m_locking.getLockedParameterNames(ch);

			// if there are locked parameters and the current values in the received preset do not match
			// the values of the parameters that are locked, create a new preset that contains all
			// locked parameter values and send it back to the device
			std::unordered_set<const pluginLib::Parameter*> lockedParamsToApply;

            for (const auto& parameterValue : _parameterValues)
            {
	            auto* p = getParameter(parameterValue.first.second, ch);

				// if a parameter is not locked, apply it
                if(locked.find(p->getDescription().name) == locked.end())
					p->setValueFromSynth(parameterValue.second, pluginLib::Parameter::Origin::PresetChange);
				// otherwise, remember the locked parameter if the locked value doesn't match the preset value
				else if (parameterValue.second != p->getUnnormalizedValue())
					lockedParamsToApply.insert(p);
            }

			// if we have any locked parameters that need to be applied, create a new preset and send it to the device
			if (!lockedParamsToApply.empty())
			{
				auto newDump = createSingleDump(patch.progNumber == virusLib::SINGLE ? 0 : patch.progNumber, virusLib::toMidiByte(virusLib::BankNumber::EditBuffer), patch.progNumber);
				sendSysEx(newDump);
			}

            onPresetParametersChanged();

            if(getCurrentPartPresetSource(ch) != PresetSource::Browser)
            {
	            bool found = false;
	            for(size_t b=0; b<m_singles.size() && !found; ++b)
	            {
		            const auto& singlePatches = m_singles[b];

	                for(size_t s=0; s<singlePatches.size(); ++s)
	                {
	                    const auto& singlePatch = singlePatches[s];

	                    if(singlePatch.name == patch.name)
	                    {
	                        m_currentBank[ch] = virusLib::fromArrayIndex(static_cast<uint8_t>(b));
	                        m_currentProgram[ch] = static_cast<uint8_t>(s);
	                        m_currentPresetSource[ch] = PresetSource::Rom;
	                        found = true;
	                        break;
	                    }
	                }
	            }

	            if(!found)
	            {
		            m_currentProgram[ch] = 0;
	                m_currentBank[ch] = virusLib::BankNumber::EditBuffer;
	                m_currentPresetSource[ch] = PresetSource::Unknown;
	            }
            }
            else
            {
	            m_currentProgram[ch] = 0;
                m_currentBank[ch] = virusLib::BankNumber::EditBuffer;
            }

			// the part, not the program number: in single mode that is virusLib::SINGLE, which is no part
			if (onProgramChange)
				onProgramChange(ch);
		}
		else
		{
            const auto bank = toArrayIndex(patch.bankNumber);
            const auto program = patch.progNumber;

			m_singles[bank][program] = patch;

            if(onRomPatchReceived)
				onRomPatchReceived(patch.bankNumber, program);
		}
	}

	void Controller::parseMulti(const pluginLib::SysEx& _msg, const pluginLib::MidiPacket::Data& _data, const pluginLib::MidiPacket::ParamValues& _parameterValues)
    {
        const auto bankNumber = _data.find(pluginLib::MidiDataType::Bank)->second;

		/* If it's a multi edit buffer, set the part global-page parameters
		 * to their multi equivalents (PAGE_C for Osirus, PAGE_D for OsTIrus) */
		if (bankNumber == 0)
        {
	        m_multiEditBuffer.progNumber = _data.find(pluginLib::MidiDataType::Program)->second;
	        m_multiEditBuffer.name = getMultiPresetName(_parameterValues);
	        m_multiEditBuffer.data = _msg;

			// Multi dump params live on PAGE_C (per-part instrument params like
			// Part Volume, Part Pan, etc.) and on the global page (MultiName,
			// Clock Tempo, etc.). For Osirus/ABC both are PAGE_C. For OsTIrus/TI
			// globals moved to PAGE_D, but per-part params stayed on PAGE_C.
			// Accept both pages so neither set is silently dropped.
			const auto globalPage = virusLib::isTIFamily(m_processor.getModel())
				? virusLib::PAGE_D
				: virusLib::PAGE_C;

			for (const auto & paramValue : _parameterValues)
			{
                const auto rawPart = paramValue.first.first;
                const auto index = paramValue.first.second;
                const auto value = paramValue.second;

                // Global multi parameters (MultiName, Clock Tempo, Delay Mode, ...)
                // arrive with part == AnyPart. Map those to part 0 so they land
                // on a valid Parameter object.
                const auto part = rawPart == pluginLib::MidiPacket::AnyPart ? 0 : rawPart;

                auto* param = getParameter(index, part);
                if(!param)
                    continue;

                const auto& desc = param->getDescription();

                if(desc.page != virusLib::PAGE_C && desc.page != globalPage)
                    continue;

                param->setValueFromSynth(value, pluginLib::Parameter::Origin::PresetChange);
			}

			onPresetParametersChanged();

			if(onMultiReceived)
				onMultiReceived();
		}
    }

	bool Controller::parseControllerDump(const synthLib::SMidiEvent& _e)
	{
		const uint8_t status = _e.a & 0xf0;
    	const uint8_t channel = _e.a & 0x0f;

		// Controllers and program changes from the device are its MIDI output (arpeggiator, Keyb to MIDI of a TI) or
		// answer a controller dump request, never an edit. Taken as one, an echo stops host automation (EMU-82), and the
		// controller number points to an unrelated parameter, CC 0 to the patch version
		if(_e.source == synthLib::MidiEventSource::Device && status != synthLib::M_POLYPRESSURE)
			return false;

		uint8_t page;

		if (status == synthLib::M_CONTROLCHANGE)
		{
			page = virusLib::PAGE_A;
		}
		else if (status == synthLib::M_POLYPRESSURE)
		{
			// device decides if PP is enabled and will echo any parameter change to us. Reject any other source
			if(_e.source != synthLib::MidiEventSource::Device)
				return false;
			page = virusLib::PAGE_B;
		}
		else if(status == synthLib::M_PROGRAMCHANGE)
		{
			if(isMultiMode())
			{
				const auto idx = getParameterIndexByName(g_paramPartMidiChannel);
				assert(idx != pluginLib::Controller::InvalidParameterIndex);

				auto parts = getPartsForMidiChannel(channel);
				for(const auto& p : parts)
				{
					const auto v = getParameter(idx, p);
					if(v->getUnnormalizedValue() != channel)
						continue;
					// the part no longer plays what the patch manager loaded, it may select what it plays now
					m_currentPresetSource[p] = PresetSource::Unknown;
					requestSingle(toMidiByte(virusLib::BankNumber::EditBuffer), p);
				}
			}
			else
			{
				m_currentPresetSource[0] = PresetSource::Unknown;
				requestSingle(toMidiByte(virusLib::BankNumber::EditBuffer), virusLib::SINGLE);
			}
			return true;
		}
		else
		{
			return false;
		}

		const auto& params = findSynthParam(channel, page, _e.b);
		for (const auto & p : params)
			p->setValueFromSynth(_e.c, midiEventSourceToParameterOrigin(_e.source));

		return true;
	}

    void Controller::printMessage(const pluginLib::SysEx &msg)
    {
		std::stringstream ss;
        ss << "[size " << msg.size() << "] ";
        for(size_t i=0; i<msg.size(); ++i)
        {
            ss << HEXN(static_cast<int>(msg[i]), 2);
            if(i < msg.size()-1)
                ss << ',';
        }
        const auto s(ss.str());
		LOG(s);
    }

    void Controller::onStateLoaded()
    {
		requestTotal();
		requestArrangement();

		// the arrangement comes with one edit buffer single per part, in either play mode
		for (auto& s : m_pendingStateSyncs)
			++s;
	}

    uint8_t Controller::getPartCount() const
    {
	    return m_processor.getModel() == virusLib::DeviceModel::Snow ? 4 : 16;
    }

    bool Controller::requestProgram(uint8_t _bank, uint8_t _program, bool _multi) const
    {
        std::map<pluginLib::MidiDataType, uint8_t> data;

        data.insert(std::make_pair(pluginLib::MidiDataType::Bank, _bank));
        data.insert(std::make_pair(pluginLib::MidiDataType::Program, _program));

		return sendSysEx(_multi ? MidiPacketType::RequestMulti : MidiPacketType::RequestSingle, data);
    }

    bool Controller::requestSingle(uint8_t _bank, uint8_t _program) const
    {
        return requestProgram(_bank, _program, false);
    }

    bool Controller::requestMulti(uint8_t _bank, uint8_t _program) const
    {
        return requestProgram(_bank, _program, true);
    }

    bool Controller::requestSingleBank(uint8_t _bank) const
    {
        std::map<pluginLib::MidiDataType, uint8_t> data;
        data.insert(std::make_pair(pluginLib::MidiDataType::Bank, _bank));

        return sendSysEx(MidiPacketType::RequestSingleBank, data);
    }

    bool Controller::requestTotal() const
    {
        return sendSysEx(MidiPacketType::RequestTotal);
    }

    bool Controller::requestArrangement() const
    {
        return sendSysEx(MidiPacketType::RequestArrangement);
    }

    void Controller::requestRomBanks()
    {
		const auto* rom = m_processor.getSelectedRom();

		if (!rom)
			return;

		// 2 RAM banks (A, B) + ROM banks from ROM file
		m_singles.resize(2 + rom->getNumSingleBanks());

		// Populate ROM banks directly from ROM data instead of requesting via MIDI
		for (uint32_t b = 2; b < getBankCount(); ++b)
		{
			virusLib::ROMFile::TPreset firstPreset;
			if (!rom->getSingle(static_cast<int>(b - 2), 0, firstPreset))
				break;
			if (virusLib::ROMFile::getSingleName(firstPreset).size() != 10)
				break;

			for (uint8_t p = 0; p < 128; ++p)
			{
				virusLib::ROMFile::TPreset preset;
				if (!rom->getSingle(static_cast<int>(b - 2), p, preset))
					break;

				const auto name = virusLib::ROMFile::getSingleName(preset);
				if (name.size() != 10)
					break;

				auto& patch = m_singles[b][p];
				patch.name = name;
				patch.bankNumber = virusLib::fromArrayIndex(static_cast<uint8_t>(b));
				patch.progNumber = p;
			}
		}
    }

    bool Controller::sendSysEx(MidiPacketType _type) const
    {
	    std::map<pluginLib::MidiDataType, uint8_t> params;
        return sendSysEx(_type, params);
    }

    bool Controller::sendSysEx(MidiPacketType _type, std::map<pluginLib::MidiDataType, uint8_t>& _params) const
    {
        _params.insert(std::make_pair(pluginLib::MidiDataType::DeviceId, m_deviceId));
        return pluginLib::Controller::sendSysEx(midiPacketName(_type), _params);
    }

    void Controller::sendParameterChange(const pluginLib::Parameter& _parameter, const pluginLib::ParamValue _value, pluginLib::Parameter::Origin _origin)
    {
        const auto& desc = _parameter.getDescription();

        // The A, B and C have no parameter for the value of a soft knob, only its destination is one
        if (desc.isSoftKnob() && !virusLib::isTIFamily(m_defaultModel))
            return;

        // In single mode a Virus applies a parameter of the single only if it is addressed to the single, as a
        // program change is. The emulation takes part 0 as well, the hardware does not (BUG-10306)
        auto part = _parameter.getPart();
        if (part == 0 && !isMultiModeAnyThread() && isSinglePage(desc.page))
            part = virusLib::SINGLE;

        sendParameterChange(desc.page, part, desc.index, static_cast<uint8_t>(_value));
    }

    bool Controller::sendParameterChange(uint8_t _page, uint8_t _part, uint8_t _index, uint8_t _value) const
    {
        std::map<pluginLib::MidiDataType, uint8_t> data;

        data.insert(std::make_pair(pluginLib::MidiDataType::Page, _page));
        data.insert(std::make_pair(pluginLib::MidiDataType::Part, _part));
        data.insert(std::make_pair(pluginLib::MidiDataType::ParameterIndex, _index));
        data.insert(std::make_pair(pluginLib::MidiDataType::ParameterValue, _value));

    	return sendSysEx(MidiPacketType::ParameterChange, data);
    }

    void Controller::sendSoftKnobMidi(const pluginLib::Parameter& _softKnob, const pluginLib::ParamValue _value) const
    {
        const auto part = _softKnob.getPart();
        const auto multiMode = isMultiMode();

        if(!multiMode && part != 0)
            return;

        for(size_t i=0; i<std::size(g_paramSoftKnobs); ++i)
        {
            if(_softKnob.getDescription().name != g_paramSoftKnobs[i])
                continue;

            const auto* channel = multiMode ? getParameter(g_paramPartMidiChannel, part) : getParameter(g_paramMidiChannel, 0);
            const auto* controller = getParameter(g_paramSoftKnobControllers[i], 0);

            // the Virus sends it to its MIDI output and does not process it itself
            getProcessor().sendMidiOutput(synthLib::SMidiEvent(synthLib::MidiEventSource::Editor,
                static_cast<uint8_t>(synthLib::M_CONTROLCHANGE | (channel->getUnnormalizedValue() & 0x0f)),
                static_cast<uint8_t>(controller->getUnnormalizedValue()), static_cast<uint8_t>(_value)));
            return;
        }
    }

    bool Controller::isValueAvailable(const pluginLib::Parameter& _parameter, const pluginLib::ParamValue _value) const
    {
        // The OS of the A and B ends its list of soft knob destinations at Arp Hold. The C appended the mid EQ and the
        // amounts of Assign 4 to 6, which the A and B do not have
        constexpr pluginLib::ParamValue lastDestinationAB = 111;

        if(_value <= lastDestinationAB)
            return true;

        const auto model = m_processor.getModel();
        if(model != virusLib::DeviceModel::A && model != virusLib::DeviceModel::B)
            return true;

        const auto& name = _parameter.getDescription().name;
        return std::find(std::begin(g_paramSoftKnobDestinations), std::end(g_paramSoftKnobDestinations), name) == std::end(g_paramSoftKnobDestinations);
    }

    synthLib::SysexBuffer Controller::createSingleDump(uint8_t _part, uint8_t _bank, uint8_t _program)
    {
	    pluginLib::MidiPacket::Data data;

        data.insert(std::make_pair(pluginLib::MidiDataType::DeviceId, m_deviceId));
        data.insert(std::make_pair(pluginLib::MidiDataType::Bank, _bank));
        data.insert(std::make_pair(pluginLib::MidiDataType::Program, _program));

        synthLib::SysexBuffer dst;

    	if(!createMidiDataFromPacket(dst, midiPacketName(MidiPacketType::SingleDump), data, _part))
            return {};

        return dst;
    }

    synthLib::SysexBuffer Controller::createSingleDump(MidiPacketType _packet, uint8_t _bank, uint8_t _program, const pluginLib::MidiPacket::AnyPartParamValues& _paramValues)
    {
        const auto* m = getMidiPacket(midiPacketName(_packet));
		assert(m && "midi packet not found");

    	if(!m)
			return {};

		pluginLib::MidiPacket::Data data;
		pluginLib::MidiPacket::NamedParamValues paramValues;

        data.insert(std::make_pair(pluginLib::MidiDataType::DeviceId, m_deviceId));
        data.insert(std::make_pair(pluginLib::MidiDataType::Bank, _bank));
        data.insert(std::make_pair(pluginLib::MidiDataType::Program, _program));

        if(!createNamedParamValues(paramValues, _paramValues))
            return {};

        pluginLib::MidiPacket::Sysex dst;
        if(!m->create(dst, data, paramValues))
            return {};
        return dst;
    }

    synthLib::SysexBuffer Controller::modifySingleDump(const synthLib::SysexBuffer& _sysex, const virusLib::BankNumber _newBank, const uint8_t _newProgram) const
    {
        auto* m = getMidiPacket(midiPacketName(MidiPacketType::SingleDump));
        assert(m);

        const auto idxBank = m->getByteIndexForType(pluginLib::MidiDataType::Bank);
        const auto idxProgram = m->getByteIndexForType(pluginLib::MidiDataType::Program);

        assert(idxBank != pluginLib::MidiPacket::InvalidIndex);
        assert(idxProgram != pluginLib::MidiPacket::InvalidIndex);

        auto data = _sysex;

        data[idxBank] = toMidiByte(_newBank);
        data[idxProgram] = _newProgram;

        return data;
    }

    void Controller::selectPrevPreset(const uint8_t _part)
    {
		if(getCurrentPartProgram(_part) > 0)
		{
            setCurrentPartPreset(_part, getCurrentPartBank(_part), getCurrentPartProgram(_part) - 1);
		}
    }

    void Controller::selectNextPreset(uint8_t _part)
    {
		if(getCurrentPartProgram(_part) < m_singles[0].size())
		{
            setCurrentPartPreset(_part, getCurrentPartBank(_part), getCurrentPartProgram(_part) + 1);
		}
    }

    std::string Controller::getBankName(uint32_t _index) const
    {
        char temp[32]{0};

        if(getBankCount() <= 26)
        {
	        snprintf(temp, sizeof(temp), "Bank %c", 'A' + _index);
        }
        else if(_index < 2)
        {
	        snprintf(temp, sizeof(temp), "RAM Bank %c", 'A' + _index);
        }
        else
        {
            _index -= 2;

            const auto countTI      = virusLib::ROMFile::getRomBankCount(virusLib::DeviceModel::TI);
            const auto countTI2     = virusLib::ROMFile::getRomBankCount(virusLib::DeviceModel::TI2);

            if(_index < countTI)	                sprintf(temp, "TI Rom %c", 'A' + _index);
            else if(_index < countTI + countTI2)	sprintf(temp, "TI2 Rom %c", 'A' + (_index - countTI));
            else			    		            sprintf(temp, "Snow Rom %c", 'A' + (_index - countTI - countTI2));
        }
        return temp;
    }

    bool Controller::activatePatch(const synthLib::SysexBuffer& _sysex)
    {
		return activatePatch(_sysex, isMultiMode() ? getCurrentPart() : static_cast<uint8_t>(virusLib::ProgramType::SINGLE));
    }

    bool Controller::getSingleEditBufferProgram(uint32_t _part, const bool _multiMode, uint8_t& _program)
    {
        if(_part == virusLib::ProgramType::SINGLE)
        {
            if(_multiMode)
	            _part = 0;
        }
        else if(_part >= 16)
        {
            return false;
        }
        else if(!_multiMode && _part == 0)
        {
            _part = virusLib::ProgramType::SINGLE;
        }

        _program = static_cast<uint8_t>(_part);
        return true;
    }

    void Controller::onSingleActivated(const uint8_t _program)
    {
		requestSingle(toMidiByte(virusLib::BankNumber::EditBuffer), _program);

		setCurrentPartPresetSource(_program == virusLib::ProgramType::SINGLE ? 0 : _program, PresetSource::Browser);
    }

    bool Controller::activatePatch(const synthLib::SysexBuffer& _sysex, const uint32_t _part)
    {
        uint8_t program;

        if(!getSingleEditBufferProgram(_part, isMultiMode(), program))
            return false;

		// re-pack, force to edit buffer
    	const auto msg = modifySingleDump(_sysex, virusLib::BankNumber::EditBuffer, program);

		if(msg.empty())
			return false;

		sendSysEx(msg);

		onSingleActivated(program);

		return true;
    }
}; // namespace Virus
