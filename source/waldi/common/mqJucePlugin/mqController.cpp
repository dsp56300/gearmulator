#include "mqController.h"

#include <fstream>

#include "mqEditor.h"
#include "mqXphorm.h"
#include "PluginProcessor.h"

#include "mqLib/mqstate.h"

#include "dsp56kBase/logging.h"

namespace mqJucePlugin
{
	constexpr const char* g_midiPacketNames[] =
	{
	    "requestsingle",
	    "requestmulti",
	    "requestdrum",
	    "requestsinglebank",
	    "requestmultibank",
	    "requestdrumbank",
	    "requestglobal",
	    "requestmode",
	    "requestallsingles",
	    "requestpattern",
	    "singleparameterchange",
	    "multiparameterchange",
	    "globalparameterchange",
	    "singledump",
	    "singledump_Q",
	    "multidump",
	    "globaldump",
	    "modedump",
	    "patterndump",
	};

	static_assert(std::size(g_midiPacketNames) == static_cast<size_t>(Controller::MidiPacketType::Count));

	// The Q step sequencer pattern parameters use logical page 200 in the parameter
	// descriptions, but the loader decomposes any index >= 128 into page increments
	// (parameterdescriptions.cpp), so the 501 pattern parameters end up spread across
	// pages 200..204. No other parameter family reaches page 200, so page >= 200 uniquely
	// identifies a pattern parameter.
	static bool isPatternPage(const uint8_t _page)
	{
		return _page >= 200;
	}

	static const char* midiPacketName(Controller::MidiPacketType _type)
	{
		return g_midiPacketNames[static_cast<uint32_t>(_type)];
	}

	Controller::Controller(AudioPluginAudioProcessor& p, unsigned char _deviceId)
		: wJucePlugin::Controller(p, p.getModel() == mqLib::DeviceModel::Q ? "parameterDescriptions_q.json" : "parameterDescriptions_mq.json", _deviceId)
		, m_model(p.getModel())
	{
	    registerParams(p);

		if (m_model == mqLib::DeviceModel::Q)
			m_xphorm = std::make_unique<Xphorm>(*this);

		// The Q receives MIDI at the speed of a MIDI cable (see mqLib::Hardware), so dragging a control or dense
		// automation would queue up changes faster than they can be delivered and the device would fall further
		// and further behind. Coalesce them to 25 changes per second, the same as the JE-8086 does.
		if (m_model == mqLib::DeviceModel::Q)
		{
			for (const auto* params : {&getExposedParameters(), &getInternalParameters()})
			{
				for (const auto& it : *params)
				{
					for (auto* param : it.second)
						param->setRateLimitMilliseconds(1000 / 25);
				}
			}
		}

		// The Q step sequencer has no working single-parameter change (the firmware ignores PATP), so every
		// page-200 parameter change sends the whole 545-byte pattern dump. Dragging a step knob (e.g. the
		// step cutoff) would otherwise flood the device with full dumps and the changes lagged behind. Rate
		// limit those parameters so rapid moves are coalesced into fewer dumps. Page 200 only exists on the
		// Q, so this is a no-op on the microQ.
		for (uint8_t part = 0; part < 16; ++part)
		{
			for (auto* param : getPatternParameters(part))
				param->setRateLimitMilliseconds(1000 / 5);	// a 545 byte pattern dump takes 175 ms at MIDI speed
		}

		onPlayModeChanged.addListener(0, [this](bool multiMode)
		{
			if(!isBulkTransfer())
				requestAllPatches();
		});
	}

	Controller::~Controller() = default;

	void Controller::sendSingle(const synthLib::SysexBuffer& _sysex)
	{
		sendSingle(_sysex, getCurrentPart());
	}

	pluginLib::Parameter* Controller::getPartSoundBankParameter(const uint8_t _part)
	{
		if(!isMultiMode() || m_model != mqLib::DeviceModel::Q)
			return nullptr;

		char paramName[24];
		(void)snprintf(paramName, sizeof(paramName), "MI%uSoundBank", _part);
		return getParameter(paramName, 0);
	}

	void Controller::sendSingle(const synthLib::SysexBuffer& _sysex, const uint8_t _part)
	{
		// A multi instrument served by a drum map (sound bank D/E, ~a quarter of the factory
		// multis do this) keeps playing that drum map, so a single loaded onto such a part would
		// never be heard - the device even refuses sound edits with "No Drumsound Edit". Point the
		// instrument back at a sound bank first; the single dump below then fills its edit buffer.
		if(auto* p = getPartSoundBankParameter(_part); p && p->getUnnormalizedValue() >= 4)
			p->setUnnormalizedValueNotifyingHost(0, pluginLib::Parameter::Origin::Ui);	// 0 = sound bank A

		synthLib::SysexBuffer data;

		if (!createSingleEditBufferDump(data, _sysex, _part, isMultiMode()))
			return;

		pluginLib::Controller::sendSysEx(data);

		onSingleSent(_part);
	}

	bool Controller::createSingleEditBufferDump(synthLib::SysexBuffer& _result, const synthLib::SysexBuffer& _sysex, const uint8_t _part, const bool _multiMode) const
	{
		_result = _sysex;

		_result[wLib::IdxBuffer] = static_cast<uint8_t>(_multiMode ? mqLib::MidiBufferNum::SingleEditBufferMultiMode : mqLib::MidiBufferNum::SingleEditBufferSingleMode);
		_result[wLib::IdxLocation] = _multiMode ? _part : 0;
		_result[wLib::IdxDeviceId] = m_deviceId;

		// update the checksum with whichever packet definition matches the dump size. Note that
		// definitions may be absent (the Q json has no separate singledump_Q, its native
		// singledump already is the Q format) and that the other model's format can still
		// arrive here (the device converts it) - fall back to the generic mq-family checksum.
		const auto* p = getMidiPacket(g_midiPacketNames[SingleDump]);

		if (p && p->updateChecksums(_result))
			return true;

		p = getMidiPacket(g_midiPacketNames[SingleDumpQ]);

		if (p && p->updateChecksums(_result))
			return true;

		return mqLib::State::updateChecksum(_result);
	}

	void Controller::onSingleSent(const uint8_t _part)
	{
		sendLockedParameters(_part);

		if(!isBulkTransfer())
		{
			requestSingle(isMultiMode() ? mqLib::MidiBufferNum::SingleEditBufferMultiMode : mqLib::MidiBufferNum::SingleEditBufferSingleMode,
				isMultiMode() ? mqLib::MidiSoundLocation::EditBufferFirstMultiSingle : mqLib::MidiSoundLocation::EditBufferCurrentSingle);
		}
	}

	void Controller::sendMulti(const synthLib::SysexBuffer& _sysex)
	{
		auto data = _sysex;
		data[wLib::IdxBuffer] = static_cast<uint8_t>(mqLib::MidiBufferNum::MultiEditBuffer);
		data[wLib::IdxDeviceId] = m_deviceId;
		mqLib::State::updateChecksum(data);
		pluginLib::Controller::sendSysEx(data);

		if(!isBulkTransfer())
			requestMulti(mqLib::MidiBufferNum::MultiEditBuffer, mqLib::MidiSoundLocation::EditBufferFirstMultiSingle);
	}

	void Controller::sendDrum(const synthLib::SysexBuffer& _sysex)
	{
		auto data = _sysex;
		data[wLib::IdxBuffer] = static_cast<uint8_t>(mqLib::MidiBufferNum::DrumEditBuffer);
		data[wLib::IdxDeviceId] = m_deviceId;
		mqLib::State::updateChecksum(data);
		pluginLib::Controller::sendSysEx(data);
	}

	void Controller::onStateLoaded()
	{
		if (m_xphorm)
			m_xphorm->onStateLoaded();

		// Once after the controller is created and after every state restore, which replaces the device's edit
		// buffers. The global dump tells the microQ's play mode and its answer requests all patches. The Q's play
		// mode lives in the dedicated Mode dump, a reply that changes it makes the editor follow and request the
		// buffers of that mode
		sendSysEx(RequestGlobal);

		if (m_model == mqLib::DeviceModel::Q)
		{
			sendSysEx(RequestMode);

			// see ModeRequestTimer
			m_modeRequestTimer.remaining = 3;
			m_modeRequestTimer.startTimer(3000);
		}
	}

	std::string Controller::getSingleName(const pluginLib::MidiPacket::ParamValues& _values) const
	{
	    return getParamString("Name%02u", 16, _values);
	}

	std::string Controller::getSingleName(const pluginLib::MidiPacket::AnyPartParamValues& _values) const
	{
	    return getParamString("Name%02u", 16, _values);
	}

	std::string Controller::getCategory(const pluginLib::MidiPacket::AnyPartParamValues& _values) const
	{
	    return getParamString("Category%02u", 4, _values);
	}

	void Controller::parseSingle(const pluginLib::SysEx& _msg, const pluginLib::MidiPacket::Data& _data, const pluginLib::MidiPacket::ParamValues& _params)
	{
		// a program that a sound blends toward
		if (m_xphorm && m_xphorm->receive(_msg))
			return;

	    Patch patch;
	    patch.data = _msg;
	    patch.name = getSingleName(_params);

	    auto bank = _data.at(pluginLib::MidiDataType::Bank);
	    const auto prog = _data.at(pluginLib::MidiDataType::Program);

		// the Q labels the multi instrument edit buffer dumps as buffer 0x20 with the
		// instrument number in the location (e.g. the broadcast when the device enters
		// Multi mode) - normalize to the multi-mode buffer so that the multi handling
		// (incl. the request chaining) below works
		if(m_model == mqLib::DeviceModel::Q && isMultiMode() && bank == static_cast<uint8_t>(mqLib::MidiBufferNum::SingleEditBufferSingleMode))
			bank = static_cast<uint8_t>(mqLib::MidiBufferNum::SingleEditBufferMultiMode);

	    if(bank == static_cast<uint8_t>(mqLib::MidiBufferNum::SingleEditBufferSingleMode) && prog == static_cast<uint8_t>(mqLib::MidiSoundLocation::EditBufferCurrentSingle))
	    {
			const auto nameChanged = m_singleEditBuffer.name != patch.name;
		    m_singleEditBuffer = patch;
			if (nameChanged)
				onPatchNameChanged(0);

			if(!isMultiMode())
			{
				applyPatchParameters(_params, 0);

				if(m_xphorm)
					m_xphorm->onSoundReceived(0);
			}
	    }
	    else if(bank == static_cast<uint8_t>(mqLib::MidiBufferNum::SingleEditBufferMultiMode))
	    {
			// the location is the part, a dump that names one we do not have is ignored
			if(prog >= m_singleEditBuffers.size())
				return;

			// a multi instrument served by a drum map answers its sound edit buffer request
			// with spurious data (Q MIDI spec 2.1.4) - a blank name identifies such a slot
			// (the sequencer's drum track claims its instrument without any reference in
			// the multi data). Show the drum map edit buffer name instead of storing the
			// spurious patch, but keep the request chain below going.
			bool isDrumSlot = prog < m_isDrumSlot.size() && m_isDrumSlot[prog];

			if(m_model == mqLib::DeviceModel::Q && isMultiMode() && prog < m_isDrumSlot.size())
			{
				auto isBlank = true;
				for (const char c : patch.name)
				{
					if(c > ' ')
					{
						isBlank = false;
						break;
					}
				}

				if(isBlank && !isDrumSlot)
				{
					// newly claimed by a drum map - its sound edit buffer dump is spurious/blank
					m_isDrumSlot[prog] = true;
					isDrumSlot = true;
				}
				else if(!isBlank && isDrumSlot)
				{
					// a real, named sound was loaded into a former drum slot: the instrument is no
					// longer served by the drum map, so drop the flag and show the sound's own name
					m_isDrumSlot[prog] = false;
					isDrumSlot = false;
				}
			}

			if(isDrumSlot)
			{
				if(!m_drumEditBufferName.empty() && m_singleEditBuffers[prog].name != m_drumEditBufferName)
				{
					m_singleEditBuffers[prog].name = m_drumEditBufferName;
					onPatchNameChanged(prog);
				}
			}
			else
			{
				const auto nameChanged = m_singleEditBuffers[prog].name != patch.name;

				m_singleEditBuffers[prog] = patch;

				if (nameChanged)
					onPatchNameChanged(prog);

				if (isMultiMode())
				{
					applyPatchParameters(_params, prog);

					if(m_xphorm)
						m_xphorm->onSoundReceived(prog);
				}
			}

			// if we switched to multi, all singles have to be requested. However, we cannot send all requests at once (device will miss some)
			// so we chain them one after the other
			if(prog + 1 < m_singleEditBuffers.size())
			{
				requestSingle(mqLib::MidiBufferNum::SingleEditBufferMultiMode, mqLib::MidiSoundLocation::EditBufferFirstMultiSingle, prog + 1);
			}
			else if(m_model == mqLib::DeviceModel::Q)
			{
				// chain complete - if any slot is served by a drum map, fetch its name now.
				// Requested only after the chain so the firmware has finished loading the
				// multi's edit buffers (an early request disrupts that load).
				bool anyDrumSlot = false;
				for (const auto d : m_isDrumSlot)
					anyDrumSlot |= d;

				if(anyDrumSlot)
				{
					std::map<pluginLib::MidiDataType, uint8_t> params;
					// the edit buffer of the current drum map, BUFN 10h would make the Q dump all of its drum maps
					params[pluginLib::MidiDataType::Bank] = static_cast<uint8_t>(mqLib::MidiBufferNum::DrumEditBuffer);
					params[pluginLib::MidiDataType::Program] = 0;
					sendSysEx(RequestDrum, params);
				}
			}
	    }
	}

	void Controller::parseMulti(const pluginLib::SysEx& _msg, const pluginLib::MidiPacket::Data& _data,	const pluginLib::MidiPacket::ParamValues& _params)
	{
		Patch patch;
		patch.data = _msg;
		patch.name = getSingleName(_params);

		const auto bank = _data.at(pluginLib::MidiDataType::Bank);
	//	const auto prog = _data.at(pluginLib::MidiDataType::Program);

		if(bank == static_cast<uint8_t>(mqLib::MidiBufferNum::MultiEditBuffer))
		{
			m_multiEditBuffer = patch;
			applyPatchParameters(_params, 0);
		}

		// Q: a multi instrument can be served by a drum map instead of a sound - referenced
		// explicitly (sound banks D/E) or claimed by the sequencer's drum track. Such an
		// instrument answers its sound edit buffer request with spurious data (Q MIDI spec
		// 2.1.4), so its part name has to come from the drum map edit buffer instead.
		// Only mark the explicit references here - the drum map edit buffer is requested
		// once the singles chain has completed (see parseSingle): a drum map request while
		// the firmware is still loading the multi's edit buffers disrupts that load.
		if(m_model == mqLib::DeviceModel::Q)
		{
			m_drumEditBufferName.clear();

			for(uint8_t i=0; i<static_cast<uint8_t>(m_isDrumSlot.size()); ++i)
			{
				m_isDrumSlot[i] = false;

				char paramName[24];
				sprintf(paramName, "MI%uSoundBank", i);
				const auto bankIdx = getParameterIndexByName(paramName);

				if(bankIdx == pluginLib::Controller::InvalidParameterIndex)
					continue;

				const auto itBank = _params.find(std::make_pair(pluginLib::MidiPacket::AnyPart, bankIdx));

				// sound banks 0-3 = A/B/C/X, 4/5 = drum map banks D/E
				if(itBank != _params.end() && itBank->second >= 4)
					m_isDrumSlot[i] = true;
			}
		}
	}

	bool Controller::parseSysexMessage(const pluginLib::SysEx& _msg, synthLib::MidiEventSource _source)
	{
	    if(_msg.size() >= 5)
	    {
	        const auto cmd = static_cast<mqLib::SysexCommand>(_msg[4]);
	        switch (cmd)
	        {
			case mqLib::SysexCommand::DrumDump:
				// basic drum map support: extract the name (DDAT bytes 368..383, i.e. 375..390
				// in the dump) and show it on every part served by a drum map. The dump is
				// not parsed any further.
				if(m_model == mqLib::DeviceModel::Q && _msg.size() == 393)
				{
					std::string name;
					for(size_t i=0; i<16; ++i)
					{
						const auto c = _msg[7 + 368 + i];
						name += c >= 32 && c < 128 ? static_cast<char>(c) : ' ';
					}

					m_drumEditBufferName = name;

					for(uint8_t i=0; i<static_cast<uint8_t>(m_isDrumSlot.size()); ++i)
					{
						if(!m_isDrumSlot[i] || m_singleEditBuffers[i].name == name)
							continue;
						m_singleEditBuffers[i].name = name;
						onPatchNameChanged(i);
					}
					return true;
				}
				break;
	        default:
	            break;
	        }
	    }

		LOG("Got sysex of size " << _msg.size());

		std::string name;
	    pluginLib::MidiPacket::Data data;
	    pluginLib::MidiPacket::ParamValues parameterValues;

	    if(!pluginLib::Controller::parseMidiPacket(name,  data, parameterValues, _msg))
		    return false;

		if(name == midiPacketName(SingleDump))
	    {
		    parseSingle(_msg, data, parameterValues);
	    }
	    else if (name == midiPacketName(MultiDump))
	    {
		    parseMulti(_msg, data, parameterValues);
	    }
	    else if(name == midiPacketName(GlobalDump))
	    {
		    const auto lastPlayMode = isMultiMode();
		    memcpy(m_globalData.data(), &_msg[5], sizeof(m_globalData));
		    const auto newPlayMode = isMultiMode();
		    m_multiMode = newPlayMode;

			// The plugin always derives MIDI clock from the host tempo (synthLib::MidiClock), but the
			// Q only follows it when its global Clock parameter is in an Auto mode - in Internal it
			// ignores the clock and runs on its own Tempo, so the host transport starts and stops the
			// arpeggiator and step sequencer but the tempo never matches. The microQ gets Auto from
			// State's init globals; the Q is excluded there because writing its whole global data
			// triggers a flash write (see mqstate.cpp). A single parameter change is cheap by
			// comparison, and it is skipped entirely once the device already stores an Auto mode.
			if(m_model == mqLib::DeviceModel::Q)
			{
				const auto clock = static_cast<mqLib::ClockMode>(getGlobalParam(mqLib::GlobalParameter::Clock));

				if(clock != mqLib::ClockMode::Auto && clock != mqLib::ClockMode::AutoThru)
					sendGlobalParameterChange(mqLib::GlobalParameter::Clock, static_cast<uint8_t>(mqLib::ClockMode::Auto));
			}

		    if(lastPlayMode != newPlayMode)
			    onPlayModeChanged(newPlayMode);
		    else
			    requestAllPatches();
	    }
	    else if(name == midiPacketName(ModeDump))
	    {
		    const auto lastPlayMode = isMultiMode();
		    m_modeData.front() = _msg[mqLib::IdxModeParamFirst];
		    const auto newPlayMode = isMultiMode();
		    m_multiMode = newPlayMode;

		    // note: unlike a global dump, a mode dump carries no patch-related data, so there
		    // is no need to request anything if the play mode didn't change
		    if(lastPlayMode != newPlayMode)
			    onPlayModeChanged(newPlayMode);
	    }
	    else if(name == midiPacketName(PatternDump))
	    {
		    // pattern edit buffer of the current sound - mirror into the editor's pattern parameters
		    applyPatchParameters(parameterValues, 0);
	    }
	    else if(name == midiPacketName(SingleParameterChange))
	    {
		    applySingleParameterChange(data, _source);
	    }
	    else if(name == midiPacketName(GlobalParameterChange))
	    {
		    const auto index = (static_cast<uint32_t>(data[pluginLib::MidiDataType::Page]) << 7) + static_cast<uint32_t>(data[pluginLib::MidiDataType::ParameterIndex]);
		    const auto value = data[pluginLib::MidiDataType::ParameterValue];

		    if(index < m_globalData.size() && m_globalData[index] != value)
		    {
			    LOG("Global parameter " << index << " changed to value " << static_cast<int>(value));
			    m_globalData[index] = value;
			    m_multiMode = isMultiMode();

			    if (index == globalParameterIndex(mqLib::GlobalParameter::SingleMultiMode))
				    requestAllPatches();
		    }
	    }
	    else
	    {
		    LOG("Received unknown sysex of size " << _msg.size());
		    return false;
	    }
	    return true;
	}

	bool Controller::parseMidiPacket(MidiPacketType _type, pluginLib::MidiPacket::Data& _data, pluginLib::MidiPacket::AnyPartParamValues& _params, const pluginLib::SysEx& _sysex) const
	{
		const auto* p = getMidiPacket(g_midiPacketNames[_type]);
		// some packets are model-specific and may be absent (e.g. the Q has no separate "singledump_Q":
		// its native "singledump" already is the 384-byte Q format) - treat a missing packet as "no match"
		if(!p)
			return false;
		return pluginLib::Controller::parseMidiPacket(*p, _data, _params, _sysex);
	}

	bool Controller::sendSysEx(MidiPacketType _type) const
	{
	    std::map<pluginLib::MidiDataType, uint8_t> params;
	    return sendSysEx(_type, params);
	}

	bool Controller::sendSysEx(const MidiPacketType _type, std::map<pluginLib::MidiDataType, uint8_t>& _params) const
	{
	    _params.insert(std::make_pair(pluginLib::MidiDataType::DeviceId, m_deviceId));
	    return pluginLib::Controller::sendSysEx(midiPacketName(_type), _params);
	}

	bool Controller::isMultiMode() const
	{
		// the Q reports its play mode in the Mode dump; the global data "Mode" entry is only
		// the stored setting, changing it does not switch the device. The mode byte packs
		// 000iiiim (i = selected instrument, m = single/multi), only bit 0 is the mode.
		if (m_model == mqLib::DeviceModel::Q)
			return (m_modeData.front() & 1) != 0;

	    return m_globalData[globalParameterIndex(mqLib::GlobalParameter::SingleMultiMode)] != 0;
	}

	void Controller::setPlayMode(const bool _multiMode)
	{
		const uint8_t playMode = _multiMode ? 1 : 0;

		if (m_model == mqLib::DeviceModel::Q)
		{
			if (isMultiMode() == _multiMode)
				return;

			// Switch the mode bit but keep the instrument selection (bits 1-4), and update the
			// mirror before sending, the same as the microQ branch below and the XT do. Anything
			// that asks isMultiMode() right after this - requestAllPatches() at the end of a bulk
			// transfer above all - then asks for the buffers of the mode being switched to.
			m_modeData.front() = static_cast<uint8_t>((m_modeData.front() & ~1) | playMode);
			m_multiMode = isMultiMode();

			sendModeDump(m_modeData.front());

			// the answer corrects the mirror if the device disagrees; when it confirms, the
			// receive path sees no change and stays quiet, so this costs no second read-back
			sendSysEx(RequestMode);

			onPlayModeChanged(_multiMode);
			return;
		}

		if(m_globalData[globalParameterIndex(mqLib::GlobalParameter::SingleMultiMode)] == playMode)
			return;

		sendGlobalParameterChange(mqLib::GlobalParameter::SingleMultiMode, playMode);

		onPlayModeChanged(_multiMode);
	}

	bool Controller::sendModeDump(const uint8_t _modeData) const
	{
		synthLib::SysexBuffer sysex;
		std::map<pluginLib::MidiDataType, uint8_t> data;
		data.insert({pluginLib::MidiDataType::DeviceId, m_deviceId});

		if(!createMidiDataFromPacket(sysex, midiPacketName(ModeDump), data, 0))
			return false;

		sysex[mqLib::IdxModeParamFirst] = _modeData;

		// the mode byte was patched in after packet creation, recompute the checksum
		if (const auto* p = getMidiPacket(midiPacketName(ModeDump)))
			p->updateChecksums(sysex);

		pluginLib::Controller::sendSysEx(sysex);
		return true;
	}

	synthLib::SysexBuffer Controller::createSingleDump(const mqLib::MidiBufferNum _buffer, const mqLib::MidiSoundLocation _location, const uint8_t _locationOffset, const uint8_t _part) const
	{
		pluginLib::MidiPacket::Data data;

		data.insert(std::make_pair(pluginLib::MidiDataType::DeviceId, m_deviceId));
		data.insert(std::make_pair(pluginLib::MidiDataType::Bank, static_cast<uint8_t>(_buffer)));
		data.insert(std::make_pair(pluginLib::MidiDataType::Program, static_cast<uint8_t>(_location) + _locationOffset));

		synthLib::SysexBuffer dst;

		if (!createMidiDataFromPacket(dst, midiPacketName(SingleDump), data, _part))
			return {};

		return dst;
	}

	synthLib::SysexBuffer Controller::createSingleDump(mqLib::MidiBufferNum _buffer, mqLib::MidiSoundLocation _location, const uint8_t _locationOffset, const pluginLib::MidiPacket::AnyPartParamValues& _values) const
	{
		pluginLib::MidiPacket::Data data;

		data.insert(std::make_pair(pluginLib::MidiDataType::DeviceId, m_deviceId));
		data.insert(std::make_pair(pluginLib::MidiDataType::Bank, static_cast<uint8_t>(_buffer)));
		data.insert(std::make_pair(pluginLib::MidiDataType::Program, static_cast<uint8_t>(_location) + _locationOffset));

		synthLib::SysexBuffer dst;

		if (!createMidiDataFromPacket(dst, midiPacketName(SingleDump), data, _values))
			return {};

		return dst;
	}

	bool Controller::parseSingle(pluginLib::MidiPacket::Data& _data, pluginLib::MidiPacket::AnyPartParamValues& _paramValues, const synthLib::SysexBuffer& _sysex) const
	{
		if(parseMidiPacket(SingleDump, _data, _paramValues, _sysex))
			return true;
		return parseMidiPacket(SingleDumpQ, _data, _paramValues, _sysex);
	}

	const std::string& Controller::getPatchName(const uint8_t _part) const
	{
		if (isMultiMode() && _part < m_singleEditBuffers.size())
			return m_singleEditBuffers[_part].name;
		if (!isMultiMode() && _part == 0)
			return m_singleEditBuffer.name;

		static std::string empty;
		return empty;
	}

	void Controller::sendParameterChange(const pluginLib::Parameter& _parameter, const pluginLib::ParamValue _value, pluginLib::Parameter::Origin _origin)
	{
		const auto &desc = _parameter.getDescription();

		std::map<pluginLib::MidiDataType, uint8_t> data;

		if (isPatternPage(desc.page))
		{
			// Q step sequencer pattern. The OS ignores PATP single-parameter changes,
			// so send the whole pattern to the pattern edit buffer of the current
			// sound instead, built from the editor's pattern parameters - the same
			// approach as the filter type single dump.
			const auto sysex = createPatternDump(_parameter.getPart());
			if (!sysex.empty())
				pluginLib::Controller::sendSysEx(sysex);
			return;
		}

		if (desc.page >= 100)
		{
			uint8_t v;

			if (!combineParameterChange(v, g_midiPacketNames[MultiDump], _parameter, _value))
				return;

			const auto& dump = mqLib::State::Dumps[static_cast<int>(mqLib::State::DumpType::Multi)];

			uint32_t idx = desc.index;

			if(desc.page > 100)
				idx += (static_cast<uint32_t>(mqLib::MultiParameter::Inst1) - static_cast<uint32_t>(mqLib::MultiParameter::Inst0)) * (desc.page - 101);

			data.insert(std::make_pair(pluginLib::MidiDataType::Part, _parameter.getPart()));
			data.insert(std::make_pair(pluginLib::MidiDataType::Page, idx >> 7));
			data.insert(std::make_pair(pluginLib::MidiDataType::ParameterIndex, idx & 0x7f));
			data.insert(std::make_pair(pluginLib::MidiDataType::ParameterValue, v));

			sendSysEx(MultiParameterChange, data);
			return;
		}

		uint8_t v;
		if (!combineParameterChange(v, g_midiPacketNames[SingleDump], _parameter, _value))
			return;

		if (m_xphorm && desc.page == 0 && desc.index == mqLib::q::g_xphormMode)
			m_xphorm->onModeChanged(_parameter.getPart(), v);

		data.insert(std::make_pair(pluginLib::MidiDataType::Part, _parameter.getPart()));
		data.insert(std::make_pair(pluginLib::MidiDataType::Page, desc.page));
		data.insert(std::make_pair(pluginLib::MidiDataType::ParameterIndex, desc.index));
		data.insert(std::make_pair(pluginLib::MidiDataType::ParameterValue, v));

		sendSysEx(SingleParameterChange, data);
	}

	bool Controller::sendGlobalParameterChange(mqLib::GlobalParameter _param, uint8_t _value)
	{
		const auto index = globalParameterIndex(_param);

		if(m_globalData[index] == _value)
			return true;

	    std::map<pluginLib::MidiDataType, uint8_t> data;

	    data.insert(std::make_pair(pluginLib::MidiDataType::Page, index >> 7 ));
	    data.insert(std::make_pair(pluginLib::MidiDataType::ParameterIndex, index & 0x7f ));
	    data.insert(std::make_pair(pluginLib::MidiDataType::ParameterValue, _value));

	    m_globalData[index] = _value;
	    m_multiMode = isMultiMode();

	    return sendSysEx(GlobalParameterChange, data);
	}

	void Controller::storeSingle(synthLib::SysexBuffer _single, const uint8_t _bank, const uint8_t _number) const
	{
		if (_single.size() <= wLib::IdxLocation)
			return;

		// OS 3.02 stores only what is addressed with the bank numbers that the MIDI spec calls deprecated
		_single[wLib::IdxDeviceId] = m_deviceId;
		_single[wLib::IdxBuffer] = _bank;
		_single[wLib::IdxLocation] = _number;
		mqLib::State::updateChecksum(_single);

		pluginLib::Controller::sendSysEx(_single);
	}

	void Controller::requestProgram(const uint8_t _bank, const uint8_t _number) const
	{
		// the Q answers only the bank numbers that the MIDI spec calls deprecated, see storeSingle
		requestSingle(static_cast<mqLib::MidiBufferNum>(_bank), static_cast<mqLib::MidiSoundLocation>(0), _number);
	}

	void Controller::sendSingleParameterValue(const uint8_t _part, const uint32_t _index, const uint8_t _value) const
	{
		std::map<pluginLib::MidiDataType, uint8_t> data;

		data.insert(std::make_pair(pluginLib::MidiDataType::Part, _part));
		data.insert(std::make_pair(pluginLib::MidiDataType::Page, static_cast<uint8_t>(_index >> 7)));
		data.insert(std::make_pair(pluginLib::MidiDataType::ParameterIndex, static_cast<uint8_t>(_index & 0x7f)));
		data.insert(std::make_pair(pluginLib::MidiDataType::ParameterValue, _value));

		sendSysEx(SingleParameterChange, data);
	}

	void Controller::requestSingle(mqLib::MidiBufferNum _buf, mqLib::MidiSoundLocation _location, uint8_t _locationOffset/* = 0*/) const
	{
		std::map<pluginLib::MidiDataType, uint8_t> params;
	    params[pluginLib::MidiDataType::Bank] = static_cast<uint8_t>(_buf);
	    params[pluginLib::MidiDataType::Program] = static_cast<uint8_t>(_location) + _locationOffset;
	    sendSysEx(RequestSingle, params);
	}

	void Controller::requestMulti(mqLib::MidiBufferNum _buf, mqLib::MidiSoundLocation _location, uint8_t _locationOffset) const
	{
		std::map<pluginLib::MidiDataType, uint8_t> params;
		params[pluginLib::MidiDataType::Bank] = static_cast<uint8_t>(_buf);
		params[pluginLib::MidiDataType::Program] = static_cast<uint8_t>(_location) + _locationOffset;
		sendSysEx(RequestMulti, params);
	}

	uint8_t Controller::getGlobalParam(mqLib::GlobalParameter _type) const
	{
	    return m_globalData[globalParameterIndex(_type)];
	}

	uint32_t Controller::globalParameterIndex(mqLib::GlobalParameter _p) const
	{
		return mqLib::getGlobalParameterIndex(_p, m_model == mqLib::DeviceModel::Q);
	}

	bool Controller::isDerivedParameter(pluginLib::Parameter& _derived, pluginLib::Parameter& _base) const
	{
		if(_derived.getDescription().page >= 100)
			return false;

		return isDerivedParameterInPacket(g_midiPacketNames[SingleDump], _derived, _base);
	}

	synthLib::SysexBuffer Controller::createPatternDump(const uint8_t _part) const
	{
		pluginLib::MidiPacket::Data data;

		data.insert(std::make_pair(pluginLib::MidiDataType::DeviceId, m_deviceId));
		data.insert(std::make_pair(pluginLib::MidiDataType::Bank, 0x20));
		data.insert(std::make_pair(pluginLib::MidiDataType::Program, 0));

		synthLib::SysexBuffer dst;

		if (!createMidiDataFromPacket(dst, midiPacketName(PatternDump), data, _part))
			return {};

		return dst;
	}

	bool Controller::sendPattern(const synthLib::SysexBuffer& _sysex, const uint8_t _part)
	{
		if (_sysex.size() < 10 || _sysex[4] != 0x13)
			return false;

		auto sysex = _sysex;

		// address the pattern edit buffer of the sound (layer/multi instrument = part)
		sysex[3] = m_deviceId;
		sysex[5] = 0x20;
		sysex[6] = _part;

		uint8_t& checksum = sysex[sysex.size() - 2];
		checksum = 0;
		for (size_t i = wLib::IdxCommand; i < sysex.size() - 2; ++i)
			checksum += sysex[i];
		checksum &= 0x7f;

		// mirror into the editor's pattern parameters, the device does not echo dumps
		std::string name;
		pluginLib::MidiPacket::Data data;
		pluginLib::MidiPacket::ParamValues paramValues;
		if (pluginLib::Controller::parseMidiPacket(name, data, paramValues, sysex) && name == midiPacketName(PatternDump))
			applyPatchParameters(paramValues, _part);

		pluginLib::Controller::sendSysEx(sysex);
		return true;
	}

	std::vector<pluginLib::Parameter*> Controller::getPatternParameters(const uint8_t _part) const
	{
		std::vector<pluginLib::Parameter*> result;

		const auto& descriptions = getParameterDescriptions().getDescriptions();
		for (uint32_t i = 0; i < descriptions.size(); ++i)
		{
			if (!isPatternPage(descriptions[i].page))
				continue;
			if (auto* param = getParameter(i, _part))
				result.push_back(param);
		}
		return result;
	}

	void Controller::initPattern(const uint8_t _part)
	{
		// Reset every step sequencer (page 200) parameter of this part to its default. We use
		// setValueFromSynth so the change updates the editor and host but is NOT echoed back to
		// the device per parameter - the Q has no single-step parameter change, so each echo
		// would send a whole 545-byte pattern dump and initializing would flood the device with
		// >100 of them. Instead we send one dump built from the reset values afterwards.
		for (auto* param : getPatternParameters(_part))
			param->setValueFromSynth(param->getDefault(), pluginLib::Parameter::Origin::Ui);

		const auto sysex = createPatternDump(_part);
		if (!sysex.empty())
			pluginLib::Controller::sendSysEx(sysex);
	}

	void Controller::requestAllPatches() const
	{
		if (isMultiMode())
		{
			requestMulti(mqLib::MidiBufferNum::MultiEditBuffer, mqLib::MidiSoundLocation::EditBufferFirstMultiSingle);

			// the other singles 1-15 are requested one after the other after a single has been received
			requestSingle(mqLib::MidiBufferNum::SingleEditBufferMultiMode, mqLib::MidiSoundLocation::EditBufferFirstMultiSingle, 0);
		}
		else
		{
			requestSingle(mqLib::MidiBufferNum::SingleEditBufferSingleMode, mqLib::MidiSoundLocation::EditBufferCurrentSingle);
		}

		// sync the step sequencer page with the device's pattern edit buffer (Q only)
		if (m_model == mqLib::DeviceModel::Q)
		{
			std::map<pluginLib::MidiDataType, uint8_t> data;
			data.insert({pluginLib::MidiDataType::Bank, 0x20});
			data.insert({pluginLib::MidiDataType::Program, 0});
			sendSysEx(RequestPattern, data);
		}
	}
}
