#include "mqstate.h"

#include <algorithm>
#include <cassert>
#include <cstring>

#include "mqmiditypes.h"
#include "microq.h"
#include "mqhardware.h"

#include "synthLib/midiToSysex.h"
#include "synthLib/midiBufferParser.h"
#include "dsp56kBase/logging.h"

namespace mqLib
{
	static_assert(std::size(State::Dumps) == static_cast<uint32_t>(State::DumpType::Count), "data definition missing");

	State::State(MicroQ& _mq) : m_mq(_mq)
	{
		// All sysex this state machine sends/accepts must carry the device's model id.
		// The Q is 0x0f, the microQ 0x10 - using the microQ id for the Q meant the Q
		// firmware ignored our requests (e.g. createInitState's global request), so it
		// never replied and boot-time state init hung.
		m_machineId = (_mq.getHardware()->getModel() == DeviceModel::Q) ? IdQ : IdMicroQ;
	}

	bool State::loadState(const SysEx& _sysex)
	{
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, _sysex);

		if(messages.empty())
			return false;

		Responses nop;

		for (const auto& message : messages)
			receive(nop, message, Origin::External);

		// if device receives a multi, it switches to multi mode. Switch back to single mode if single mode was requested
		if(!isMultiMode())
		{
			if(m_machineId == IdQ)
				sendModeDump(m_mode[IdxModeParamFirst]);
			else
				sendGlobalParameter(GlobalParameter::SingleMultiMode, 0);
		}

		// a restored global dump of an older version carries the Q's controller settings Off
		enableControllers();

		return true;
	}

	bool State::isMultiMode() const
	{
		if(m_machineId == IdQ)
			return (m_mode[IdxModeParamFirst] & 1) != 0;

		return getGlobalParameter(GlobalParameter::SingleMultiMode) != 0;
	}

	bool State::receive(Responses& _responses, const synthLib::SMidiEvent& _data, Origin _sender)
	{
		if(!_data.sysex.empty())
		{
			return receive(_responses, _data.sysex, _sender);
		}

		if (_sender == Origin::Device)
			LOG("Recv: " << HEXN(_data.a, 2) << ' ' << HEXN(_data.b, 2) << ' ' << HEXN(_data.c, 2));

		switch(_data.a & 0xf0)
		{
		case synthLib::M_CONTROLCHANGE:
			switch(_data.b)
			{
			case synthLib::MC_BANKSELECTMSB:
				m_lastBankSelectMSB = _data;
				break;
			case synthLib::MC_BANKSELECTLSB:
				m_lastBankSelectLSB = _data;
				break;
			default:
				return false;
			}
			break;
		case synthLib::M_PROGRAMCHANGE:
			switch(static_cast<BankSelectLSB>(m_lastBankSelectLSB.c))
			{
			case BankSelectLSB::BsDeprecatedSingleBankA:
			case BankSelectLSB::BsDeprecatedSingleBankB:
			case BankSelectLSB::BsDeprecatedSingleBankC:
			case BankSelectLSB::BsSingleBankA:
			case BankSelectLSB::BsSingleBankB:
			case BankSelectLSB::BsSingleBankC:
				if(!isMultiMode())
					requestSingle(MidiBufferNum::SingleEditBufferSingleMode, MidiSoundLocation::EditBufferCurrentSingle);
				break;
			case BankSelectLSB::BsMultiBank:
				if(isMultiMode())
					requestMulti(MidiBufferNum::MultiEditBuffer, 0);
				break;
			default:
				return false;
			}
			break;
		default:
			return false;
		}
		return false;
	}

	bool State::receive(Responses& _responses, const SysEx& _data, Origin _sender)
	{
		const auto cmd = getCommand(_data);

		if(cmd == SysexCommand::Invalid)
			return false;

		m_sender = _sender;
		m_isEditBuffer = false;

		switch (cmd)
		{
		case SysexCommand::SingleRequest:			return getDump(DumpType::Single, _responses, _data);
		case SysexCommand::MultiRequest:			return getDump(DumpType::Multi,_responses, _data);
		case SysexCommand::DrumRequest:				return getDump(DumpType::Drum, _responses, _data);
		case SysexCommand::GlobalRequest:			return getDump(DumpType::Global, _responses, _data);
		case SysexCommand::ModeRequest:				return getDump(DumpType::Mode, _responses, _data);

		case SysexCommand::PatternDump:				return parsePattern(_data);
		case SysexCommand::SingleDump:				return parseDump(DumpType::Single, _data);
		case SysexCommand::MultiDump:				return parseDump(DumpType::Multi, _data);
		case SysexCommand::DrumDump:				return parseDump(DumpType::Drum, _data);
		case SysexCommand::GlobalDump:				return parseDump(DumpType::Global, _data);
		case SysexCommand::ModeDump:				return parseDump(DumpType::Mode, _data);

		case SysexCommand::SingleParameterChange:	return modifyDump(DumpType::Single, _data);
		case SysexCommand::MultiParameterChange:	return modifyDump(DumpType::Multi, _data);
		case SysexCommand::DrumParameterChange:		return modifyDump(DumpType::Drum, _data);
		case SysexCommand::GlobalParameterChange:	return modifyDump(DumpType::Global, _data);
		case SysexCommand::ModeParameterChange:		return modifyDump(DumpType::Mode, _data);

		case SysexCommand::SingleParameterRequest:	return requestDumpParameter(DumpType::Single, _responses, _data);
		case SysexCommand::MultiParameterRequest:	return requestDumpParameter(DumpType::Multi, _responses, _data);
		case SysexCommand::DrumParameterRequest:	return requestDumpParameter(DumpType::Drum, _responses, _data);
		case SysexCommand::GlobalParameterRequest:	return requestDumpParameter(DumpType::Global, _responses, _data);
		case SysexCommand::ModeParameterRequest:	return requestDumpParameter(DumpType::Mode, _responses, _data);

		default:
			return false;
		}
	}

	void State::createInitState()
	{
		// request global settings and wait for them. Once they are valid, send init state
		// The Q keeps its play mode in the dedicated Mode dump (like the XT), the microQ
		// stores it in the global data instead and does not answer a ModeRequest.
		const auto isQ = m_machineId == IdQ;

		if(isQ)
		{
			// The Q signals "boot completed" via Port F long before its firmware has actually
			// finished booting. Requests that are serviced while it still boots can derail its
			// late play mode initialization - the device then randomly comes up in Multi mode.
			// Wait until the boot screens have given way to the main screen before talking to
			// the device. Capped so that an unexpected screen (e.g. another OS revision with a
			// different layout) cannot hang the boot forever.
			std::array<char, 40> lcd{};
			std::vector<uint8_t> bootMidi;

			for(uint32_t i = 0; i < 300000; ++i)
			{
				m_mq.process(8);
				bootMidi.clear();
				m_mq.receiveMidi(bootMidi);	// drain, nothing was requested yet

				if((i & 0x3ff) == 0)
				{
					m_mq.readLCD(lcd);
					if(memcmp(lcd.data(), "Inst:", 5) == 0)
						break;
				}
			}
		}

		requestGlobal();

		synthLib::MidiBufferParser parser(synthLib::MidiEventSource::Device);
		Responses unused;
		std::vector<uint8_t> midi;
		std::vector<synthLib::SMidiEvent> events;

		// The Q boots noticeably slower than the microQ (three DSPs) and isn't ready to
		// service MIDI yet when this runs - it is reached right after the early Port F
		// "boot completed" signal. Requests sent while it boots are usually only *deferred*,
		// not lost: the device queues them and answers every single one once it is ready.
		// Therefore re-issue the requests only as a rare fallback - each redundant request
		// yields another (stale) answer that arrives seconds later and would trigger patch
		// request bursts in the controller. The microQ replies on the first request and
		// never reaches a re-send.
		uint32_t iter = 0;

		// give up waiting for the mode dump eventually so a firmware that does not answer
		// the request cannot hang the boot forever, the global dump remains mandatory
		constexpr uint32_t maxModeWaitIterations = 50000;

		auto waitingForMode = [&]
		{
			return isQ && !isValid(m_mode) && iter < maxModeWaitIterations;
		};

		// The Q answers the global request right away, and no input reaches it while it sends a dump
		// (hwLib::SciMidi). A mode request sent along with the global request was cut in two by that and the Q
		// dropped it in one boot out of ten, which then waited for the mode dump until the limit above. Ask for
		// the mode once the global dump is in, and never ask for both at once.
		bool modeRequested = false;

		while(!isValid(m_global) || waitingForMode())
		{
			m_mq.process(8);
			midi.clear();
			m_mq.receiveMidi(midi);
			parser.write(midi);

			events.clear();
			parser.getEvents(events);

			for (const auto & event : events)
			{
				if(!event.sysex.empty())
				{
					if(!receive(unused, event.sysex, Origin::Device))
						assert(false);
				}
			}

			if(isQ && !modeRequested && isValid(m_global))
			{
				requestMode();
				modeRequested = true;
			}

			if((++iter % 50000) == 0)
			{
				if(!isValid(m_global))
					requestGlobal();
				else if(isQ && !isValid(m_mode))
					requestMode();
			}
		}

		// The device answers every one of the re-issued requests above once it is ready to
		// service MIDI. Drain those stale answers here so they update the mirror but never
		// reach the plugin - each global/mode dump arriving at the controller would trigger
		// another requestAllPatches and flood the device with requests. Only sysex counts as
		// activity, the device may emit realtime MIDI (clock etc.) continuously.
		for(uint32_t quiet = 0, total = 0; quiet < 2000 && total < 100000; ++total)
		{
			m_mq.process(8);
			midi.clear();
			m_mq.receiveMidi(midi);
			parser.write(midi);

			events.clear();
			parser.getEvents(events);

			++quiet;

			for (const auto & event : events)
			{
				if(!event.sysex.empty())
				{
					receive(unused, event.sysex, Origin::Device);
					quiet = 0;
				}
			}
		}

		// The defaults below are written to the device - this is strictly microQ-only:
		// - the GlobalParameter indices target the microQ global layout, the Q's layout is
		//   entirely different (MIDI spec 2.4.5), so the values would end up at wrong offsets
		// - the Q persists received global data and stored multis to flash. The global dump
		//   and the default multi (addressed to the internal multi bank) each trigger a flash
		//   write, causing the notorious lengthy "Reorganizing Memory" cycles when the flash
		//   is full - and switching the device to Multi mode as a side effect, with the
		//   corrective mode switch getting lost while the device reorganizes.
		// The Q is initialized with requests only, apart from the controller settings below.
		if(isQ)
		{
			enableControllers();
			return;
		}

		auto setParam = [&](GlobalParameter _param, uint8_t _value)
		{
			setGlobalParameter(_param, _value);
		};

		setParam(GlobalParameter::InstrumentSelection, 0);		// Select first instrument
		setParam(GlobalParameter::MultiNumber, 0);				// First Multi

		setParam(GlobalParameter::InstrumentABankNumber, 0);	// First bank for all, singles 0-3
		setParam(GlobalParameter::InstrumentASingleNumber, 0);	//
		setParam(GlobalParameter::InstrumentBBankNumber, 0);	//
		setParam(GlobalParameter::InstrumentBSingleNumber, 1);	//
		setParam(GlobalParameter::InstrumentCBankNumber, 0);	//
		setParam(GlobalParameter::InstrumentCSingleNumber, 2);	//
		setParam(GlobalParameter::InstrumentDBankNumber, 0);	//
		setParam(GlobalParameter::InstrumentDSingleNumber, 3);	//

		setParam(GlobalParameter::Tuning, 64);					// 440 Hz
		setParam(GlobalParameter::Transpose, 64);				// +/- 0
		setParam(GlobalParameter::ControllerSend, 2);			// SysEx
		setParam(GlobalParameter::ControllerReceive, 1);		// On
		setParam(GlobalParameter::ArpSend, 0);					// Off
		setParam(GlobalParameter::Clock, 2);					// Auto
		setParam(GlobalParameter::MidiChannel, 0);				// omni
		setParam(GlobalParameter::SysExDeviceId, 0);			// 0
		setParam(GlobalParameter::LocalControl, 1);				// On
		setParam(GlobalParameter::ProgramChangeRx, 2);			// Number + Bank
		setParam(GlobalParameter::ProgramChangeTx, 2);			// Number + Bank
		setParam(GlobalParameter::SingleMultiMode, 0);			// Single mode

		receive(unused, convertTo(m_global), Origin::External);

		// send default multi
		std::vector<uint8_t> defaultMultiData;
		createSequencerMultiData(defaultMultiData);
		sendMulti(defaultMultiData);

		// switch to Single mode as the multi dump causes it to go to Multi mode
		sendGlobalParameter(GlobalParameter::SingleMultiMode, 0);
	}

	bool State::getState(std::vector<uint8_t>& _state, synthLib::StateType _type) const
	{
		SysEx sysexState;

		// mode first so that a state restore switches the play mode before any dumps are
		// loaded into the (mode-dependent) edit buffers. Skipped if never received (microQ).
		append(sysexState, m_mode);

		append(sysexState, m_global);

		// before the sounds that blend toward them
		appendXphormTargets(sysexState);

		const auto multiMode = isMultiMode();

		// A drum map that was loaded is part of what the user set up, so it has to survive a
		// project reload. append() skips it while it is still empty, so a session that never
		// touched a drum map saves exactly what it saved before.
		append(sysexState, m_currentDrumMap);

		append(sysexState, m_currentMulti);

		if(m_machineId == IdQ && !multiMode)
		{
			// the single-mode sound and the sounds of all sixteen multi instruments, addressed so that a restore
			// puts each back into its own cache without switching the Q to multi mode, see holdBackMultiData
			appendSingle(sysexState, m_currentInstrumentSingles[0], MidiBufferNum::SingleEditBufferSingleMode, 0);

			for(size_t i=0; i<m_currentMultiSingles.size(); ++i)
				appendSingle(sysexState, m_currentMultiSingles[i], MidiBufferNum::SingleEditBufferMultiMode, static_cast<uint8_t>(i));
		}
		else
		{
			for(size_t i=0; i<m_currentMultiSingles.size(); ++i)
			{
				const auto& s = (multiMode || i >= m_currentInstrumentSingles.size()) ? m_currentMultiSingles[i] : m_currentInstrumentSingles[i];
				appendSingle(sysexState, s);
			}
		}

//		for (const auto& s : m_currentDrumMapSingles)
//			append(sysexState, s);

		// Q step sequencer pattern, if one has been received/edited. Empty on the microQ.
		if(m_currentPattern.size() > wLib::IdxCommand && m_currentPattern.front() == 0xf0)
			sysexState.insert(sysexState.end(), m_currentPattern.begin(), m_currentPattern.end());

		_state.insert(_state.end(), sysexState.begin(), sysexState.end());
		return !_state.empty();
	}

	bool State::setState(const std::vector<uint8_t>& _state, synthLib::StateType _type)
	{
		SysEx sysexBuf(_state.begin(), _state.end());
		return loadState(sysexBuf);
	}

	bool State::appendSingle(SysEx& _dst, const SingleQ& _single) const
	{
		return appendSingle(_dst, _single, static_cast<MidiBufferNum>(_single[wLib::IdxBuffer]), _single[wLib::IdxLocation]);
	}

	bool State::appendSingle(SysEx& _dst, const SingleQ& _single, const MidiBufferNum _buf, const uint8_t _loc) const
	{
		if(!isValidSingle(_single))
			return false;

		const auto s = convertSingleTo(_single, _buf, _loc);
		_dst.insert(_dst.end(), s.begin(), s.end());
		return true;
	}

	SysEx State::convertSingleTo(const SingleQ& _single) const
	{
		// only the active model's wire size (392 microQ / 393 Q) out of the max-size buffer
		const auto sz = singleDumpSize();
		return SysEx(_single.begin(), _single.begin() + sz);
	}

	SysEx State::convertSingleTo(const SingleQ& _single, const MidiBufferNum _buf, const uint8_t _loc) const
	{
		auto s = convertSingleTo(_single);
		s[wLib::IdxBuffer] = static_cast<uint8_t>(_buf);
		s[wLib::IdxLocation] = _loc;
		updateChecksum(s);
		return s;
	}

	bool State::setSingleName(SysEx& _sysex, const std::string& _name)
	{
		if (getCommand(_sysex) != SysexCommand::SingleDump)
			return false;

		if (_sysex.size() == g_singleDumpSize)
		{
			for (size_t i=0; i<mq::g_singleNameLength; ++i)
				_sysex[i + mq::g_singleNameOffset] = i >= _name.size() ? ' ' : _name[i];
			return true;
		}
		if (_sysex.size() == std::tuple_size_v<SingleQ>)
		{
			for (size_t i=0; i<q::g_singleNameLength; ++i)
				_sysex[i + q::g_singleNameOffset] = i >= _name.size() ? ' ' : _name[i];
			return true;
		}
		return false;
	}

	bool State::setCategory(SysEx& _sysex, const std::string& _name)
	{
		if (getCommand(_sysex) != SysexCommand::SingleDump)
			return false;

		if (_sysex.size() == g_singleDumpSize)
		{
			for (size_t i=0; i<mq::g_categoryLength; ++i)
				_sysex[i + mq::g_categoryOffset] = i >= _name.size() ? ' ' : _name[i];
			return true;
		}
		if (_sysex.size() == std::tuple_size_v<SingleQ>)
		{
			for (size_t i=0; i<q::g_categoryLength; ++i)
				_sysex[i + q::g_categoryOffset] = i >= _name.size() ? ' ' : _name[i];
			return true;
		}
		return false;
	}

	bool State::parseSingleDump(const SysEx& _data)
	{
		// A Q single dump is 393 bytes, a microQ single 392. wLib::convertTo requires an exact size
		// match (and would reject the Q's 393), so validate against the active model's size and copy
		// into the max-size buffer.
		if(_data.size() != singleDumpSize())
		{
			// A foreign single (a microQ dump loaded into the Q). The Q reads it natively and it was
			// already forwarded to the device, but we cannot store it in our own single format. Invalidate
			// the cached single at the target buffer so the next dump request misses our cache and is
			// forwarded to the device, which then answers with the single it converted. Without this we
			// would reply to the request from a stale cache and the editor would not follow the loaded patch.
			//
			// Only react to the other model's valid single size, never to an otherwise malformed single dump.
			if(_data.size() == g_singleDumpSize || _data.size() == std::tuple_size_v<SingleQ>)
			{
				if(SingleQ* stale = getSingle(static_cast<MidiBufferNum>(_data[wLib::IdxBuffer]), _data[wLib::IdxLocation]))
					stale->front() = 0;	// isValidSingle() checks front() == 0xf0
			}

			return false;
		}

		const auto buf = static_cast<MidiBufferNum>(_data[wLib::IdxBuffer]);
		const auto loc = _data[wLib::IdxLocation];

		SingleQ* dst = getSingle(buf, loc);

		if(!dst)
			return false;

		SingleQ single{};	// max-size (393) buffer; holds a 392-byte microQ or 393-byte Q single
		std::copy(_data.begin(), _data.end(), single.begin());
		*dst = single;
		return true;
	}

	bool State::parsePattern(const SysEx& _data)
	{
		// Q step sequencer pattern (PATD). It has no fixed-size dump table entry and no per-parameter
		// mirror access - we only need to keep the current pattern so it is part of the saved state and
		// gets restored. Cache it, and forward it to the device when it comes from the host (a pattern
		// edit or a state restore); a device-originated dump (the reply to a request) is only cached, it
		// still reaches the host on its own (see Device::readMidiOut).
		m_currentPattern = _data;
		forwardToDevice(_data);
		return true;
	}

	bool State::parseMultiDump(const SysEx& _data)
	{
		Multi multi;

		if(!convertTo(multi, _data))
			return false;

		const auto buf = static_cast<MidiBufferNum>(_data[wLib::IdxBuffer]);
		const auto loc = _data[wLib::IdxLocation];

		auto* m = getMulti(buf, loc);
		if(!m)
			return false;
		*m = multi;
		return true;
	}

	bool State::parseDrumDump(const SysEx& _data)
	{
		DrumMap drum;

		if(!convertTo(drum, _data))
			return false;

		const auto buf = static_cast<MidiBufferNum>(_data[wLib::IdxBuffer]);
		const auto loc = _data[wLib::IdxLocation];

		auto* d = getDrumMap(buf, loc);
		if(!d)
			return false;
		*d = drum;
		return true;
	}

	bool State::parseGlobalDump(const SysEx& _data)
	{
		return convertTo(m_global, _data);
	}

	bool State::parseModeDump(const SysEx& _data)
	{
		// The Q keeps its play mode in the Mode dump (the microQ keeps it in the global data,
		// handled in modifyGlobal). On the Q the single-mode sound and multi instrument 0 share one
		// edit buffer (0x20 / location 0), and unlike the microQ the firmware does NOT swap them when
		// the play mode changes - the buffer just keeps whatever was written last, so the previous
		// mode's sound leaks into the new mode ("switching mode plays Multi Part 1"). We keep the
		// sounds in separate caches, so on a host-initiated mode flip restore the one for the new
		// mode by writing it back.
		const bool wasMulti = isMultiMode();

		if(!convertTo(m_mode, _data))
			return false;

		const bool flipped = m_machineId == IdQ && m_sender == Origin::External && isMultiMode() != wasMulti;

		// the sound goes into the shared edit buffer ahead of the mode dump, the buffer keeps it through the switch
		if(flipped)
		{
			const SingleQ& single = isMultiMode() ? m_currentMultiSingles[0] : m_currentInstrumentSingles[0];
			if(isValidSingle(single))
				sendSingle(convertSingleTo(single, MidiBufferNum::SingleEditBufferSingleMode, 0));
		}

		forwardToDevice(_data);

		// the multi and the sounds of its instruments need multi mode, they follow the mode dump
		if(flipped && isMultiMode())
			sendHeldBackMultiData();

		return true;
	}

	// The Q switches itself to multi mode when it receives multi data in single mode (Q MIDI spec 2.1.5)
	// and does not report it, so the editor keeps showing single mode while all parts play (BUG-10344).
	// In single mode, a multi dump, a multi parameter change or the sound of a multi instrument from
	// outside only updates our stored copy, which reaches the device when multi mode is switched on.
	bool State::holdBackMultiData() const
	{
		return m_machineId == IdQ && m_sender == Origin::External && !isMultiMode();
	}

	bool State::isMultiInstrumentSingle(const SysEx& _data) const
	{
		return _data.size() > wLib::IdxLocation
			&& _data[wLib::IdxBuffer] == static_cast<uint8_t>(MidiBufferNum::SingleEditBufferMultiMode)
			&& _data[wLib::IdxLocation] < m_currentMultiSingles.size();
	}

	void State::sendHeldBackMultiData()
	{
		if(!m_multiHeldBack)
			return;

		m_multiHeldBack = false;

		if(isValid(m_currentMulti))
		{
			auto multi = convertTo(m_currentMulti);
			multi[wLib::IdxBuffer] = static_cast<uint8_t>(MidiBufferNum::MultiEditBuffer);
			multi[wLib::IdxLocation] = 0;
			updateChecksum(multi);
			sendSysex(multi);
		}

		for(size_t i = 0; i < m_currentMultiSingles.size(); ++i)
		{
			if(isValidSingle(m_currentMultiSingles[i]))
				sendSingle(convertSingleTo(m_currentMultiSingles[i], MidiBufferNum::SingleEditBufferMultiMode, static_cast<uint8_t>(i)));
		}
	}

	bool State::modifySingle(const SysEx& _data)
	{
		auto* p = getSingleParameter(_data);
		if(!p)
			return false;
		*p = _data[IdxSingleParamValue];
		return true;
	}

	bool State::modifyMulti(const SysEx& _data)
	{
		auto* p = getMultiParameter(_data);
		if(!p)
			return false;

		*p = _data[IdxMultiParamValue];
		return true;
	}

	bool State::modifyDrum(const SysEx& _data)
	{
		auto* p = getDrumParameter(_data);
		if(!p)
			return false;

		*p = _data[IdxDrumParamValue];
		return true;
	}

	bool State::modifyGlobal(const SysEx& _data)
	{
		auto* p = getGlobalParameter(_data);
		if(!p)
			return false;

		if(*p == _data[IdxGlobalParamValue])
			return true;

		*p = _data[IdxGlobalParamValue];

		// The mQ shares one edit buffer between the single of single mode and the first single of a multi, and swaps its
		// content when the play mode changes. Forget the copy of the mode switched to, the next request for it asks the
		// device. A request sent from here instead was answered while the dumps that follow a play mode change arrived:
		// the device lost some of them, and its answer replaced the first single the editor had sent (BUG-10184)
		const auto param = (_data[IdxGlobalParamIndexH] << 7) | _data[IdxGlobalParamIndexL];

		if(param == static_cast<uint32_t>(GlobalParameter::SingleMultiMode))
		{
			auto& single = _data[IdxGlobalParamValue] ? m_currentMultiSingles[0] : m_currentInstrumentSingles[0];
			single[IdxSingleParamFirst] = 0;
		}

		return true;
	}

	bool State::modifyMode(const SysEx& _data)
	{
		auto* p = getModeParameter(_data);
		if(!p)
			return false;

		*p = _data[IdxModeParamValue];
		return true;
	}

	namespace
	{
		template<size_t Size>
		uint8_t* getParameter(std::array<uint8_t, Size>& _dump, const SysEx& _data, State::DumpType _type)
		{
			const auto& dump = State::Dumps[static_cast<uint32_t>(_type)];

			// the value follows both index bytes. A change reads it, in a request it is the F7
			if(dump.idxParamValue >= _data.size())
				return nullptr;

			const auto i = dump.firstParamIndex + ((static_cast<uint32_t>(_data[dump.idxParamIndexH]) << 7) | static_cast<uint32_t>(_data[dump.idxParamIndexL]));

			// the dump ends with checksum and F7
			if(i >= Size - 2)
				return nullptr;
			return &_dump[i];
		}
	}

	uint8_t* State::getSingleParameter(const SysEx& _data)
	{
		const auto loc = _data[wLib::IdxBuffer];

		SingleQ* s = getSingle(isMultiMode() ? MidiBufferNum::SingleEditBufferMultiMode : MidiBufferNum::SingleEditBufferSingleMode, loc);
		if(!s)
			return nullptr;
		return getParameter(*s, _data, DumpType::Single);
	}

	uint8_t* State::getMultiParameter(const SysEx& _data)
	{
		return getParameter(m_currentMulti, _data, DumpType::Multi);
	}

	uint8_t* State::getDrumParameter(const SysEx& _data)
	{
		return getParameter(m_currentDrumMap, _data, DumpType::Drum);
	}

	uint8_t* State::getGlobalParameter(const SysEx& _data)
	{
		return getParameter(m_global, _data, DumpType::Global);
	}

	uint8_t* State::getModeParameter(const SysEx& _data)
	{
		return getParameter(m_mode, _data, DumpType::Mode);
	}

	bool State::getSingle(Responses& _responses, const SysEx& _data)
	{
		const auto buf = static_cast<MidiBufferNum>(_data[wLib::IdxBuffer]);
		const auto loc = _data[wLib::IdxLocation];

		const auto* s = getSingle(buf, loc);
		if(!s || !isValidSingle(*s))
			return false;

		// The Q converts a single in one of its older sound formats (the 1998 factory bank is version 2) when it
		// receives it, so a cached copy of such a dump holds other values than the device plays (BUG-10340). Let
		// the device answer, its reply replaces the copy. Until then the copy stays for the saved state, which the
		// device converts the same way when it is restored.
		if(m_machineId == IdQ && (*s)[IdxSingleParamFirst] != q::g_singleVersion)
			return false;

		// answer with the buffer & location that were requested - the cached dump may carry a
		// different address (e.g. the shared single/multi edit buffer), but the requester
		// dispatches on the address of the response
		auto response = convertSingleTo(*s);
		response[wLib::IdxBuffer] = static_cast<uint8_t>(buf);
		response[wLib::IdxLocation] = loc;
		updateChecksum(response);

		_responses.push_back(std::move(response));
		return true;
	}

	State::SingleQ* State::getSingle(MidiBufferNum _buf, uint8_t _loc)
	{
		switch (_buf)
		{
		case MidiBufferNum::SingleBankA:
		case MidiBufferNum::DeprecatedSingleBankA:
			if(_loc >= 100)
				return nullptr;
			return &m_romSingles[_loc];
		case MidiBufferNum::SingleBankB:
		case MidiBufferNum::DeprecatedSingleBankB:
			if(_loc >= 100)
				return nullptr;
			return &m_romSingles[_loc + 100];
		case MidiBufferNum::SingleBankC:
		case MidiBufferNum::DeprecatedSingleBankC:
			if(_loc >= 100)
				return nullptr;
			return &m_romSingles[_loc + 200];
		case MidiBufferNum::SingleBankX:
		case MidiBufferNum::DeprecatedSingleBankX:
			// mQ doesn't have a card, no idea why it's mentioned in the MIDI implementaiton
			return nullptr;
		case MidiBufferNum::SingleEditBufferSingleMode:
			m_isEditBuffer = true;
			// the Q labels the multi instrument edit buffers as buffer 0x20 with the
			// instrument number in the location (e.g. the broadcast dumps it emits when
			// entering Multi mode)
			if(m_machineId == IdQ && isMultiMode())
			{
				if(_loc < m_currentMultiSingles.size())
					return &m_currentMultiSingles[_loc];
				return nullptr;
			}
			return m_currentInstrumentSingles.data();//getGlobalParameter(GlobalParameter::InstrumentSelection)];
		case MidiBufferNum::SingleEditBufferMultiMode:
//		case MidiBufferNum::EditBufferSingleLayer: (same value as above)
			{
				m_isEditBuffer = true;
				if(_loc >= 0x10 && _loc <= 0x2f)
					return &m_currentDrumMapSingles[_loc - 0x10];
				// in single mode the Q keeps the sounds of the multi instruments here as well, they are held back from
				// the device until multi mode is switched on, see holdBackMultiData
				if(m_machineId == IdQ && !isMultiMode())
					return _loc < m_currentMultiSingles.size() ? &m_currentMultiSingles[_loc] : nullptr;
				if(isMultiMode())
				{
					if(_loc >= m_currentMultiSingles.size())
						return nullptr;
					return &m_currentMultiSingles[_loc];
				}
				if(_loc < m_currentInstrumentSingles.size())
					return &m_currentInstrumentSingles[_loc];
				if (_loc < m_currentMultiSingles.size())
					return &m_currentMultiSingles[_loc];
				return nullptr;
		}
		default:
			return nullptr;
		}
	}

	bool State::getMulti(Responses& _responses, const SysEx& _data)
	{
		const auto buf = static_cast<MidiBufferNum>(_data[wLib::IdxBuffer]);
		const auto loc = _data[wLib::IdxLocation];

		const auto* m = getMulti(buf, loc);
		if(!m || !isValid(*m))
			return false;
		_responses.push_back(convertTo(*m));
		return true;
	}

	State::Multi* State::getMulti(MidiBufferNum buf, uint8_t loc)
	{
		switch (buf)
		{
		case MidiBufferNum::MultiEditBuffer:
			m_isEditBuffer = true;
			return &m_currentMulti;
		case MidiBufferNum::DeprecatedMultiBankInternal:
		case MidiBufferNum::MultiBankInternal:
			if(loc >= 100)
				return nullptr;
			return &m_romMultis[loc];
/*		case MidiBufferNum::DeprecatedMultiBankCard:
		case MidiBufferNum::MultiBankCard:
			// mQ doesn't have a card even though MIDI doc mentions it
			return nullptr;
*/		default:
			return nullptr;
		}
	}

	bool State::getDrumMap(Responses& _responses, const SysEx& _data)
	{
		const auto buf = static_cast<MidiBufferNum>(_data[wLib::IdxBuffer]);
		const auto loc = _data[wLib::IdxLocation];

		const auto* d = getDrumMap(buf, loc);
		if(!d || !isValid(*d))
			return false;
		_responses.push_back(convertTo(*d));
		return true;
	}

	State::DrumMap* State::getDrumMap(const MidiBufferNum _buf, const uint8_t _loc)
	{
		switch (_buf)
		{
		case MidiBufferNum::DeprecatedDrumBankInternal:
		case MidiBufferNum::DrumBankInternal:
			if(_loc >= 20)
				return nullptr;
			return &m_romDrumMaps[_loc];
		case MidiBufferNum::DeprecatedDrumBankCard:
		case MidiBufferNum::DrumBankCard:
			return nullptr;
		case MidiBufferNum::DrumEditBuffer:
			m_isEditBuffer = true;
			return &m_currentDrumMap;
		default:
			return nullptr;
		}
	}

	bool State::getGlobal(Responses& _responses)
	{
		const auto* g = getGlobal();
		if(g == nullptr)
			return false;
		_responses.push_back(convertTo(*g));
		return true;
	}

	State::Global* State::getGlobal()
	{
		if(isValid(m_global))
		{
			m_isEditBuffer = true;
			return &m_global;
		}
		return nullptr;
	}

	bool State::getMode(Responses& _responses)
	{
		// The Q applies its stored play mode only late during its boot sequence, after it has
		// already answered early mode requests, and the mode can change any time via the front
		// panel. It is volatile device state - never answer from the mirror, always forward to
		// the device. The mirror still tracks the answers for the state serialization.
		if(m_machineId == IdQ)
			return false;

		const auto* m = getMode();
		if(m == nullptr)
			return false;
		_responses.push_back(convertTo(*m));
		return true;
	}

	State::Mode* State::getMode()
	{
		if(isValid(m_mode))
		{
			m_isEditBuffer = true;
			return &m_mode;
		}
		return nullptr;
	}

	bool State::getDump(DumpType _type, Responses& _responses, const SysEx& _data)
	{
		bool res;

		switch (_type)
		{
		case DumpType::Single: res = getSingle(_responses, _data); break;
		case DumpType::Multi: res = getMulti(_responses, _data); break;
		case DumpType::Drum: res = getDrumMap(_responses, _data); break;
		case DumpType::Global: res = getGlobal(_responses); break;
		case DumpType::Mode: res = getMode(_responses); break;
		default:
			return false;
		}

		if(!res)
			forwardToDevice(_data);
		return true;
	}

	bool State::parseDump(DumpType _type, const SysEx& _data)
	{
		bool res;
		switch (_type)
		{
		case DumpType::Single: res = parseSingleDump(_data); break;
		case DumpType::Multi: res = parseMultiDump(_data); break;
		case DumpType::Drum: res = parseDrumDump(_data); break;
		case DumpType::Global: res = parseGlobalDump(_data); break;
		case DumpType::Mode: return parseModeDump(_data);	// forwards the dump itself, ahead of what depends on the new mode
		default:
			return false;
		}

		if((_type == DumpType::Multi || (_type == DumpType::Single && isMultiInstrumentSingle(_data))) && holdBackMultiData())
		{
			m_multiHeldBack |= res;
			return true;
		}

		if(res)
		{
			if(_type == DumpType::Single && m_sender == Origin::External)
				sendSingle(_data);
			else
				forwardToDevice(_data);
		}
		return res;
	}

	bool State::modifyDump(DumpType _type, const SysEx& _data)
	{
		if(_type == DumpType::Multi && holdBackMultiData())
		{
			// only a valid stored multi takes the edit, see holdBackMultiData
			if(isValid(m_currentMulti) && modifyMulti(_data))
				m_multiHeldBack = true;
			return true;
		}

		const bool xphormOff = _type == DumpType::Single && isXphormSwitchedOff(_data);

		bool res;
		switch (_type)
		{
		case DumpType::Single: res = modifySingle(_data); break;
		case DumpType::Multi: res = modifyMulti(_data); break;
		case DumpType::Drum: res = modifyDrum(_data); break;
		case DumpType::Global: res = modifyGlobal(_data); break;
		case DumpType::Mode: res = modifyMode(_data); break;
		default:
			return false;
		}
		if(res)
		{
			if(!(_type == DumpType::Single && forwardFilterTypeChangeAsSingleDump(_data)))
				forwardToDevice(_data);

			// The Q keeps playing the blended values when Xphorm is switched off, until each of them is written
			// again. A whole sound makes it compute all of them.
			if(xphormOff && m_sender == Origin::External)
				sendSingleMirror(_data[wLib::IdxBuffer]);
		}
		return res;
	}

	bool State::forwardFilterTypeChangeAsSingleDump(const SysEx& _data)
	{
		// The Q OS handles SingleParameterChange for the two filter type parameters as an
		// unsigned RELATIVE step in its front panel order (the handler at $B0F5C adds the
		// received value to the current type and clamps, with PPG LP sorted between the LP
		// types internally). An absolute value therefore lands on Comb-/PPG LP no matter
		// what was selected, and the type can never step down at all. So instead of
		// forwarding the parameter change, send the whole single from our mirror (which was
		// already updated with the new type above) to the part's edit buffer - the dump
		// receive path applies all bytes absolutely and is part-addressed, so it also works
		// in multi mode regardless of MIDI channel assignments.
		// The microQ OS applies SingleParameterChange absolutely and needs no rewrite.
		if(m_machineId != IdQ)
			return false;

		const auto idx = (static_cast<uint32_t>(_data[IdxSingleParamIndexH]) << 7) | _data[IdxSingleParamIndexL];

		if(idx != 77 && idx != 97)	// F1Type / F2Type
			return false;

		// same origin gate as forwardToDevice: only external changes reach the firmware
		if(m_sender != Origin::External)
			return true;

		const auto loc = _data[wLib::IdxBuffer];

		if(sendSingleMirror(loc))
			return true;

		// no valid mirror to send, fall back to forwarding the SNDP
		LOG("Filter type change: no valid single mirror for loc " << static_cast<int>(loc) << ", forwarding SNDP");
		return false;
	}

	bool State::sendSingleMirror(const uint8_t _location)
	{
		const auto buf = isMultiMode() ? MidiBufferNum::SingleEditBufferMultiMode : MidiBufferNum::SingleEditBufferSingleMode;

		const auto* s = getSingle(buf, _location);
		if(!s || !isValidSingle(*s))
			return false;

		sendSingle(convertSingleTo(*s, buf, isMultiMode() ? _location : 0));
		return true;
	}

	void State::sendSingle(const SysEx& _single) const
	{
		reloadXphormTarget(_single);
		sendSysex(_single);
	}

	void State::appendXphormTargets(SysEx& _dst) const
	{
		if(m_machineId != IdQ)
			return;

		// The program a sound blends toward lives in the Q's program memory, which the emulation builds anew at
		// every start. Keep the ones that are in use.
		std::array<bool, std::tuple_size_v<decltype(m_romSingles)>> added{};

		auto add = [&](const SingleQ& _single)
		{
			if(!isValidSingle(_single) || !_single[IdxSingleParamFirst + q::g_xphormMode])
				return;

			const uint8_t bank = _single[IdxSingleParamFirst + q::g_xphormBank];
			const uint8_t number = _single[IdxSingleParamFirst + q::g_xphormNumber];

			if(bank > 2 || number > 99)
				return;

			const auto slot = bank * 100u + number;

			if(added[slot])
				return;

			added[slot] = true;
			appendSingle(_dst, m_romSingles[slot], static_cast<MidiBufferNum>(bank), number);
		};

		add(m_currentInstrumentSingles.front());

		for (const auto& single : m_currentMultiSingles)
			add(single);
	}

	void State::reloadXphormTarget(const SysEx& _single) const
	{
		// The Q reads the program that a sound blends toward whenever its bank or number is written, but a dump reads
		// it only on the current part, and the blend is computed when the dump arrives. Written ahead of the dump, the
		// program named by the new sound is in place on any part when the dump is blended.
		if(m_machineId != IdQ || _single.size() != g_singleDumpSizeQ || !_single[IdxSingleParamFirst + q::g_xphormMode])
			return;

		const auto buf = static_cast<MidiBufferNum>(_single[wLib::IdxBuffer]);
		const auto loc = _single[wLib::IdxLocation];

		if(buf != MidiBufferNum::SingleEditBufferSingleMode && buf != MidiBufferNum::SingleEditBufferMultiMode)
			return;
		if(loc >= m_currentMultiSingles.size())
			return;

		for(const auto idx : {q::g_xphormBank, q::g_xphormNumber})
		{
			sendSysex({0xf0, wLib::IdWaldorf, m_machineId, wLib::IdDeviceOmni, static_cast<uint8_t>(SysexCommand::SingleParameterChange),
				loc, static_cast<uint8_t>(idx >> 7), static_cast<uint8_t>(idx & 0x7f), _single[IdxSingleParamFirst + idx], 0xf7});
		}
	}

	bool State::isXphormSwitchedOff(const SysEx& _data)
	{
		if(m_machineId != IdQ || _data.size() <= IdxSingleParamValue || _data[IdxSingleParamValue])
			return false;

		const auto idx = (static_cast<uint32_t>(_data[IdxSingleParamIndexH]) << 7) | _data[IdxSingleParamIndexL];

		if(idx != q::g_xphormMode)
			return false;

		const auto* p = getSingleParameter(_data);
		return p && *p;
	}

	bool State::requestDumpParameter(DumpType _type, Responses& _responses, const SysEx& _data)
	{
		auto parameterRequestResponse = [&](const uint8_t* p)
		{
			if(!p)
				return false;
			auto& data = _responses.emplace_back(_data);
			data.pop_back();
			data.push_back(*p);
			data.push_back(0xf7);
			return true;
		};

		switch (_type)
		{
		case DumpType::Single: return parameterRequestResponse(getSingleParameter(_data));
		case DumpType::Multi: return parameterRequestResponse(getMultiParameter(_data));
		case DumpType::Drum: return parameterRequestResponse(getDrumParameter(_data));
		case DumpType::Global: return parameterRequestResponse(getGlobalParameter(_data));
		case DumpType::Mode: return parameterRequestResponse(getModeParameter(_data));
		default:
			return false;
		}

		// we do not need to forward this to the device as it doesn't support it anyway
	}

	uint8_t State::getGlobalParameter(GlobalParameter _parameter) const
	{
		return m_global[getGlobalParameterIndex(_parameter, m_machineId == IdQ) + IdxGlobalParamFirst];
	}

	void State::setGlobalParameter(GlobalParameter _parameter, uint8_t _value)
	{
		m_global[getGlobalParameterIndex(_parameter, m_machineId == IdQ) + IdxGlobalParamFirst] = _value;
	}

	SysexCommand State::getCommand(const SysEx& _data)
	{
		if (_data.size() < 5)
			return SysexCommand::Invalid;

		if (_data.front() != 0xf0 || _data.back() != 0xf7)
			return SysexCommand::Invalid;

		// accept both the Q (0x0f) and microQ (0x10) model ids (getCommand is static, so it
		// can't see the per-instance model; the dump layout is selected elsewhere)
		if (_data[wLib::IdxIdWaldorf] != wLib::IdWaldorf ||
			(_data[wLib::IdxIdMachine] != IdMicroQ && _data[wLib::IdxIdMachine] != IdQ))
			return SysexCommand::Invalid;

		return static_cast<SysexCommand>(_data[wLib::IdxCommand]);
	}

	void State::forwardToDevice(const SysEx& _data) const
	{
		if(m_sender != Origin::External)
			return;

		sendSysex(_data);
	}

	void State::requestGlobal() const
	{
		sendSysex({0xf0, wLib::IdWaldorf, m_machineId, wLib::IdDeviceOmni, static_cast<uint8_t>(SysexCommand::GlobalRequest), 0xf7});
	}

	void State::requestMode() const
	{
		// unlike the other requests, the mode request carries a format byte (MODF, Q MIDI spec
		// 2.1.9) - without it the Q ignores the request
		sendSysex({0xf0, wLib::IdWaldorf, m_machineId, wLib::IdDeviceOmni, static_cast<uint8_t>(SysexCommand::ModeRequest), 0x00, 0xf7});
	}

	void State::sendModeDump(const uint8_t _mode) const
	{
		// F0 3E id dev 17 MODF FDAT CHK F7
		SysEx data{0xf0, wLib::IdWaldorf, m_machineId, wLib::IdDeviceOmni, static_cast<uint8_t>(SysexCommand::ModeDump), 0x00, _mode, 0, 0xf7};
		updateChecksum(data);
		sendSysex(data);
	}

	void State::requestSingle(MidiBufferNum _buf, MidiSoundLocation _location)
	{
		sendOwnRequest({0xf0, wLib::IdWaldorf, m_machineId, wLib::IdDeviceOmni, static_cast<uint8_t>(SysexCommand::SingleRequest), static_cast<uint8_t>(_buf), static_cast<uint8_t>(_location), 0xf7});
	}

	void State::requestMulti(MidiBufferNum _buf, uint8_t _location)
	{
		sendOwnRequest({0xf0, wLib::IdWaldorf, m_machineId, wLib::IdDeviceOmni, static_cast<uint8_t>(SysexCommand::MultiRequest), static_cast<uint8_t>(_buf), _location, 0xf7});
	}

	void State::sendOwnRequest(SysEx&& _request)
	{
		if (m_offline)
			return;
		sendSysex(_request);
		m_ownRequests.push_back(std::move(_request));
	}

	inline void State::sendMulti(const std::vector<uint8_t>& _multiData) const
	{
		synthLib::SysexBuffer data = { 0xf0, wLib::IdWaldorf, m_machineId, wLib::IdDeviceOmni, static_cast<uint8_t>(SysexCommand::MultiDump), static_cast<uint8_t>(MidiBufferNum::DeprecatedMultiBankInternal), 0};
		data.insert(data.end(), _multiData.begin(), _multiData.end());

		uint8_t checksum = 0;
		for(size_t i=4; i<data.size(); ++i)
			checksum += data[i];
		data.push_back(checksum & 0x7f);
		data.push_back(0xf7);
		sendSysex(data);
	}

	void State::sendGlobalParameter(GlobalParameter _param, uint8_t _value)
	{
		setGlobalParameter(_param, _value);

		const auto p = getGlobalParameterIndex(_param, m_machineId == IdQ);

		sendSysex({0xf0, wLib::IdWaldorf, m_machineId, wLib::IdDeviceOmni, static_cast<uint8_t>(SysexCommand::GlobalParameterChange),
			static_cast<uint8_t>(p >> 7), static_cast<uint8_t>(p & 0x7f), _value, 0xf7});
	}

	void State::enableControllers()
	{
		// The Q's emulated flash holds no global data, so the firmware starts with Controller Send and Receive
		// Off and ignores the sound parameter controllers a host sends (BUG-10596). Set both like the microQ's
		// init state does, with single parameter changes: a global dump would make the Q write it to flash.
		if(m_machineId != IdQ)
			return;

		if(getGlobalParameter(GlobalParameter::ControllerSend) != 2)
			sendGlobalParameter(GlobalParameter::ControllerSend, 2);		// SysEx
		if(getGlobalParameter(GlobalParameter::ControllerReceive) != 1)
			sendGlobalParameter(GlobalParameter::ControllerReceive, 1);	// On
	}

	void State::sendSysex(const std::initializer_list<uint8_t>& _data) const
	{
		if (m_offline)
			return;
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Internal);
		e.sysex = _data;
		m_mq.sendMidiEvent(e);
	}

	void State::sendSysex(const SysEx& _data) const
	{
		if (m_offline)
			return;
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Internal);
		e.sysex = _data;
		m_mq.sendMidiEvent(e);
	}

	void State::createSequencerMultiData(std::vector<uint8_t>& _data)
	{
		static_assert(
			(static_cast<uint32_t>(MultiParameter::Inst15) - static_cast<uint32_t>(MultiParameter::Inst0)) ==
			(static_cast<uint32_t>(MultiParameter::Inst1) - static_cast<uint32_t>(MultiParameter::Inst0)) * 15,
			"we need a consecutive offset");

		_data.assign(static_cast<uint32_t>(mqLib::MultiParameter::Count), 0);

		constexpr char name[] = "From TUS with <3";
		static_assert(std::size(name) == 17, "wrong name length");
		memcpy(&_data[static_cast<uint32_t>(MultiParameter::Name00)], name, sizeof(name) - 1);

		auto setParam = [&](MultiParameter _param, const uint8_t _value)
		{
			_data[static_cast<uint32_t>(_param)] = _value;
		};

		auto setInstParam = [&](const uint8_t _instIndex, const MultiParameter _param, const uint8_t _value)
		{
			auto index = static_cast<uint32_t>(MultiParameter::Inst0) + (static_cast<uint32_t>(MultiParameter::Inst1) - static_cast<uint32_t>(MultiParameter::Inst0)) * _instIndex;
			index += static_cast<uint32_t>(_param) - static_cast<uint32_t>(MultiParameter::Inst0);
			_data[index] = _value;
		};

		setParam(MultiParameter::Volume, 127);						// max volume

		setParam(MultiParameter::ControlW, 121);					// global
		setParam(MultiParameter::ControlX, 121);					// global
		setParam(MultiParameter::ControlY, 121);					// global
		setParam(MultiParameter::ControlZ, 121);					// global

		for (uint8_t i = 0; i < 16; ++i)
		{
			setInstParam(i, MultiParameter::Inst0SoundBank, 0);	    // bank A
			setInstParam(i, MultiParameter::Inst0SoundNumber, i);	// sound number i
			setInstParam(i, MultiParameter::Inst0MidiChannel, 2+i);	// midi channel i
			setInstParam(i, MultiParameter::Inst0Volume, 127);		// max volume
			setInstParam(i, MultiParameter::Inst0Transpose, 64);	// no transpose
			setInstParam(i, MultiParameter::Inst0Detune, 64);		// no detune
			setInstParam(i, MultiParameter::Inst0Output, 0);		// main out
			setInstParam(i, MultiParameter::Inst0Flags, 3);			// RX = Local+MIDI / TX = off / Engine = Play
			setInstParam(i, MultiParameter::Inst0Pan, 64);			// center
			setInstParam(i, MultiParameter::Inst0Pattern, 0);		// no pattern
			setInstParam(i, MultiParameter::Inst0VeloLow, 1);		// full velocity range
			setInstParam(i, MultiParameter::Inst0VeloHigh, 127);
			setInstParam(i, MultiParameter::Inst0KeyLow, 0);		// full key range
			setInstParam(i, MultiParameter::Inst0KeyHigh, 127);
			setInstParam(i, MultiParameter::Inst0MidiRxFlags, 63);	// enable Pitchbend, Modwheel, Aftertouch, Sustain, Button 1/2, Program Change
		}
	}
}
