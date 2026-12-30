#include "novadevice.h"

#include "novafrontpanel.h"
#include "novamiditypes.h"
#include "novatypes.h"

#include "dsp56kEmu/audio.h"

#include "synthLib/midiToSysex.h"

#include <algorithm>
#include <cstring>

namespace nova
{
	namespace
	{
		// A continuous controller reaches the firmware at most this often per channel and controller: 250 times a
		// second, what hardware controllers send. A host sends them as densely as it likes; the firmware takes about
		// 800 a second of the costly ones (pitch bend, parameter CCs), and beyond that its backlog delayed every note
		// behind it by tens of milliseconds and more (BUG-10371).
		constexpr uint32_t g_controllerIntervalFrames = g_samplerate / 250;

		// The two global dumps with default settings, accepted on any global channel: MIDI channel 1, tuned to 440 Hz, own
		// clock, full volume
		std::vector<uint8_t> createDefaultGlobals()
		{
			std::vector<uint8_t> dst;

			const auto add = [&dst](const SysexMessageType _type, std::vector<uint8_t> _settings)
			{
				// the favourites: a program bank and number for each of the 128
				for(uint8_t i = 0; i < 128; ++i)
				{
					_settings.push_back(0);
					_settings.push_back(i);
				}
				for(const auto b : {static_cast<uint8_t>(0xf0), Sysex::ManufacturerA, Sysex::ManufacturerB, Sysex::ManufacturerC, Sysex::NovaFamily,
					static_cast<uint8_t>(SysexByte::SynthSn2Rack), static_cast<uint8_t>(SysexByte::DeviceIdOmni), static_cast<uint8_t>(_type)})
					dst.push_back(b);
				dst.insert(dst.end(), _settings.begin(), _settings.end());
				dst.push_back(0xf7);
			};

			std::vector<uint8_t> main(16, 0);
			main[GlobalDumpOffset::MasterTune] = 0x40;
			main[4] = 0x7f;
			main[GlobalDumpOffset::ArpTransposeRefNote] = 60;
			main[GlobalDumpOffset::MidiClock] = static_cast<uint8_t>(PackedNRPN1::MIDIClockInternal);
			main[GlobalDumpOffset::MasterVolume] = 0x7f;
			add(SysexMessageType::GlobalDump, main);

			std::vector<uint8_t> ext(32, 0);
			ext[0] = 40;
			ext[GlobalExtDumpOffset::PedalSw3] = static_cast<uint8_t>(PackedNRPN113::PedalSw3PedalR);
			ext[13] = 95;
			ext[18] = 100;
			ext[GlobalExtDumpOffset::SysexTxDelay] = 110;
			ext[24] = ext[25] = ext[26] = ext[27] = 0x40;
			add(SysexMessageType::GlobalDumpExtended, ext);

			return dst;
		}

		std::vector<synthLib::SMidiEvent> toEvents(const std::vector<uint8_t>& _sysex)
		{
			synthLib::SysexBufferList messages;
			synthLib::MidiToSysex::splitMultipleSysex(messages, synthLib::SysexBuffer(_sysex.begin(), _sysex.end()));

			std::vector<synthLib::SMidiEvent> events;
			for(auto& m : messages)
				events.emplace_back(synthLib::MidiEventSource::Editor).sysex = std::move(m);
			return events;
		}
	}

	Device::Device(const synthLib::DeviceCreateParams& _params) : synthLib::Device(_params), m_hardware(_params.romData, _params.romName)
		, m_controllerThinner(g_controllerIntervalFrames, [this](const synthLib::SMidiEvent& _ev) { writePlayMidi(_ev); })
	{
		setPauseIdleVoiceDsps(!(_params.customData & CustomDataRunIdleVoiceDsps));

		// Default the per-part receive channels to the 1:1 mapping (part i on channel i).
		for(uint8_t i = 0; i < Sysex::PerfPartCount; ++i)
			m_partUserChannel[i] = i;

		// The editor presses keys with front panel frames, received on the audio thread (see sendMidi)
		m_onPanelButton.set(m_frontPanel.evButton, [this](const uint32_t _index, const bool _pressed)
		{
			pressKey(static_cast<KeyCode>(_index), _pressed);
		});

		// The mode LEDs tell the mode on every model, also where the LCD names a drum map instead of it: one of them is
		// lit, both are dark or both lit only while it changes. The LEDs come under the rack's key codes (see Mc)
		m_onPanelLeds.set(m_frontPanel.evLedMask, [this](const std::vector<bool>& _leds)
		{
			m_panelLeds = _leds;
			if(m_lcdMode >= 0 && m_panelLeds.size() >= KeyCodeCount)
			{
				m_panelLeds[KeyCode::KeyPerformance] = m_lcdMode != 0;
				m_panelLeds[KeyCode::KeyProgram] = m_lcdMode == 0;
			}

			const auto lit = [&](const KeyCode _key) { return static_cast<size_t>(_key) < m_panelLeds.size() && m_panelLeds[_key]; };
			const bool perf = lit(KeyCode::KeyPerformance);
			m_panelMode = perf == lit(KeyCode::KeyProgram) ? -1 : (perf ? 1 : 0);

			// The device may change the mode by itself, a ROM can start in performance mode for example
			if(m_panelMode >= 0 && !m_restorePending && !m_modeSwitchPending && m_state.isPerformanceMode() != perf)
			{
				m_state.setPerformanceMode(perf);
				rebuildChannelTranslator();
			}
		});

		loadInitialState();
	}

	Device::~Device() = default;

	void Device::loadInitialState()
	{
		if(!isValid() || m_hardware.getRom().hasFactoryPresets())
			return;

		auto state = createDefaultGlobals();

		std::vector<uint8_t> sounds;
		if(m_hardware.getRom().getOsPerformance(sounds))
		{
			state.insert(state.end(), sounds.begin(), sounds.end());

			// Program mode plays one of them, too. The fifth is one for the keyboard in every OS
			constexpr uint8_t part = 4;
			for(const auto& ev : toEvents(sounds))
			{
				const auto type = ev.sysex[SysexIndex::MessageType];
				if(type != static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer) && type != static_cast<uint8_t>(SysexMessageType::ProgramDumpExtended))
					continue;
				if(ev.sysex[SysexIndex::Buffer] != part)
					continue;
				const auto start = state.size();
				state.insert(state.end(), ev.sysex.begin(), ev.sysex.end());
				state[start + SysexIndex::Buffer] = static_cast<uint8_t>(SysexBuffer::AutoDetect);
			}
		}

		setState(state, synthLib::StateTypeGlobal);
	}

	float Device::getSamplerate() const
	{
		return g_samplerate;
	}

	bool Device::isValid() const
	{
		// Firmware that does not reach its idle screen in time leaves the hardware half built (see Hardware::Hardware).
		// Its audio pipeline was never set up, so the first processed block would wait forever.
		return m_hardware.isValid() && m_hardware.hasBooted();
	}

	bool Device::getState(std::vector<uint8_t>& _state, synthLib::StateType _type)
	{
		return m_state.getState(_state);
	}

	bool Device::getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType _type, const std::vector<synthLib::SMidiEvent>& _pendingMidi)
	{
		// What was sent since the last process() call and what waits in the sysex queue is part of what the user sees. Apply
		// it to a copy, the device itself gets it when it is processed
		auto state = m_state;
		auto translator = getMidiTranslator();

		synthLib::FrontPanelTransport frontPanel;
		baseLib::EventListener<uint32_t, bool> onButton(frontPanel.evButton, [&state](const uint32_t _index, const bool _pressed)
		{
			if(_pressed && (_index == KeyPerformance || _index == KeyProgram))
				state.setPerformanceMode(_index == KeyPerformance);
		});

		const auto apply = [&](const synthLib::SMidiEvent& _ev)
		{
			if(_ev.sysex.empty())
			{
				if((_ev.a & 0xf0) == synthLib::M_CONTROLCHANGE)
					state.applyControlChange(static_cast<uint8_t>(_ev.a & 0x0f), _ev.b, _ev.c);
				return;
			}

			if(synthLib::fp::isFrontPanel(_ev.sysex))
			{
				if(_ev.source == synthLib::MidiEventSource::Editor)
					frontPanel.receive(_ev.sysex);
				return;
			}

			// markers of a saved state are no MIDI
			if(_ev.sysex.size() >= 2 && _ev.sysex[1] == Sysex::InternalManufacturerId)
				return;

			state.receive(_ev);
			if(isPerformanceMainDump(_ev.sysex))
				state.invalidatePartPrograms();	// as in pumpSysex
		};

		for(const auto& ev : m_sysexQueue)
			apply(ev);

		std::vector<synthLib::SMidiEvent> translated;
		for(const auto& ev : _pendingMidi)
		{
			if(ev.type == synthLib::MidiEventType::TransportDiscontinuity || ev.type == synthLib::MidiEventType::HostTransport)
				continue;
			translated.clear();
			translator.process(translated, ev);
			for(const auto& e : translated)
				apply(e);
		}

		return state.getState(_state);
	}

	bool Device::setState(const std::vector<uint8_t>& _state, synthLib::StateType _type)
	{
		// A host may hand back the state it has just read: Logic does when it saves an AU preset (BUG-10540). The device
		// holds that state already, and replaying it - the mode key, then every dump - takes seconds, shows on the
		// display and can fail while the firmware is busy. Only a cache that may be stale (dirty) still restores.
		if(!m_state.isDirty())
		{
			std::vector<uint8_t> current;
			m_state.getState(current);
			if(current == _state)
				return true;
		}

		std::vector<synthLib::SMidiEvent> toDevice;
		if(!m_state.setState(toDevice, _state))
			return false;

		// Put the device in the saved mode, then reload the dumps into its edit buffers. The State cache already
		// holds the restored data so the editor sees it immediately (and dump requests are answered from cache)
		// even before the H8 catches up.
		//
		// The mode is switched by "pressing" the front-panel mode key (the firmware only registers a key it sees
		// held across several of its periodic panel scans). Crucially the dumps must NOT be fed yet: a restore
		// floods the H8 with sysex, and while it is busy parsing that flood it stops scanning the panel, so the
		// key press is missed and the device stays in the wrong mode (then rejecting the performance). So hold
		// the key here and STAGE the dumps; process() feeds them only after boot + a short un-flooded window has
		// let the mode actually switch. Verified headless (novaModeKeyTest): flood-immediately -> stuck in Prog +
		// "Data error"; a ~1.5s un-flooded window first -> the mode switches and the performance loads.
		//
		// NB: the key is pressed by process() (audio thread), NOT here. setState runs on the host's message
		// thread, and a front-panel write from there is not reliably seen by the H8's own thread (the audio
		// thread drives the H8 sync, so only writes from it have the needed happens-before). The manual UI mode
		// switch works precisely because it presses via the audio-thread front panel path (pressKey) - match it.

		m_restoreDumps.clear();
		m_restoreEdits.clear();

		// Anything still queued predates the state that replaces it (pumpSysex would send it on top).
		m_sysexQueue.clear();

		// The device powers up with memory protect ON; turn it off (staged first) so the firmware accepts the
		// staged dumps silently. Memory protect is a runtime toggle that is not part of the saved state.
		// Packed NRPN MSB 0 / LSB 1, data = MemoryProtectOff (mirrors the boot-time sequence in Mc).
		const auto stageCc = [this](const uint8_t _cc, const uint8_t _value)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.a = synthLib::M_CONTROLCHANGE;
			e.b = _cc;
			e.c = _value;
			m_restoreDumps.push_back(e);
		};
		stageCc(synthLib::MC_NRPNMSB, 0);
		stageCc(synthLib::MC_NRPNLSB, 1);
		stageCc(synthLib::MC_DATAENTRYMSB, static_cast<uint8_t>(PackedNRPN1::MemoryProtectOff));

		const bool hasFactoryData = m_hardware.getRom().hasFactoryPresets();
		m_setup = Setup::Done;
		m_setupGlobalsEnd = 0;
		if(!hasFactoryData)
		{
			// Without factory data the device has no settings yet, not even a MIDI channel. What comes in is stored for the
			// steps of m_setup, on any channel
			std::vector<synthLib::SMidiEvent> globals, performance, partPrograms, program;

			for(auto& e : toDevice)
			{
				e.sysex[SysexIndex::Channel] = static_cast<uint8_t>(SysexByte::DeviceIdOmni);

				switch(static_cast<SysexMessageType>(e.sysex[SysexIndex::MessageType]))
				{
				case SysexMessageType::GlobalDump:
				case SysexMessageType::GlobalDumpExtended:
					globals.push_back(std::move(e));
					break;
				case SysexMessageType::PerformanceDump:
					performance.push_back(prepareRemappedPerformance(e.sysex));
					break;
				case SysexMessageType::PerformanceArpDump:
				case SysexMessageType::PerformanceDumpExtended:
					performance.push_back(std::move(e));
					break;
				default:
					(e.sysex[SysexIndex::Buffer] < Sysex::PerfPartCount ? partPrograms : program).push_back(std::move(e));
				}
			}
			toDevice.clear();

			if(globals.empty())
				globals = toEvents(createDefaultGlobals());

			const auto stage = [this](const std::vector<synthLib::SMidiEvent>& _events)
			{
				m_restoreDumps.insert(m_restoreDumps.end(), _events.begin(), _events.end());
				return m_restoreDumps.size();
			};
			m_setup = Setup::Globals;
			m_setupSamples = 0;
			m_setupLcdSamples = 0;
			m_setupTries = 0;
			m_setupGlobalsBegin = m_restoreDumps.size();
			m_setupGlobalsEnd = stage(globals);
			stage(performance);
			m_setupPerformanceEnd = stage(partPrograms);
			m_setupProgramEnd = stage(program);
		}

		for(const auto& e : toDevice)
		{
			// The saved performance dump carries the user's channel layout; stage a consecutive-channel copy
			// (building the translator from it now, same as a live performance load).
			if(isPerformanceMainDump(e.sysex))
				m_restoreDumps.push_back(prepareRemappedPerformance(e.sysex));
			else
				m_restoreDumps.push_back(e);
		}

		// for a state without a performance
		rebuildChannelTranslator();

		// In performance mode the device's CURRENT edit part plays from its "current program" edit buffer,
		// which a buffer-N slot load (the program dumps above) does NOT refresh - so on restore the current
		// part reverts to whatever the edit buffer held (the leftover current program), losing edits made to
		// it. Re-send the current part's restored program into the edit buffer via AutoDetect (staged after
		// the performance dump, so the firmware's current part is already set). Verified with novaRomMap
		// "reload": fileorder reverts, fileorder + this AutoDetect resend preserves the edits. A device without factory data
		// gets its performance before its mode is reached, see m_setup.
		if(m_state.isPerformanceMode() && hasFactoryData)
		{
			const auto& perf = m_state.getPerfMain();
			constexpr size_t curPartOffset = Sysex::PerfDataStart + 18;	// performance header: current part
			if(perf.size() > curPartOffset)
			{
				const auto curPart = perf[curPartOffset];
				if(curPart < Sysex::PerfPartCount)
				{
					const auto stageToEditBuffer = [this](std::vector<uint8_t> _dump)
					{
						if(_dump.size() <= SysexIndex::Buffer)
							return;
						_dump[SysexIndex::Buffer] = static_cast<uint8_t>(SysexBuffer::AutoDetect);
						synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
						e.sysex.assign(_dump.begin(), _dump.end());
						m_restoreDumps.push_back(e);
					};
					stageToEditBuffer(m_state.getPartProgramMain(curPart));
					stageToEditBuffer(m_state.getPartProgramExt(curPart));
				}
			}
		}

		// Master volume (CC97) is reported in the global dump but the firmware treats it as a live
		// controller value, not a stored setting: loading the global dump does NOT restore the output
		// level, so after a restore the device plays too quietly until the knob is touched. Re-send it
		// explicitly from the restored global dump so the audible level matches the saved/displayed value.
		const auto& global = m_state.getGlobalMain();
		constexpr size_t masterVolIdx = nova::Sysex::GlobalDataStart + nova::GlobalDumpOffset::MasterVolume;
		if(global.size() > masterVolIdx)
			stageCc(static_cast<uint8_t>(MidiController::MasterVolumeLevel), global[masterVolIdx]);

		// The restore takes over the mode keys from a switch of the editor still in progress
		m_restorePending = true;
		m_modeSwitchPending = false;
		m_restoreDelaySamples = 0;
		m_modeTargetPerf = m_state.isPerformanceMode();
		m_restoreFeedIndex = 0;
		m_restoreFeedWaitSamples = 0;
		m_restoreFeedLcdMark = m_lcdChangeCount;

		return true;
	}

	uint32_t Device::getChannelCountIn()
	{
		return 2;
	}

	uint32_t Device::getChannelCountOut()
	{
		return 8;
	}

	bool Device::setDspClockPercent(uint32_t _percent)
	{
		return _percent == 100;
	}

	uint32_t Device::getDspClockPercent() const
	{
		return 100;
	}

	uint64_t Device::getDspClockHz() const
	{
		return 130 * 1000 * 1000;
	}

	void Device::process(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, const size_t _size, const std::vector<synthLib::SMidiEvent>& _midiIn, std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		_midiOut.clear();

		// Sample-accurate MIDI timing. The host gives each event a sample offset into the block (already
		// converted to the device sample rate by the resampler); we process audio up to that offset, inject
		// the event, then continue. This keeps timing tight regardless of host block size instead of bunching
		// every event at block start. Events arrive in offset order (host-sorted, order-preserved by the
		// resampler); an out-of-order one simply injects at the current position.
		auto& translator = getMidiTranslator();
		std::vector<synthLib::SMidiEvent> translated;

		size_t pos = 0;	// samples already processed within this block

		const auto processSegment = [&](const size_t _count)
		{
			if(_count == 0)
				return;

			synthLib::TAudioInputs in{};
			synthLib::TAudioOutputs out{};
			for(size_t c = 0; c < in.size(); ++c)
				in[c] = _inputs[c] ? _inputs[c] + pos : nullptr;
			for(size_t c = 0; c < out.size(); ++c)
				out[c] = _outputs[c] ? _outputs[c] + pos : nullptr;

			processAudio(in, out, _count);
			pos += _count;
		};

		for(const auto& ev : _midiIn)
		{
			// A transport marker is not MIDI: it has no status or data bytes, so handing it to sendMidi
			// would push a lone 0x00 into the H8's UART, completing whatever running-status message is
			// open there. The base implementation this override replaces filters them out, so do the same.
			// The host's transport comes with every block.
			if(ev.type == synthLib::MidiEventType::TransportDiscontinuity)
			{
				onTransportDiscontinuity(ev);
				continue;
			}
			if(ev.type == synthLib::MidiEventType::HostTransport)
			{
				onHostTransport(ev);
				continue;
			}

			const auto offset = std::min(static_cast<size_t>(ev.offset), _size);
			if(offset > pos)
				processSegment(offset - pos);

			m_controllerThinner.flush(frameCount32());

			translated.clear();
			translator.process(translated, ev);
			for(auto& e : translated)
				sendMidi(e, _midiOut);
		}

		processSegment(_size - pos);
		m_controllerThinner.flush(frameCount32());

		// Deferred state restore: feed the staged dumps only once the device has booted AND has had a short
		// un-flooded window for the mode-key press (setState) to register. Feeding earlier floods the H8 and
		// starves its periodic panel scan, so the mode never switches and the performance is rejected. Once the
		// dumps are fed (now in the switched mode) the held mode key is released.
		const auto secs = [](const double _s) { return static_cast<uint32_t>(g_samplerate * _s); };

		if(m_restorePending && m_hardware.hasBooted())
		{
			// A restore must (a) load the dumps and (b) put the device in the saved mode, which is done by
			// "pressing" a front-panel mode key. The catch: the host only starts running audio - so the H8 only
			// starts scanning the panel - at engine-start, when every instance fires up at once. That burst of
			// CPU contention + host startup MIDI starves a single timed key press (measured: a 2s hold there
			// never registered). So PULSE the mode key (it is idempotent - ProgMode always selects program,
			// PerfMode always performance) and keep pulsing until the device's own mode LEDs report the target
			// mode - exactly how the manual UI switch lands once things settle. The dumps load in either mode, so
			// feed them once, early. Give up after a generous timeout so a stuck restore can never pulse forever.
			const bool allFed = m_restoreFeedIndex >= m_restoreDumps.size();

			// Closed-loop feed, one dump at a time. The next only goes out once ours have drained (so the
			// firmware's receive ring holds at most one message) AND the firmware has visibly reacted to the
			// previous one - it narrates every dump it processes on its LCD. Handing the whole restore over at
			// once is open-loop: the rate limiter clocks it out at a fixed 31250 baud whether or not the
			// firmware is keeping up, and a busy one (several instances loading at once) overruns its
			// 2048-byte ring, loses a packet, and abandons the transfer with "Missing data packet" - leaving
			// the remaining parts silently on their old programs. The timeout covers dumps that draw nothing.
			const bool settingUp = m_setup != Setup::Done;

			auto feedEnd = m_restoreDumps.size();
			switch(m_setup)
			{
			case Setup::Done:				break;
			case Setup::Globals:
			case Setup::EnterPerformance:	feedEnd = m_setupGlobalsEnd; break;
			case Setup::Performance:
			case Setup::SelectProgram:		feedEnd = m_setupPerformanceEnd; break;
			case Setup::Program:			feedEnd = m_setupProgramEnd; break;
			}

			const bool modeReached = settingUp || !m_setupGlobalsEnd || inTargetMode() || m_restoreDelaySamples >= secs(10.0);
			const bool ready = m_restoreDelaySamples >= secs(1.0) && m_restoreFeedIndex < feedEnd && modeReached;

			if(ready)
			{
				const bool delivered = m_hardware.getMidi().pendingSysexBytes() == 0;
				const bool reacted = m_lcdChangeCount != m_restoreFeedLcdMark;
				const bool waitedLongEnough = m_restoreFeedWaitSamples >= secs(0.35);

				// Only sysex can overrun the firmware's receive ring, so only sysex waits for a reaction. A
				// controller change still waits for delivery though: the rate limiter drains non-sysex first,
				// so queueing one early would let it overtake the dump stream it is meant to follow.
				const bool needsReaction = !m_restoreDumps[m_restoreFeedIndex].sysex.empty();

				// It loses one of the global dumps if they come too fast, and the display starts to announce one long before it
				// is taken in
				const bool settled = m_setup != Setup::Globals || m_restoreFeedWaitSamples >= secs(0.5);

				if(delivered && settled && (!needsReaction || reacted || waitedLongEnough))
				{
					m_hardware.getMidi().writeMidi(m_restoreDumps[m_restoreFeedIndex++]);
					m_restoreFeedLcdMark = m_lcdChangeCount;
					m_restoreFeedWaitSamples = 0;
				}
				else
				{
					m_restoreFeedWaitSamples += static_cast<uint32_t>(_size);
				}
			}

			const bool timedOut = m_restoreDelaySamples >= secs(30.0);

			// Not "done" until the last dump has actually reached the device, not merely been queued.
			const bool fullyDelivered = allFed && m_hardware.getMidi().pendingSysexBytes() == 0;

			if((inTargetMode() && fullyDelivered && !settingUp) || timedOut)
			{
				setModeKey(false);
				m_restorePending = false;
				m_setup = Setup::Done;
				m_restoreDumps.clear();

				// The dumps leave program mode playing the single drum sound that buffer 9 holds. Select the map it
				// belongs to, now that everything else is loaded and the mode key is up (BUG-10448).
				if(!m_modeTargetPerf)
				{
					if(const auto drumMap = m_state.getDrumMap())
						selectDrumMap(*drumMap);
				}

				for(const auto& ev : m_restoreEdits)
					m_controllerThinner.write(ev, frameCount32());
				m_restoreEdits.clear();
			}
			else
			{
				// pressed for the first half of each ~0.8s cycle: a fresh press edge plus a held level each cycle
				// The setup presses the keys of the modes it goes through
				const bool press = !settingUp || m_setup == Setup::EnterPerformance || m_setup == Setup::SelectProgram;
				setModeKey(press && (m_restoreDelaySamples / secs(0.4)) % 2 == 0);
			}

			m_restoreDelaySamples += static_cast<uint32_t>(_size);

			if(settingUp && m_restoreFeedIndex >= feedEnd && m_hardware.getMidi().pendingSysexBytes() == 0)
				processSetup(static_cast<uint32_t>(_size));
		}
		else if(m_modeSwitchPending && m_hardware.hasBooted())
		{
			// A mode key of the editor, pulsed the same way. It is held at least as long as the editor holds a key, so
			// one pressed in the mode the device is already in still does what it does there: leave a menu for the main
			// screen. A switch that never shows gives up sooner than a restore, the editor's next sysex waits for it.
			if((inTargetMode() && m_modeSwitchSamples >= secs(0.12)) || m_modeSwitchSamples >= secs(10.0))
			{
				setModeKey(false);
				m_modeSwitchPending = false;
			}
			else
			{
				setModeKey((m_modeSwitchSamples / secs(0.4)) % 2 == 0);
			}

			m_modeSwitchSamples += static_cast<uint32_t>(_size);
		}

		readMidiOut(_midiOut);

		// An answer that never comes, to a request the firmware rejected, must not hold back everything after it for
		// good. Only silence counts, though. Until the request has been clocked out it still waits behind what was sent
		// before it - a performance with its programs alone takes 1.3 s - and a firmware that is sending its answer is
		// not late: every dump of it starts the count again (readMidiOut). Giving up on an answer in progress let the
		// next load into a firmware that reads nothing while it transmits: its receive ring overran ("Data error"),
		// the parts from the third on kept the programs they had, and the answer that came in after the load showed
		// the editor the performance before it (BUG-10403, BUG-10408).
		if(m_answerType)
		{
			if(m_hardware.getMidi().pendingSysexBytes())
				m_answerWaitSamples = 0;
			else
				m_answerWaitSamples += static_cast<uint32_t>(_size);

			if(m_answerWaitSamples >= g_samplerate * 6)
				m_answerType = 0;
		}
		pumpSysex(_midiOut);
	}

	void Device::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, const size_t _samples)
	{
		for (size_t c=0; c<getChannelCountIn(); ++c)
		{
			auto* source = _inputs[c];
			auto& dest = m_hardware.getAudioInputs()[c];

			for (size_t s = 0; s < _samples; ++s)
				dest[s] = dsp56k::sample2dsp<float>(source[s] * 0.25f);
		}

		m_hardware.processAudio(static_cast<uint32_t>(_samples));

		for (size_t c=0; c<getChannelCountOut(); ++c)
		{
			auto* dest = _outputs[c];
			auto& source = m_hardware.getAudioOutputs()[c];

			for (size_t s = 0; s < _samples; ++s)
				dest[s] = dsp56k::dsp2sample<float>(source[s]);
		}
	}

	bool Device::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response)
	{
		// Front panel frames (F0 7D ...) come from the editor. The same bytes from the host or a MIDI input are
		// dropped: they would press keys on the front panel (EMU-169). None reaches the firmware
		if(_ev.sysex.size() >= 3 && _ev.sysex[1] == Sysex::InternalManufacturerId)
		{
			if(_ev.source == synthLib::MidiEventSource::Editor)
				m_frontPanel.receive(_ev.sysex);
			return true;
		}

		// Dumps and dump requests are not timed play events; they are handled in order by pumpSysex.
		if(!_ev.sysex.empty())
		{
			m_sysexQueue.push_back(_ev);
			pumpSysex(_response);
			return true;
		}

		// A control/program change edits device state the cache cannot see as a dump. Apply the edit
		// to the cached dumps so getState (and dump requests) stay coherent; if it can't be applied
		// (unmapped param, dump not yet cached, or a program change that swaps the whole program),
		// mark the cache stale so the next request falls back to the H8.
		const auto status = static_cast<uint8_t>(_ev.a & 0xf0);
		bool isEdit = false;	// changes the sound a restore is loading
		if(status == synthLib::M_CONTROLCHANGE)
		{
			// Bank Select LSB 18-25 selects a drum map. In program mode, remember the channel: a restore selects it there
			const auto drumMapA = static_cast<uint8_t>(BankSelectLsb::DrumMapA);
			if(_ev.b == synthLib::MC_BANKSELECTLSB && _ev.c >= drumMapA && _ev.c < drumMapA + 8 && !m_state.isPerformanceMode())
				m_drumMapChannel = static_cast<uint8_t>(_ev.a & 0x0f);

			isEdit = m_state.applyControlChange(static_cast<uint8_t>(_ev.a & 0x0f), _ev.b, _ev.c);
			if(!isEdit)
				m_state.markDirty();
			isEdit |= _ev.b == synthLib::MC_BANKSELECTMSB || _ev.b == synthLib::MC_BANKSELECTLSB || _ev.b == synthLib::MC_DATAENTRYMSB;
		}
		else if(status == synthLib::M_PROGRAMCHANGE)
		{
			// A program change may swap the active performance. Marking the cache dirty forces the next
			// dump request to the H8; its performance dump (carrying the new user channels, not 1:1) is
			// then captured and rewritten by readMidiOut's isPerformanceOneToOne() check.
			m_state.markDirty();
			isEdit = true;
		}

		if(isEdit && m_restorePending)
		{
			m_restoreEdits.push_back(_ev);
			return true;
		}

		// Dense controller streams are thinned before they reach the H8, see g_controllerIntervalFrames
		m_controllerThinner.write(_ev, frameCount32());
		return true;
	}

	void Device::writePlayMidi(const synthLib::SMidiEvent& _ev)
	{
		// Stamp with the frame this event is due at, so the H8 only receives it once it reaches that
		// frame. Two parts to it:
		// - getTotalFrameCount() is the frame it was injected at: process() splits the block at each
		//   event's sample offset, so the frame count is already at that position. Releasing on that
		//   frame preserves the spacing between events instead of letting a batch collapse into one
		//   burst while the H8 catches up.
		// - getExtraLatencySamples() is the head start the Plugin layer hands us and *reports to the
		//   host*, which compensates for it. Every other device honours it (see mqLib/xtLib/virusLib);
		//   without delaying by it our real MIDI-to-output latency is short of the advertised one by
		//   blockSize * latencyBlocks, so notes land that much early. That error scales with the host
		//   block size, which is why it is minor live but ~85ms on a 4096-sample offline export.
		m_hardware.getMidi().writeMidi(_ev, static_cast<int64_t>(m_hardware.getTotalFrameCount() + getExtraLatencySamples()));
	}

	void Device::pumpSysex(std::vector<synthLib::SMidiEvent>& _response)
	{
		// A request the H8 answers makes it transmit for seconds - a performance comes back as eight programs plus
		// the performance - and the firmware reads no input while it does. A dump sent meanwhile piles up in its
		// 2048-byte receive ring and overruns it ("Data error", "Missing data packet"): a factory performance loaded
		// right after entering performance mode kept parts 3-8 on their old programs. So nothing queued after such a
		// request goes out before its answer is complete. Going strictly in order also keeps the cache right: the
		// answer describes the device before what is queued behind it, so it is cached first, not on top of that.
		while(!m_answerType && !m_sysexQueue.empty())
		{
			// Answer dump requests from the State cache when possible, bypassing the H8. State also
			// caches incoming dumps here (returning false so they are still forwarded to the device).
			const auto firstReply = _response.size();
			if(m_state.receive(_response, m_sysexQueue.front()))
			{
				synthLib::markReplies(_response, firstReply, m_sysexQueue.front().source);
				m_sysexQueue.pop_front();
				continue;
			}

			// Until a restored state has been fed to it, the H8 still holds the sounds from before: its answer to a
			// request would put those into the restored copy, and the restore would overwrite a dump sent now. So
			// whatever the copy cannot answer waits for the restore to finish. What follows a mode key of the editor
			// waits for the mode, a performance sent before would load into a device that plays programs (BUG-10496).
			if(m_restorePending || m_modeSwitchPending)
				break;

			const auto ev = std::move(m_sysexQueue.front());
			m_sysexQueue.pop_front();

			// A performance dump heading to the H8 (state restore, or a per-part channel edit) carries the user's
			// channel layout. Capture it, build the play-MIDI translator, and load a consecutive-channel copy into
			// the H8 so the editor can address parts 1:1.
			if(isPerformanceMainDump(ev.sysex))
			{
				writePerformanceToHardware(ev.sysex);
				// The firmware loads a program into every part from the performance's stored program numbers. The
				// cached part programs are the ones the previous performance played, so drop them - otherwise the
				// editor's next request is answered from here with parts that are no longer loaded, and the panel
				// keeps showing them until something else refreshes it (BUG-10333). A state restore does not pass
				// through here, its dumps are staged and fed straight to the hardware, so what it restored stays.
				m_state.invalidatePartPrograms();
				continue;
			}

			// Other dumps (the 0x1b/0x20 performance continuation, and an arrangement's 0x00/0x1e program dumps)
			// must reach the H8 as one in-order burst with the 0x05 main above - the receiver is a single
			// multi-packet state machine, so if the continuation is frame-delayed the H8 sits mid-message and any
			// stray packet that lands in that window is rejected out-of-sequence ("Missing data packet").
			m_hardware.getMidi().writeMidi(ev);

			m_answerType = answerFinalType(ev.sysex);
			m_answerRequester = ev.source;
			m_answerWaitSamples = 0;
		}
	}

	uint8_t Device::answerFinalType(const synthLib::SysexBuffer& _sysex)
	{
		// A request is the bare header (F0 + 7 header bytes + F7). Covers the ones the editor sends; the bulk
		// requests (banks, all programs) are left alone.
		if(_sysex.size() != Sysex::HeaderSize + 1 || !Sysex::isNovationHeader(_sysex.data(), _sysex.size()))
			return 0;

		using T = SysexMessageType;
		switch(static_cast<T>(_sysex[SysexIndex::MessageType]))
		{
		case T::SinglePerformanceRequest:	return static_cast<uint8_t>(T::PerformanceDumpExtended);
		case T::SingleProgramRequest:		return static_cast<uint8_t>(T::ProgramDumpExtended);
		case T::GlobalParametersRequest:	return static_cast<uint8_t>(T::GlobalDumpExtended);
		default:							return 0;
		}
	}

	void Device::pressKey(const KeyCode _key, const bool _pressed)
	{
		// The device holds a mode key itself until the mode has changed, the editor's release is not needed
		if(_key == KeyCode::KeyPerformance || _key == KeyCode::KeyProgram)
		{
			if(_pressed)
				switchMode(_key == KeyCode::KeyPerformance);
			return;
		}

		// The editor speaks SN2 (logical) key codes; map to this device's physical key matrix.
		const auto physicalKey = mapKeyCode(m_hardware.getRom().getDeviceType(), static_cast<uint8_t>(_key));
		m_hardware.getFrontPanel().setPressed(static_cast<KeyCode>(physicalKey), _pressed);
	}

	void Device::switchMode(const bool _performance)
	{
		// The firmware only takes a key it sees held across several of its panel scans, and the editor holds one for a
		// fixed time. It missed the press when the dumps sent right behind it kept it busy, or when press and release
		// came in one audio block, as after a stall of the host's audio thread: a performance loaded from the patch
		// manager then went into a device that stayed in program mode (BUG-10496). So the key is held by process(),
		// as a restore holds its own. During a restore it changes the mode the restore goes to: the restore would
		// otherwise switch back to the saved one behind the user's load.
		m_modeTargetPerf = _performance;
		if(!m_restorePending)
		{
			m_modeSwitchPending = true;
			m_modeSwitchSamples = 0;
		}

		// Track the program/performance mode flag from the mode buttons so it is part of the serialized state
		// (there is no mode flag in any device dump).
		m_state.setPerformanceMode(_performance);

		// Entering performance mode: restore the per-part channel translator from the last captured
		// layout. (If the cache answers the editor's performance request, the H8 won't re-send the dump,
		// so we must not rely on readMidiOut to rebuild it.) A fresh, non-1:1 performance fetched from
		// the H8 is still captured and rebuilds the translator in readMidiOut.
		rebuildChannelTranslator();
	}

	void Device::processSetup(const uint32_t _samples)
	{
		const auto secs = [](const double _s) { return static_cast<uint32_t>(g_samplerate * _s); };

		const auto next = [this](const Setup _step)
		{
			m_setup = _step;
			m_setupSamples = 0;
		};

		m_setupSamples += _samples;
		m_setupLcdSamples += _samples;
		if(m_setupLcdMark != m_lcdChangeCount)
		{
			m_setupLcdMark = m_lcdChangeCount;
			m_setupLcdSamples = 0;
		}
		const bool settled = m_setupSamples >= secs(0.5);
		const bool timedOut = m_setupSamples >= secs(5.0);

		switch(m_setup)
		{
		case Setup::Globals:
			if(settled)
				next(Setup::EnterPerformance);
			return;
		case Setup::EnterPerformance:
			if((settled && m_lcdMode == 1 && m_setupLcdSamples >= secs(0.4)) || timedOut)
				next(Setup::Performance);
			return;
		case Setup::Performance:
			if(settled)
				next(Setup::SelectProgram);
			return;
		case Setup::Program:
			if(settled)
			{
				next(Setup::Done);
				m_restoreDelaySamples = 0;	// the key of the saved mode has its turn now
			}
			return;
		case Setup::Done:
			return;
		case Setup::SelectProgram:
			break;
		}

		// The main screen has the program in its second line. The display is written letter by letter and shows mixtures of
		// the old and the new text, so it has to stay for a moment
		char bank = 0;
		int number = -1;
		const bool selected = m_setupLcdSamples >= secs(0.4) && m_lcdLastText.size() > Sysex::LcdColumns &&
			findDisplayedPatch(m_lcdLastText.substr(Sysex::LcdColumns), "Prog ", bank, number) && bank == 'A' && number == 0;

		// Without the global settings it does not listen to the selection. Send them again
		if(!selected && timedOut && m_setupTries < 2)
		{
			++m_setupTries;
			m_restoreFeedIndex = m_setupGlobalsBegin;
			m_restoreDelaySamples = 0;
			next(Setup::Globals);
			return;
		}

		if((settled && selected) || timedOut)
		{
			next(Setup::Program);
			return;
		}

		// It misses a selection that comes while it is busy, so repeat it, the program a while after its bank
		const auto send = [&](const double _at, const uint8_t _status, const uint8_t _b, const uint8_t _c)
		{
			const auto t = m_setupSamples % secs(1.5);
			if(t <= secs(_at) && t + _samples > secs(_at))
				m_hardware.getMidi().writeMidi({synthLib::MidiEventSource::Editor, _status, _b, _c});
		};
		send(0.8, synthLib::M_CONTROLCHANGE, synthLib::MC_BANKSELECTLSB, static_cast<uint8_t>(BankSelectLsb::ProgBankA));
		send(1.1, synthLib::M_PROGRAMCHANGE, 0, 0);
	}

	void Device::setModeKey(const bool _pressed)
	{
		// The other mode key is let go as well: a switch to it may still have been holding it
		const auto type = m_hardware.getRom().getDeviceType();
		const auto key = [type](const KeyCode _key) { return static_cast<KeyCode>(mapKeyCode(type, static_cast<uint8_t>(_key))); };

		const bool perf = m_setup == Setup::Done ? m_modeTargetPerf : (m_setup == Setup::EnterPerformance || m_setup == Setup::Performance);

		auto& panel = m_hardware.getFrontPanel();
		panel.setPressed(key(KeyCode::KeyPerformance), _pressed && perf);
		panel.setPressed(key(KeyCode::KeyProgram), _pressed && !perf);
	}

	bool Device::inTargetMode() const
	{
		return m_panelMode >= 0 && (m_panelMode != 0) == m_modeTargetPerf;
	}

	void Device::trackDrumMap(const std::string& _lcd)
	{
		// The main screen names what plays on its second line, every other screen changes nothing
		const std::string line = _lcd.substr(Sysex::LcdColumns);

		char bank;
		int number;
		if(findDisplayedPatch(line, "Drum ", bank, number) && bank >= 'a' && bank <= 'h')
			m_state.setDrumMap(State::DrumMap{static_cast<uint8_t>(bank - 'a'), static_cast<uint8_t>(number), m_drumMapChannel});
		else if(findDisplayedPatch(line, "Prog ", bank, number))
			m_state.setDrumMap({});
	}

	bool Device::trackLcdMode(const std::string& _lcd)
	{
		if(m_hardware.getRom().hasFactoryPresets() || _lcd.size() <= Sysex::LcdColumns)
			return false;

		const auto line = _lcd.substr(Sysex::LcdColumns);

		char bank;
		int number;
		int mode;
		if(findDisplayedPatch(line, "Perf ", bank, number))
			mode = 1;
		else if(findDisplayedPatch(line, "Prog ", bank, number) || findDisplayedPatch(line, "Drum ", bank, number))
			mode = 0;
		else
			return false;

		if(m_lcdMode == mode)
			return false;
		m_lcdMode = mode;
		return true;
	}

	void Device::selectDrumMap(const State::DrumMap _drumMap)
	{
		const auto channel = static_cast<uint8_t>(_drumMap.channel & 0x0f);
		const auto bank = static_cast<uint8_t>(static_cast<uint8_t>(BankSelectLsb::DrumMapA) + _drumMap.map);

		std::vector<synthLib::SMidiEvent> noResponse;
		sendMidi({synthLib::MidiEventSource::Editor, static_cast<uint8_t>(synthLib::M_CONTROLCHANGE | channel), synthLib::MC_BANKSELECTLSB, bank}, noResponse);
		sendMidi({synthLib::MidiEventSource::Editor, static_cast<uint8_t>(synthLib::M_PROGRAMCHANGE | channel), _drumMap.slot}, noResponse);
	}

	void Device::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		// Only what the H8 sends is looked at below. _midiOut already holds the answers the cache gave in this block:
		// the performance in one of those is not one the device holds, and taking it for one sent the performance just
		// loaded a second time.
		const auto firstFromH8 = _midiOut.size();
		m_hardware.getMidi().readMidi(_midiOut);

		bool modeLeds = false;	// the display shows another mode, and no LED frame says so

		const auto isDump = [](const synthLib::SMidiEvent& _e)
		{
			const auto& s = _e.sysex;
			return s.size() > SysexIndex::MessageType && Sysex::isNovationHeader(s.data(), s.size());
		};

		// Capture dumps the device emits (e.g. responses to a request) into the State cache so
		// subsequent identical requests can be answered without round-tripping through the H8.
		for(size_t i = firstFromH8; i < _midiOut.size(); ++i)
		{
			auto& e = _midiOut[i];

			// The last message of the answer being awaited: what is queued behind the request may go now. Any other
			// dump means the answer is still coming in.
			if(m_answerType && isDump(e))
			{
				e.replyTo = m_answerRequester;
				if(e.sysex[SysexIndex::MessageType] == m_answerType)
					m_answerType = 0;
				else
					m_answerWaitSamples = 0;
			}

			// the panel text, the IO DSP pushes it out as a front panel frame
			std::string lcd;
			const bool isLcd = getLcdText(e.sysex, lcd);

			// The mode LEDs, see m_onPanelLeds. They tell a restore or a switch of the editor when its key press has
			// landed, so it can stop pulsing.
			if(synthLib::fp::isFrontPanel(e.sysex) && e.sysex[synthLib::fp::g_typeIndex] == static_cast<uint8_t>(synthLib::fp::Type::LedMask))
			{
				m_frontPanel.receive(e.sysex);
				if(m_lcdMode >= 0)
				{
					std::vector<synthLib::SMidiEvent> corrected;
					synthLib::fp::sendLedMask(corrected, m_panelLeds);
					e = std::move(corrected.front());
				}
			}

			if(isLcd && trackLcdMode(lcd))
				modeLeds = true;

			// While a restore is in progress, any change to the panel text means the firmware got round to doing
			// something - which is what the closed-loop feed waits for before sending the next dump.
			if(isLcd && lcd != m_lcdLastText)
			{
				m_lcdLastText = lcd;
				++m_lcdChangeCount;
			}

			// A restore brings its own drum map. In performance mode the LCD shows the current part's, which the
			// performance itself carries.
			if(!m_restorePending && !m_state.isPerformanceMode() && isLcd)
				trackDrumMap(lcd);

			// Until a restored state has been fed to it, the H8 still holds the sounds from before (see pumpSysex). A
			// dump it sends meanwhile - an answer that was under way when the state was set - describes those, so it
			// must not reach the restored copy, the channel translator or the editor.
			if(m_restorePending && isDump(e))
				continue;

			if(isPerformanceMainDump(e.sysex))
			{
				if(isPerformanceOneToOne(e.sysex))
				{
					// The H8 is echoing the 1:1 mapping we already loaded; show the real (user) channels.
					restoreUserChannels(e.sysex);
					m_perfReinjectPending = false;
				}
				else
				{
					// A fresh performance the device holds (on boot, or selected on the unit) — its channels are
					// the user's real layout. Capture them, build the translator, and load a 1:1 copy into the H8.
					// The event keeps the real channels so the editor / cache / persisted state show the user layout.
					writePerformanceToHardware(e.sysex);
					// writePerformanceToHardware re-injects only the remapped 0x05 main. The firmware assembles a
					// performance from a three-packet sequence (0x05 -> 0x1B -> 0x20) tracked by a single shared
					// sysex state machine; with only the 0x05 sent it stalls awaiting the 0x1B. Forward the device's
					// own arp/ext (emitted right after, captured below) so the transfer completes and the state
					// machine returns to idle - otherwise a later program-into-part load is rejected with "Missing
					// data packet" because it arrives mid-(stalled-)performance-sequence.
					m_perfReinjectPending = true;
				}
			}
			else if(m_perfReinjectPending && isPerformanceContinuationDump(e.sysex))
			{
				m_hardware.getMidi().writeMidi(e);
				if(e.sysex[SysexIndex::MessageType] == static_cast<uint8_t>(SysexMessageType::PerformanceDumpExtended))
					m_perfReinjectPending = false;	// 0x20 ext is the final packet -> transfer complete
			}
			m_state.receive(e);
		}

		if(modeLeds && !m_panelLeds.empty())
		{
			std::vector<synthLib::SMidiEvent> frame;
			synthLib::fp::sendLedMask(frame, m_panelLeds);
			m_frontPanel.receive(frame.front().sysex);	// puts the mode into m_panelLeds
			frame.clear();
			synthLib::fp::sendLedMask(frame, m_panelLeds);
			_midiOut.push_back(std::move(frame.front()));
		}

		if(m_restorePending)
		{
			const auto fromH8 = _midiOut.begin() + static_cast<std::ptrdiff_t>(firstFromH8);
			_midiOut.erase(std::remove_if(fromH8, _midiOut.end(), isDump), _midiOut.end());
		}
	}

	bool Device::isPerformanceMainDump(const synthLib::SysexBuffer& _sysex)
	{
		constexpr size_t minSize = Sysex::PerfDataStart + Sysex::PerfHdrSize +
			Sysex::PerfPartSize * Sysex::PerfPartCount + 1;	// + F7 terminator
		return _sysex.size() >= minSize && _sysex.front() == 0xf0 && _sysex.back() == 0xf7 &&
			Sysex::isNovationHeader(_sysex.data(), _sysex.size()) &&
			_sysex[SysexIndex::Model] < 0x80 && Sysex::isValidModel(_sysex[SysexIndex::Model]) &&
			_sysex[SysexIndex::MessageType] == static_cast<uint8_t>(SysexMessageType::PerformanceDump);
	}

	bool Device::isPerformanceOneToOne(const synthLib::SysexBuffer& _perfDump)
	{
		for(uint8_t i = 0; i < Sysex::PerfPartCount; ++i)
		{
			const size_t idx = Sysex::PerfDataStart + Sysex::PerfHdrSize +
				static_cast<size_t>(i) * Sysex::PerfPartSize + PerfPartOffset::Channel;
			if(idx >= _perfDump.size() || _perfDump[idx] != i)
				return false;
		}
		return true;
	}

	bool Device::isPerformanceContinuationDump(const synthLib::SysexBuffer& _sysex)
	{
		// The two packets that follow a 0x05 performance main in the device's bundle: the arp/continuation
		// (0x1B, 25 bytes) and
		// the extended dump (0x20). Neither carries an internal per-part receive channel (those live only in the 0x05
		// main), so they are forwarded to the H8 verbatim, with no channel rewrite.
		if(_sysex.size() <= SysexIndex::MessageType || _sysex.front() != 0xf0 || _sysex.back() != 0xf7)
			return false;
		if(!Sysex::isNovationHeader(_sysex.data(), _sysex.size()) ||
			_sysex[SysexIndex::Model] >= 0x80 || !Sysex::isValidModel(_sysex[SysexIndex::Model]))
			return false;
		const auto mt = _sysex[SysexIndex::MessageType];
		return mt == static_cast<uint8_t>(SysexMessageType::PerformanceArpDump) ||
			mt == static_cast<uint8_t>(SysexMessageType::PerformanceDumpExtended);
	}

	void Device::rebuildChannelTranslator()
	{
		auto& tr = getMidiTranslator();
		tr.clear();

		// Program mode plays a single program; let incoming play MIDI pass through unremapped. The performance of
		// before is still known and a restore loads it too, but it does not play.
		if(!m_state.isPerformanceMode())
		{
			tr.reset();
			return;
		}

		for(uint8_t i = 0; i < Sysex::PerfPartCount; ++i)
		{
			const auto ch = m_partUserChannel[i];
			if(ch < 16)
			{
				tr.addTargetChannel(ch, i);
			}
			else
			{
				// Omni (16) receives on all channels; Global (17) follows the global channel, whose dump offset
				// is not reliably known here, so treat it as "all channels" too (a safe over-approximation).
				for(uint8_t c = 0; c < 16; ++c)
					tr.addTargetChannel(c, i);
			}
		}
	}

	synthLib::SMidiEvent Device::prepareRemappedPerformance(const synthLib::SysexBuffer& _perfDump)
	{
		const auto channelIdx = [](const uint8_t _part)
		{
			return Sysex::PerfDataStart + Sysex::PerfHdrSize +
				static_cast<size_t>(_part) * Sysex::PerfPartSize + PerfPartOffset::Channel;
		};

		// Capture the user's per-part receive channels, then (re)build the play-MIDI translator from them.
		for(uint8_t i = 0; i < Sysex::PerfPartCount; ++i)
		{
			const auto idx = channelIdx(i);
			m_partUserChannel[i] = idx < _perfDump.size() ? _perfDump[idx] : i;
		}
		rebuildChannelTranslator();

		// Rewrite to consecutive channels (part i on channel i) for the H8 so the editor can address each part.
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.sysex.assign(_perfDump.begin(), _perfDump.end());
		for(uint8_t i = 0; i < Sysex::PerfPartCount; ++i)
		{
			const auto idx = channelIdx(i);
			if(idx < e.sysex.size())
				e.sysex[idx] = i;
		}
		return e;
	}

	void Device::writePerformanceToHardware(const synthLib::SysexBuffer& _perfDump)
	{
		const auto e = prepareRemappedPerformance(_perfDump);

		// The firmware rejects stored-dump loads while memory protect is on (the power-up default).
		sendMemoryProtectOff();

		m_hardware.getMidi().writeMidi(e);
	}

	void Device::restoreUserChannels(synthLib::SysexBuffer& _perfDump) const
	{
		for(uint8_t i = 0; i < Sysex::PerfPartCount; ++i)
		{
			const size_t idx = Sysex::PerfDataStart + Sysex::PerfHdrSize +
				static_cast<size_t>(i) * Sysex::PerfPartSize + PerfPartOffset::Channel;
			if(idx < _perfDump.size())
				_perfDump[idx] = m_partUserChannel[i];
		}
	}

	void Device::sendMemoryProtectOff()
	{
		const auto sendCc = [this](const uint8_t _cc, const uint8_t _value)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.a = synthLib::M_CONTROLCHANGE;
			e.b = _cc;
			e.c = _value;
			m_hardware.getMidi().writeMidi(e);
		};
		sendCc(synthLib::MC_NRPNMSB, 0);
		sendCc(synthLib::MC_NRPNLSB, 1);
		sendCc(synthLib::MC_DATAENTRYMSB, static_cast<uint8_t>(PackedNRPN1::MemoryProtectOff));
	}
}
