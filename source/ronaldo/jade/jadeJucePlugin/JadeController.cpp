#include "JadeController.h"

#include "JadeProcessor.h"

#include <algorithm>
#include <cstdlib>
#include <set>

#include "jadeLib/jadePresetDecoder.h"
#include "jadeLib/jadeSysex.h"
#include "jadeLib/jadetypes.h"

#include "synthLib/midiToSysex.h"

#include "jucePluginLib/pluginVersion.h"

namespace jadeJucePlugin
{
	namespace
	{
		// Parameter pages, matching parameterDescriptions_jade.json. The page
		// selects the SysEx area, the description index is the byte offset
		// inside that area's record.
		constexpr uint8_t g_paramPagePatchCommon = 0;
		constexpr uint8_t g_paramPageToneA       = 1;	// .. +3 = tone D
		constexpr uint8_t g_paramPageToneD       = 4;
		constexpr uint8_t g_paramPagePerfCommon  = 5;
		constexpr uint8_t g_paramPagePerfPart    = 6;
		constexpr uint8_t g_paramPageSystem      = 7;
		// Plugin-only, no firmware counterpart: the device applies them itself, over the F0 7D transport
		constexpr uint8_t g_paramPagePluginOnly  = 8;
		constexpr uint8_t g_paramIndexFxInputGain = 0;	// the FX plugin's Input knob, see jadeLib::g_inputGainSteps

		// Patch and performance parameters go out at every change: the board keeps
		// one waiting value per address and feeds the firmware at wire rate (see
		// Jade::addMidiEvent), so automation is as smooth as the wire allows and
		// never backs up. System writes stay capped, the firmware is slow to apply
		// some of them (Master Tune).
		constexpr uint32_t g_systemParamRateHz = 30;

		// Controllers alive, for the state notifications queued to the message thread
		std::mutex& instancesMutex() { static std::mutex mutex; return mutex; }
		std::set<Controller*>& instances() { static std::set<Controller*> set; return set; }

		// A tone's wave number, named from the wave ROM of the source the tone
		// plays from: which names apply follows the tone's WaveSource parameter
		// and the card fitted in that slot.
		class WaveFormatter final : public pluginLib::ValueFormatter
		{
		public:
			WaveFormatter(std::shared_ptr<WaveTextState> _state, const uint32_t _tone) : m_state(std::move(_state)), m_tone(_tone) {}

			std::string toText(const int _value) const override
			{
				const auto* source = m_tone < m_state->sources.size() ? m_state->sources[m_tone].load() : nullptr;
				return Controller::getWaveText(m_state->processor,
					static_cast<uint8_t>(source ? source->getUnnormalizedValue() : 0), _value);
			}

			int toValue(const std::string& _text) const override
			{
				return std::max(0, std::atoi(_text.c_str()) - 1);
			}

		private:
			std::shared_ptr<WaveTextState> m_state;
			uint32_t m_tone;
		};

		pluginLib::ParameterDescriptions::FormatterFactory createFormatterFactory(const std::shared_ptr<WaveTextState>& _state)
		{
			return [_state](const juce::var& _toText, int, int) -> std::shared_ptr<const pluginLib::ValueFormatter>
			{
				if (_toText["formatter"].toString() == "wave")
					return std::make_shared<WaveFormatter>(_state, static_cast<uint32_t>(static_cast<int>(_toText["tone"])));
				return {};
			};
		}
	}

	Controller::Controller(AudioPluginAudioProcessor& _p)
		: Controller(_p, std::make_shared<WaveTextState>(_p))
	{
	}

	Controller::Controller(AudioPluginAudioProcessor& _p, std::shared_ptr<WaveTextState> _waveText)
		: pluginLib::Controller(_p, "parameterDescriptions_jade.json", createFormatterFactory(_waveText))
		, m_jadeProcessor(_p)
		, m_waveText(std::move(_waveText))
	{
		registerParams(_p);

		for (uint32_t t = 0; t < m_waveText->sources.size(); ++t)
		{
			const auto name = std::string("Tone") + static_cast<char>('A' + t) + "WaveSource";
			m_waveText->sources[t] = getParameter(name, 0);
		}

		for (const auto& it : getExposedParameters())
		{
			for (const auto& p : it.second)
			{
				if (p->getDescription().page == g_paramPageSystem)
					p->setRateLimitMilliseconds(1000 / g_systemParamRateHz);
			}
		}

		// Passive mode telemetry from the board's LED/status bitmap — see
		// onLedsChanged.
		m_ledsListener.set(m_sysexRemote.evLedsChanged, [this](const uint32_t _bitmap) { onLedsChanged(_bitmap); });

		// The device holds the Input knob's value (it saves it in its state); the parameter follows what it reports
		// after a restore and on requestState()
		m_inputGainListener.set(m_sysexRemote.evInputGain, [this](const uint8_t _step)
		{
			for (auto* p : findSynthParam(0, g_paramPagePluginOnly, g_paramIndexFxInputGain))
				p->setValueFromSynth(_step, pluginLib::Parameter::Origin::PresetChange);
		});
		m_liveRecordMarkListener.set(m_sysexRemote.evLiveRecordMark, [this](const uint32_t _mark)
		{
			m_liveRecordHasMark = true;
			m_liveRecordMark = _mark;
		});
		m_liveRecordListener.set(m_sysexRemote.evLiveRecordBegin, [this](const uint8_t _area)
		{
			m_liveRecordArea = _area;
			m_liveRecordOffset = 0;
			m_liveRecordRemaining = jadeLib::sysex::recordSizeForArea(_area);
			// read before the firmware had the controller's latest change
			m_liveRecordStale = m_liveRecordHasMark &&
				static_cast<int32_t>(m_sentStateMark.load() - m_liveRecordMark) > 0;
			m_liveRecordHasMark = false;
		});

		// Device state sync happens via requestState() (LCD/LED transport +
		// essential-area RQ1s) whenever an editor connects; the replies fill
		// m_state through parseSysexMessage.

		std::lock_guard lock(instancesMutex());
		instances().insert(this);
	}

	void Controller::notifyStateUpdated()
	{
		// Host automation sends parameter changes from the audio thread, the
		// editor's refresh edits the RmlUi DOM. A ramp queues one refresh, not
		// one per step.
		if (juce::MessageManager::existsAndIsCurrentThread())
		{
			evStateUpdated();
			return;
		}

		if (m_stateUpdateQueued.exchange(true))
			return;

		juce::MessageManager::callAsync([this]
		{
			std::lock_guard lock(instancesMutex());
			if (!instances().count(this))
				return;
			m_stateUpdateQueued = false;
			evStateUpdated();
		});
	}

	void Controller::onLedsChanged(const uint32_t _bitmap)
	{
		// Passive telemetry only. The mode is DRIVEN by SetPlayMode frames
		// (setPlayMode below, or a restored state blob's leading frame); the
		// bitmap merely keeps an editor opened mid-session — or one whose
		// project restored through the blob — in sync with the board.
		const auto mode = static_cast<PlayMode>((_bitmap >> 25) & 3);

		if (mode == m_playMode)
			return;
		m_playMode = mode;
		evPlayModeChanged(mode);
	}

	void Controller::setPlayMode(const PlayMode _mode, const std::function<void()>& _onDone)
	{
		if (m_playMode == _mode)
		{
			if (_onDone)
				_onDone();
			return;
		}

		// The board processes SetPlayMode before later MIDI frames, so the continuation can enqueue edits immediately.
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexSetPlayMode(events, static_cast<uint8_t>(_mode));
		for (const auto& e : events)
			sendSysEx(e.sysex);

		m_playMode = _mode;
		evPlayModeChanged(_mode);

		// No kit request needed: after the reboot the board publishes the live
		// record on its own once the wire settles (bootIntoMode arms it), so
		// the mirror ends up holding whatever the unit actually plays — the
		// replayed state, or the boot-fresh record when nothing was replayed.

		if (_onDone)
			_onDone();
	}

	bool Controller::getTempRhythm(std::vector<uint8_t>& _out) const
	{
		const auto addr = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempRhythm, 0, 0, 0);
		std::lock_guard lock(m_stateMutex);
		return m_state.readBytes(addr, _out, jadeLib::sysex::RhythmSize) == jadeLib::sysex::RhythmSize;
	}

	bool Controller::hasLiveRecordFor(const PlayMode _mode) const
	{
		std::vector<uint8_t> rec;
		if (_mode == PlayMode::Rhythm)
			return getTempRhythm(rec);

		const auto addr = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0);
		std::lock_guard lock(m_stateMutex);
		return m_state.readBytes(addr, rec, jadeLib::sysex::PatchSize) == jadeLib::sysex::PatchSize;
	}

	void Controller::seedTempRecordFromRom(const PlayMode _mode)
	{
		const auto& rom = m_jadeProcessor.getSelectedRom();
		if (!rom.isValid())
			return;

		const auto dump = _mode == PlayMode::Rhythm
			? jadeLib::decodePresetRhythm(rom.getData(), jadeLib::RhythmBank::Internal)
			: jadeLib::decodePresetPatch(rom.getData(), jadeLib::PresetBank::Internal, 0);
		if (dump.empty())
			return;

		// Mirror only - the device already holds these bytes.
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, jadeLib::sysex::reAddressToTemp(dump));

		bool any = false;
		for (const auto& m : messages)
			any |= mirrorDump(m);

		if (any)
			notifyStateUpdated();
	}

	Controller::~Controller()
	{
		std::lock_guard lock(instancesMutex());
		instances().erase(this);
	}

	bool Controller::getParameterAddress(const pluginLib::Parameter& _parameter, uint32_t& _address) const
	{
		const auto& desc = _parameter.getDescription();
		const auto index = static_cast<uint32_t>(desc.index);

		if (desc.page == g_paramPagePatchCommon)
		{
			_address = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0) + index;
			return true;
		}

		if (desc.page >= g_paramPageToneA && desc.page <= g_paramPageToneD)
		{
			const auto tone = static_cast<uint32_t>(desc.page - g_paramPageToneA);
			_address = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0)
				+ 0x76 + tone * 0x5C + index;
			return true;
		}

		if (desc.page == g_paramPagePerfCommon)
		{
			_address = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPerf, 0, 0, 0) + index;
			return true;
		}

		if (desc.page == g_paramPagePerfPart)
		{
			// Part records follow the 0x30-byte performance common block.
			_address = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPerf, 0, 0, 0)
				+ 0x30 + static_cast<uint32_t>(_parameter.getPart()) * 0x0C + index;
			return true;
		}

		if (desc.page == g_paramPageSystem)
		{
			_address = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaSystem, 0, 0, 0) + index;
			return true;
		}

		return false;
	}

	bool Controller::is14Bit(const uint8_t _page, const uint32_t _index)
	{
		if (_page >= g_paramPageToneA && _page <= g_paramPageToneD)
			return _index == 0x01;								// wave number
		if (_page == g_paramPagePatchCommon)
			return _index == 0x65 || _index == 0x68 || _index == 0x6B;	// delay taps
		if (_page == g_paramPagePerfCommon)
			return _index == 0x1F || _index == 0x22 || _index == 0x25;	// delay taps
		return false;
	}

	void Controller::sendParameterChange(const pluginLib::Parameter& _parameter, const pluginLib::ParamValue _value, pluginLib::Parameter::Origin /*_origin*/)
	{
		if (_parameter.getDescription().page == g_paramPagePluginOnly)
		{
			if (_parameter.getDescription().index != g_paramIndexFxInputGain)
				return;
			std::vector<synthLib::SMidiEvent> events;
			jadeLib::SysexRemoteControl::sendSysexInputGain(events, static_cast<uint8_t>(std::clamp(_value, 0,
				static_cast<int>(jadeLib::g_inputGainSteps))));
			for (const auto& e : events)
				sendSysEx(e.sysex);
			return;
		}

		uint32_t address;
		if (!getParameterAddress(_parameter, address))
		{
			assert(false && "unsupported parameter page");
			return;
		}

		// Most Jade parameters are a single 7-bit byte at their own address, so
		// a change is one DT1. The device does not echo writes, so mirror locally
		// (same as setSystemByte) to keep the UI and the DAW save state current.
		const auto& desc = _parameter.getDescription();

		uint8_t data[2];
		size_t len = 1;

		if (is14Bit(desc.page, static_cast<uint32_t>(desc.index)))
		{
			data[0] = static_cast<uint8_t>((_value >> 7) & 0x7f);
			data[1] = static_cast<uint8_t>(_value & 0x7f);
			len = 2;
		}
		else
		{
			data[0] = static_cast<uint8_t>(_value & 0x7f);
		}

		const auto dt1 = jadeLib::sysex::buildDT1(address, data, len);
		sendSysEx(dt1);
		{
			std::lock_guard lock(m_stateMutex);
			m_state.receive(dt1);
		}
		notifyStateUpdated();
	}

	bool Controller::addressToParam(const uint32_t _address, uint8_t& _page, uint32_t& _index, uint8_t& _part)
	{
		const auto area   = jadeLib::sysex::areaOf(_address);
		const auto a1     = static_cast<uint8_t>((_address >> 14) & 0x7f);
		const auto offset = jadeLib::sysex::offsetOf(_address);

		// Patch record: common block, then four tone blocks.
		const auto patchOffset = [&](const uint32_t _off)
		{
			if (_off < 0x76)
			{
				_page  = g_paramPagePatchCommon;
				_index = _off;
				return true;
			}
			const auto rel  = _off - 0x76;
			const auto tone = rel / 0x5C;
			if (tone >= 4)
				return false;
			_page  = static_cast<uint8_t>(g_paramPageToneA + tone);
			_index = rel % 0x5C;
			return true;
		};

		switch (area)
		{
		case jadeLib::sysex::AreaSystem:
			if (offset >= 0x26)
				return false;
			_page = g_paramPageSystem;
			_index = offset;
			_part = 0;
			return true;

		case jadeLib::sysex::AreaTempPatch:
			_part = 0;
			return patchOffset(offset);

		case jadeLib::sysex::AreaTempPerfPatch:		// a1 selects the performance part
			if (a1 >= 7)
				return false;
			_part = a1;
			return patchOffset(offset);

		case jadeLib::sysex::AreaTempPerf:
			if (offset < 0x30)
			{
				_page = g_paramPagePerfCommon;
				_index = offset;
				_part = 0;
				return true;
			}
			{
				const auto part = (offset - 0x30) / 0x0C;
				if (part >= 8)
					return false;
				_page = g_paramPagePerfPart;
				_index = (offset - 0x30) % 0x0C;
				_part = static_cast<uint8_t>(part);
			}
			return true;

		default:
			return false;
		}
	}

	bool Controller::mirrorDump(const synthLib::SysexBuffer& _dt1, const pluginLib::Parameter::Origin _origin)
	{
		{
			std::lock_guard lock(m_stateMutex);
			if (!m_state.receive(_dt1))
				return false;
		}
		applyDumpToParameters(_dt1, _origin);
		return true;
	}

	void Controller::applyDumpToParameters(const pluginLib::SysEx& _msg, const pluginLib::Parameter::Origin _origin)
	{
		jadeLib::sysex::Dt1View view;
		if (!jadeLib::sysex::parseDT1(_msg, view))
			return;

		bool any = false;

		// The low 14 bits of an address ARE the linear byte offset, so stepping
		// the address by the byte index carries a3 into a2 correctly.
		for (uint32_t i = 0; i < view.dataLen; )
		{
			uint8_t page = 0, part = 0;
			uint32_t index = 0;

			if (!addressToParam(view.address + i, page, index, part))
			{
				++i;
				continue;
			}

			const auto wide = is14Bit(page, index);
			if (wide && i + 1 >= view.dataLen)
				break;

			const auto value = wide
				? static_cast<int>((view.data[i] << 7) | view.data[i + 1])
				: static_cast<int>(view.data[i]);

			// Unknown/dummy bytes simply have no parameter - findSynthParam
			// returns an empty list and they are skipped.
			for (auto* p : findSynthParam(part, page, static_cast<uint8_t>(index)))
			{
				p->setValueFromSynth(value, _origin);
				any = true;
			}

			i += wide ? 2 : 1;
		}

		// PresetChange deliberately does not notify per parameter; tell the host
		// once to re-read everything instead.
		if (any && _origin == pluginLib::Parameter::Origin::PresetChange)
			getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
	}

	bool Controller::consumePanelLiveRecordChunk(const pluginLib::SysEx& _msg)
	{
		if (!m_liveRecordRemaining)
			return false;

		jadeLib::sysex::Dt1View view;
		if (!jadeLib::sysex::parseDT1(_msg, view))
			return false;

		const auto area = jadeLib::sysex::areaOf(view.address);
		const auto offset = jadeLib::sysex::offsetOf(view.address);
		if (area != m_liveRecordArea || offset != m_liveRecordOffset || view.dataLen > m_liveRecordRemaining)
		{
			m_liveRecordRemaining = 0;
			return false;
		}

		m_liveRecordOffset += static_cast<uint32_t>(view.dataLen);
		m_liveRecordRemaining -= static_cast<uint32_t>(view.dataLen);
		return true;
	}

	bool Controller::parseSysexMessage(const pluginLib::SysEx& _msg, synthLib::MidiEventSource /*_source*/)
	{
		// Front-panel transport frames from the device (LcdVram / Leds) drive the
		// editor via m_sysexRemote's ev* events (see JadeLcd / JadeEditor).
		if (m_sysexRemote.receive(_msg))
			return true;

		// Mirror any state-area DT1 (RQ1 replies, patch loads, front-panel
		// republishes) into both the local state and the parameters, then let
		// the editor refresh whatever it derives from it. Without the parameter
		// half they keep their defaults and the DAW shows 0 for everything
		// until the user touches a control.
		const bool panel = consumePanelLiveRecordChunk(_msg);
		if (panel && m_liveRecordStale)
			return true;	// older than what the mirror holds, see m_sentStateMark
		const auto origin = panel
			? pluginLib::Parameter::Origin::Ui
			: pluginLib::Parameter::Origin::PresetChange;
		if (mirrorDump(_msg, origin))
		{
			notifyStateUpdated();
			return true;
		}

		return false;
	}

	void Controller::onStateLoaded()
	{
		// A restore reaches the device without passing sendMidiEvent: mark it,
		// so a publication read before it arrived does not overwrite it.
		sendStateMark();

		// After a DAW restore / device recreation, ask the (possibly still open)
		// editor's device to re-emit its LCD + LED state so the UI resynchronises.
		requestState();
	}

	void Controller::sendMidiEvent(const synthLib::SMidiEvent& _ev) const
	{
		if (!jadeLib::sysex::changesLiveRecord(_ev))
		{
			pluginLib::Controller::sendMidiEvent(_ev);
			return;
		}

		std::lock_guard lock(m_stateMarkMutex);
		pluginLib::Controller::sendMidiEvent(_ev);
		sendStateMark();
	}

	void Controller::sendStateMark() const
	{
		std::lock_guard lock(m_stateMarkMutex);
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexStateMark(events, ++m_sentStateMark);
		for (const auto& e : events)
			sendSysEx(e.sysex);	// as an editor message, like the other transport frames
	}

	void Controller::sendButton(const uint32_t _button, const bool _pressed)
	{
		// The mode keys are not raw panel taps any more (see the declaration).
		using B = jadeLib::Button;
		switch (static_cast<B>(_button))
		{
		case B::Perform:	if (_pressed) setPlayMode(PlayMode::Performance);	return;
		case B::Patch:		if (_pressed) setPlayMode(PlayMode::Patch);			return;
		case B::Rhythm:		if (_pressed) setPlayMode(PlayMode::Rhythm);		return;
		default:			break;
		}

		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexButton(events, _button, _pressed);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::sendUiClick(const uint8_t _cellY, const uint8_t _cellX) const
	{
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexUiClick(events, _cellY, _cellX);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::sendUiDoubleClick(const uint8_t _cellY, const uint8_t _cellX) const
	{
		uint8_t initPatch[jadeLib::sysex::PatchSize] = {};
		size_t initPatchSize = 0;
		if (const auto res = m_jadeProcessor.findResource("jade_init_patch.syx"))
		{
			const pluginLib::SysEx grouped(res->first, res->first + res->second);
			if (jadeLib::sysex::extractTempPatch(grouped, initPatch))
				initPatchSize = jadeLib::sysex::PatchSize;
		}
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexUiDoubleClick(events, _cellY, _cellX, initPatch, initPatchSize);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::sendUiHover(const uint8_t _cellY, const uint8_t _cellX) const
	{
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexUiHover(events, _cellY, _cellX);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::sendUiDrag(const int _detents) const
	{
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexUiDrag(events, _detents);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::sendUiDragFixed(const bool _start, const int _pixels) const
	{
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexUiDragFixed(events, _start, _pixels);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::sendUiDragAt(const int _detents, const uint8_t _cellY, const uint8_t _cellX) const
	{
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexUiDragAt(events, _detents, _cellY, _cellX);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::sendUiDragFixedAt(const bool _start, const int _pixels, const uint8_t _cellY, const uint8_t _cellX) const
	{
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexUiDragFixedAt(events, _start, _pixels, _cellY, _cellX);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::sendPatch(const pluginLib::SysEx& _dump)
	{
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, _dump);

		bool mirrored = false;
		for (const auto& m : messages)
		{
			sendSysEx(m);
			mirrored |= mirrorDump(m);	// device doesn't echo sends
		}

		if (mirrored)
			notifyStateUpdated();
	}

	void Controller::sendAllNotesOff() const
	{
		for (uint8_t ch = 0; ch < 16; ++ch)
			sendMidiEvent(static_cast<uint8_t>(synthLib::M_CONTROLCHANGE + ch), synthLib::M_ALLNOTESOFF, 0);
	}

	void Controller::requestState() const
	{
		requestPanelState();

		// Also ask for the System/temp-area dumps; the replies pass through
		// parseSysexMessage and fill the state mirror.
		for (const auto& rq : jadeLib::State::createEssentialRequests())
			sendSysEx(rq);
	}

	void Controller::requestPanelState() const
	{
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexRequestState(events);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	void Controller::syncEditor()
	{
		requestPanelState();

		// The board reads the temp patch (the rhythm setup in rhythm mode) out
		// of its SRAM, after any patch load still on its way to the firmware.
		requestTempPatch();

		// Nothing but the firmware knows the System area. The mirror keeps it
		// across editors, so only the first editor asks.
		bool haveSystem;
		{
			std::vector<uint8_t> system;
			std::lock_guard lock(m_stateMutex);
			haveSystem = m_state.readBytes(jadeLib::sysex::makeAddress(jadeLib::sysex::AreaSystem, 0, 0, 0), system,
				jadeLib::sysex::SystemSize) == jadeLib::sysex::SystemSize;
		}
		if (!haveSystem)
			sendSysEx(jadeLib::sysex::buildRQ1(jadeLib::sysex::makeAddress(jadeLib::sysex::AreaSystem, 0, 0, 0),
				jadeLib::sysex::SystemSize));
	}

	uint32_t Controller::tempNameAddress() const
	{
		// Rhythm only. The performance area carries a name at offset 0 too, but
		// nothing requests it into the mirror (jadeLib::State's performance
		// blocks are gated behind sysex::g_performanceMode, which is off), so
		// reading from there would just blank the top bar.
		const auto area = m_playMode == PlayMode::Rhythm
			? jadeLib::sysex::AreaTempRhythm
			: jadeLib::sysex::AreaTempPatch;
		return jadeLib::sysex::makeAddress(area, 0, 0, 0);
	}

	std::string Controller::getPatchName() const
	{
		std::vector<uint8_t> name;
		{
			std::lock_guard lock(m_stateMutex);
			m_state.readBytes(tempNameAddress(), name, PatchNameLength);
		}

		std::string result;
		for (const uint8_t c : name)
			result += static_cast<char>((c >= 0x20 && c < 0x7f) ? c : ' ');
		while (!result.empty() && result.back() == ' ')
			result.pop_back();
		return result;
	}

	void Controller::setPatchName(const std::string& _name)
	{
		// Fixed 16-char field: truncate, sanitize to printable ASCII, pad with
		// spaces so a shorter name fully overwrites the previous one.
		std::vector<uint8_t> name(PatchNameLength, ' ');
		for (size_t i = 0; i < _name.size() && i < PatchNameLength; ++i)
		{
			const auto c = static_cast<uint8_t>(_name[i]);
			name[i] = (c >= 0x20 && c < 0x7f) ? c : ' ';
		}

		auto trimmed = std::string(name.begin(), name.end());
		while (!trimmed.empty() && trimmed.back() == ' ')
			trimmed.pop_back();
		if (trimmed == getPatchName())
			return;

		const auto dt1 = jadeLib::sysex::buildDT1(tempNameAddress(), name.data(), name.size());
		sendSysEx(dt1);
		mirrorDump(dt1);	// no echo from the device
		notifyStateUpdated();
	}

	namespace
	{
		// System offset 0x01 stores master tune in the range 0–100, with 50 at 440 Hz.
		constexpr uint32_t g_sysMasterTune = 0x01;

		// The System dump and the panel list the effect switches in different orders.
		constexpr uint32_t g_fxSwitchOffset[Controller::EffectSwitchCount] =
		{
			0x0e,	// Group A
			0x0d,	// Reverb
			0x0b,	// Chorus
			0x0c,	// Delay
		};

		constexpr const char* g_fxSwitchNames[Controller::EffectSwitchCount] =
		{
			"Group A", "Reverb", "Chorus", "Delay"
		};
	}

	uint8_t Controller::getSystemByte(const uint32_t _offset, const uint8_t _default) const
	{
		std::vector<uint8_t> data;
		std::lock_guard lock(m_stateMutex);
		if (m_state.readBytes(jadeLib::sysex::makeAddress(jadeLib::sysex::AreaSystem, 0, 0, 0) + _offset, data, 1) != 1)
			return _default;
		return data[0];
	}

	void Controller::setSystemByte(const uint32_t _offset, const uint8_t _value)
	{
		const auto v = static_cast<uint8_t>(_value & 0x7f);
		const auto dt1 = jadeLib::sysex::buildDT1(jadeLib::sysex::makeAddress(jadeLib::sysex::AreaSystem, 0, 0, 0) + _offset, &v, 1);
		sendSysEx(dt1);

		// Mirror locally right away - the device doesn't echo DT1 writes.
		mirrorDump(dt1);
		notifyStateUpdated();
	}

	int Controller::getMasterTune() const
	{
		return getSystemByte(g_sysMasterTune, 50);
	}

	void Controller::setMasterTune(int _steps)
	{
		_steps = std::clamp(_steps, 0, 100);
		if (_steps == getMasterTune())
			return;
		setSystemByte(g_sysMasterTune, static_cast<uint8_t>(_steps));
	}

	void Controller::initTempPatch()
	{
		const auto res = m_jadeProcessor.findResource("jade_init_patch.syx");
		if (!res)
			return;

		sendAllNotesOff();
		sendPatch(pluginLib::SysEx(res->first, res->first + res->second));
	}

	void Controller::initTone(const uint32_t _tone)
	{
		const auto res = m_jadeProcessor.findResource("jade_init_patch.syx");
		if (!res)
			return;

		// Concatenate the init dump's DT1 payloads back into the flat 486-byte
		// patch, then reuse its tone 1 block.
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, pluginLib::SysEx(res->first, res->first + res->second));

		std::vector<uint8_t> patch;
		for (const auto& m : messages)
		{
			jadeLib::sysex::Dt1View v;
			if (jadeLib::sysex::parseDT1(m, v))
				patch.insert(patch.end(), v.data, v.data + v.dataLen);
		}

		if (patch.size() < 0x76 + 0x5C)
			return;

		sendToneBytes(_tone, {patch.begin() + 0x76, patch.begin() + 0x76 + 0x5C});
	}

	void Controller::requestTempPatch()
	{
		// Ask the device to publish its live temp patch. HOW it obtains it is
		// the device's business (the local board reads it out of battery SRAM
		// on its own thread; a remote one does the same at the far end) — from
		// here it is one transport frame, and the reply lands in the mirror
		// through the normal receive path a moment later. Panel edits normally
		// update the mirror live; this command forces an exact on-demand snapshot.
		std::vector<synthLib::SMidiEvent> events;
		jadeLib::SysexRemoteControl::sendSysexRequestTempPatch(events);
		for (const auto& e : events)
			sendSysEx(e.sysex);
	}

	bool Controller::getTempPatchDumps(std::vector<synthLib::SysexBuffer>& _out) const
	{
		std::vector<uint8_t> patch;
		const auto base = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0);
		{
			std::lock_guard lock(m_stateMutex);
			if (m_state.readBytes(base, patch, jadeLib::sysex::PatchSize) != jadeLib::sysex::PatchSize)
				return false;
		}

		jadeLib::sysex::buildTempPatchDumps(patch.data(), _out);
		return true;
	}

	bool Controller::getToneBytes(const uint32_t _tone, std::vector<uint8_t>& _out) const
	{
		if (_tone >= 4)
			return false;
		const auto addr = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0) + 0x76 + _tone * 0x5C;
		std::lock_guard lock(m_stateMutex);
		return m_state.readBytes(addr, _out, 0x5C) == 0x5C;
	}

	void Controller::sendToneBytes(const uint32_t _tone, const std::vector<uint8_t>& _data)
	{
		if (_tone >= 4 || _data.size() != 0x5C)
			return;
		const auto addr = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0) + 0x76 + _tone * 0x5C;
		const auto dt1 = jadeLib::sysex::buildDT1(addr, _data.data(), _data.size());
		sendSysEx(dt1);
		mirrorDump(dt1);	// no echo from the device
		notifyStateUpdated();
	}

	bool Controller::copyTone(const uint32_t _tone)
	{
		return getToneBytes(_tone, m_toneClipboard);
	}

	bool Controller::pasteTone(const uint32_t _tone)
	{
		if (m_toneClipboard.size() != 0x5C)
			return false;
		sendToneBytes(_tone, m_toneClipboard);
		return true;
	}

	std::string Controller::toneToJson(const uint32_t _tone) const
	{
		std::vector<uint8_t> bytes;
		if (!getToneBytes(_tone, bytes))
			return {};

		// The SOURCE tone's real address goes into the DT1 (informative / hardware-
		// compatible); paste extracts the data bytes and re-targets, so the slot the
		// tone came from does not constrain where it lands.
		const auto addr = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0) + 0x76 + _tone * 0x5C;
		const auto dt1  = jadeLib::sysex::buildDT1(addr, bytes.data(), bytes.size());

		static constexpr char hexDigits[] = "0123456789ABCDEF";
		std::string hex;
		hex.reserve(dt1.size() * 3);
		for (size_t i = 0; i < dt1.size(); ++i)
		{
			if (i)
				hex += ' ';
			hex += hexDigits[dt1[i] >> 4];
			hex += hexDigits[dt1[i] & 0x0F];
		}

		juce::DynamicObject::Ptr o = new juce::DynamicObject();
		o->setProperty("plugin",        juce::String(m_jadeProcessor.getProperties().name));
		o->setProperty("pluginVersion", static_cast<int>(pluginLib::Version::getVersionNumber()));
		o->setProperty("dataVersion",   1);
		o->setProperty("sysex",         juce::String(hex));
		return juce::JSON::toString(juce::var(o.get())).toStdString();
	}

	bool Controller::parseToneJson(const std::string& _json, std::vector<uint8_t>& _out) const
	{
		const auto v = juce::JSON::parse(juce::String(_json));
		if (!v.isObject())
			return false;
		if (v["plugin"].toString() != juce::String(m_jadeProcessor.getProperties().name))
			return false;
		if (static_cast<int>(v["dataVersion"]) != 1)
			return false;

		const auto tokens = juce::StringArray::fromTokens(v["sysex"].toString(), " \t\r\n", "");
		synthLib::SysexBuffer sysex;
		for (const auto& t : tokens)
		{
			if (t.isNotEmpty())
				sysex.push_back(static_cast<uint8_t>(t.getHexValue32() & 0xff));
		}

		jadeLib::sysex::Dt1View view;
		if (!jadeLib::sysex::parseDT1(sysex, view) || view.dataLen != 0x5C)
			return false;

		_out.assign(view.data, view.data + 0x5C);
		return true;
	}

	bool Controller::isToneJson(const std::string& _json) const
	{
		std::vector<uint8_t> bytes;
		return parseToneJson(_json, bytes);
	}

	bool Controller::toneFromJson(const uint32_t _tone, const std::string& _json)
	{
		std::vector<uint8_t> bytes;
		if (!parseToneJson(_json, bytes))
			return false;
		sendToneBytes(_tone, bytes);
		return true;
	}

	Controller::ToneInfo Controller::getToneInfo(const uint32_t _tone) const
	{
		ToneInfo info;
		if (_tone >= 4)
			return info;

		// The wave group starts each tone block. Its waveform number spans two 7-bit SysEx bytes, MSB first.
		std::vector<uint8_t> wg;
		const auto addr = jadeLib::sysex::makeAddress(jadeLib::sysex::AreaTempPatch, 0, 0, 0) + 0x76 + _tone * 0x5C;
		{
			std::lock_guard lock(m_stateMutex);
			if (m_state.readBytes(addr, wg, 3) != 3)
				return info;
		}

		info.source = wg[0] & 0x03;

		// The MSB byte carries TWO high bits: the firmware's own pools put the
		// wave's bit 7 in the packed wave byte (so it lands in bit 0 here), while
		// the SR-JV cards' records put it in the separate group byte (bit 1).
		// The two never appear together, so either one means "+128".
		const auto msb = static_cast<uint8_t>((wg[1] & 0x01) | ((wg[1] >> 1) & 0x01));
		info.wave   = static_cast<uint16_t>((msb << 7) | (wg[2] & 0x7f));
		info.valid  = true;
		return info;
	}

	std::string Controller::getWaveText(const AudioPluginAudioProcessor& _processor, const uint8_t _source, const int _wave)
	{
		auto text = std::to_string(_wave + 1);
		const auto names = _processor.getWaveNames(_source);
		if (names && _wave >= 0 && static_cast<size_t>(_wave) < names->size() && !(*names)[_wave].empty())
			text += ' ' + (*names)[_wave];
		return text;
	}

	Controller::WaveNames Controller::getWaveNames(const uint8_t _source) const
	{
		return m_jadeProcessor.getWaveNames(_source);
	}

	const char* Controller::getEffectSwitchName(const uint32_t _idx)
	{
		return _idx < EffectSwitchCount ? g_fxSwitchNames[_idx] : "?";
	}

	bool Controller::getEffectSwitch(const uint32_t _idx) const
	{
		return _idx < EffectSwitchCount && getSystemByte(g_fxSwitchOffset[_idx], 1) != 0;
	}

	void Controller::setEffectSwitch(const uint32_t _idx, const bool _on)
	{
		if (_idx >= EffectSwitchCount)
			return;
		setSystemByte(g_fxSwitchOffset[_idx], _on ? 1 : 0);
	}
}
