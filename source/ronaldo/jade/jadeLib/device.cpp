#include "device.h"

#include <algorithm>
#include <cmath>
#include <future>

#include "firmwareHacks.h"
#include "jade.h"
#include "jadeSysex.h"
#include "sysexRemoteControl.h"
#include "jadetypes.h"
#include "romloader.h"

#include "synthLib/midiToSysex.h"

#include "synthLib/boardThread.h"

namespace jadeLib
{
	Device::Device(const synthLib::DeviceCreateParams& _params) : synthLib::Device(_params)
	{
		// The wave/sound ROMs are loaded (and de-scrambled) independently of the
		// firmware image; the device is invalid without them (see Jade).
		const WaveRom waveRom = RomLoader::findWaveRom();

		// Removable wave expansions: the hardware has one SR-JV slot and one PCM
		// card slot, so exactly one of each is fitted. _params.customData carries
		// both selections as indices into the name-sorted lists the host built
		// from the same scan, with an index past the list meaning "leave that
		// slot empty", beside the units of the stack and the FX flag (see
		// DeviceConfig). The host reboots the device with a new config to swap
		// cards or to change the stack.
		const auto config = DeviceConfig::unpack(_params.customData);

		std::vector<ExpansionRom> expansions;
		const auto files = RomLoader::findExpansionFiles();

		const uint32_t selectedSrjv = config.srjvCard;
		const uint32_t selectedPcm = config.pcmCard;

		uint32_t srjvIndex = 0;
		uint32_t pcmIndex = 0;

		for (const auto& f : files)
		{
			const bool isPcm = f.kind == ExpansionRom::Kind::PcmCard;
			const uint32_t index = isPcm ? pcmIndex++ : srjvIndex++;
			if (index != (isPcm ? selectedPcm : selectedSrjv))
				continue;

			auto e = RomLoader::loadExpansion(f);
			if (e.isValid())
				expansions.push_back(std::move(e));
		}

		// one set of ROMs for all units
		const auto roms = std::make_shared<const BoardRoms>(_params.romData, waveRom.getData(), expansions);

		// The FX plugin plays no notes, so it has no voices to gain
		m_audioInput = config.audioInput;
		const uint32_t units = m_audioInput || !roms->valid ? 1 : std::clamp(config.stackUnits, 1u, g_stackMaxUnits);

		// Every unit boots on its own, the headless factory reset in the Jade constructor: the followers on threads
		// of their own meanwhile, or a stack would take that many times longer to come up
		m_followers.resize(units - 1);
		std::vector<std::future<void>> boots;
		for (uint32_t i = 0; i < m_followers.size(); ++i)
		{
			boots.emplace_back(std::async(std::launch::async, [this, i, units, &roms]
			{
				m_followers[i].board.reset(new Jade(roms, Jade::Config{units, i + 2}));
			}));
		}
		m_jade.reset(new Jade(roms, Jade::Config{units, 1}));
		for (auto& boot : boots)
			boot.get();

		// The FX plugin: the input plays through the effects on two pinned voice lanes, see Jade::setAudioInputEnabled
		if (m_audioInput && m_jade->isValid())
			m_jade->setAudioInputEnabled(true);

		m_thread.reset(new synthLib::BoardThread<Jade>(*m_jade, "Jade"));

		static constexpr const char* threadNames[g_stackMaxUnits - 1] =
			{"Jade 2", "Jade 3", "Jade 4", "Jade 5", "Jade 6", "Jade 7", "Jade 8"};
		for (uint32_t i = 0; i < m_followers.size(); ++i)
			m_followers[i].thread.reset(new synthLib::BoardThread<Jade>(*m_followers[i].board, threadNames[i]));

		// Front-panel transport frames (F0 7D: Button/Rotary/RequestState) are
		// forwarded straight to the board as MIDI-in and consumed there, on the
		// worker thread, so they never touch the board from this (audio) thread.
	}

	Device::~Device()
	{
		// the threads before their boards
		m_followers.clear();
		m_thread.reset();
		m_jade.reset();
	}

	float Device::getSamplerate() const
	{
		return g_sampleRate;
	}

	bool Device::isValid() const
	{
		return m_jade && m_jade->isValid();
	}

	bool Device::getState(std::vector<uint8_t>& _state, synthLib::StateType /*_type*/)
	{
		return writeState(_state, m_inputGainStep.load(std::memory_order_relaxed));
	}

	bool Device::getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType /*_type*/,
		const std::vector<synthLib::SMidiEvent>& _pendingMidi)
	{
		// a turn of the Input knob the device has not processed yet, while the host does not process the plugin
		auto step = m_inputGainStep.load(std::memory_order_relaxed);
		for (const auto& e : _pendingMidi)
			SysexRemoteControl::parseInputGain(e.sysex, step);
		return writeState(_state, step);
	}

	bool Device::writeState(std::vector<uint8_t>& _state, const uint8_t _inputGainStep)
	{
		// Serialize the state mirror (jeLib-style). The mirror fills from every
		// dump passing through: setState restores, patch loads (sendMidi), and
		// the board's own publications (readMidiOut) — no board access happens
		// here, so this is safe to call from any thread while audio is running.
		//
		// Front-panel edits reach the mirror through Jade::emitTempPatch, which
		// the board republishes at a bounded live rate plus a trailing sync.
		// Reading the board directly from this thread instead would race the
		// worker (see jade-no-offline-state).
		std::vector<synthLib::SMidiEvent> results;
		m_state.createDumps(results);

		if (results.empty())
			return false;

		// Restore System before SetPlayMode because a System write can exit rhythm mode. Restore temporary records
		// after the mode frame because boot overwrites them. The FX input gain follows the records.
		std::vector<synthLib::SMidiEvent> modeFrame;
		SysexRemoteControl::sendSysexSetPlayMode(modeFrame, static_cast<uint8_t>(m_playMode));

		const auto append = [&_state](const synthLib::SysexBuffer& _s)
		{
			// NOTE: append — the Plugin layer prepends its own version header.
			_state.insert(_state.end(), _s.begin(), _s.end());
		};

		for (const auto& r : results)
		{
			if (sysex::isSystemDt1(r.sysex))
				append(r.sysex);
		}
		for (const auto& r : modeFrame)
			append(r.sysex);
		for (const auto& r : results)
		{
			if (!sysex::isSystemDt1(r.sysex))
				append(r.sysex);
		}

		// The Input knob, kept by the device itself, never by the board
		if (m_audioInput)
		{
			std::vector<synthLib::SMidiEvent> inputGain;
			SysexRemoteControl::sendSysexInputGain(inputGain, _inputGainStep);
			for (const auto& r : inputGain)
				append(r.sysex);
		}
		return true;
	}

	bool Device::setState(const std::vector<uint8_t>& _state, synthLib::StateType /*_type*/)
	{
		if (_state.empty())
			return false;

		synthLib::SysexBuffer stateBuf(_state.begin(), _state.end());
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, stateBuf);

		if (messages.empty())
			return false;

		// a whole device state without an InputGain frame (saved before the knob existed): the input at 0 dB
		bool fullState = false;
		bool hasInputGain = false;

		for (auto& message : messages)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Host);
			e.sysex = std::move(message);

			// for the device, not for the board
			uint8_t inputGainStep;
			if (SysexRemoteControl::parseInputGain(e.sysex, inputGainStep))
			{
				m_inputGainStep.store(inputGainStep, std::memory_order_relaxed);
				hasInputGain = true;
				continue;
			}

			// Pin the play mode from the blob's leading SetPlayMode frame for
			// the same reason the mirror is fed directly below: a frozen
			// plugin's getState() must round-trip it without any audio.
			uint8_t mode;
			if (SysexRemoteControl::parseSetPlayMode(e.sysex, mode) &&
			    mode <= static_cast<uint8_t>(fw::PlayMode::Rhythm))
			{
				m_playMode = static_cast<fw::PlayMode>(mode);
				fullState = true;
			}

			// Mirror it directly as well as queueing it for the device: a frozen
			// plugin is never processed, and the mirror has to survive a
			// getState() that follows a setState() without any audio in between.
			// The board itself only gets the restored mode's blocks (the mode
			// frame precedes the temps in the blob, so m_playMode is already
			// the target here) — see sysex::belongsToPlayMode.
			m_state.receive(e.sysex);
			if (sysex::belongsToPlayMode(e.sysex, m_playMode))
				m_midiIn.emplace_back(std::move(e));
		}

		if (fullState && !hasInputGain)
			m_inputGainStep.store(g_inputGainUnity, std::memory_order_relaxed);

		// the editor's FxInputGain parameter follows the restored value
		emitInputGain();

		return true;
	}

	void Device::emitInputGain()
	{
		if (m_audioInput)
			SysexRemoteControl::sendSysexInputGain(m_midiOut, m_inputGainStep.load(std::memory_order_relaxed));
	}

	uint32_t Device::getChannelCountIn()
	{
		return m_audioInput ? 2 : 0;
	}

	uint32_t Device::getChannelCountOut()
	{
		return g_channelCountOut;
	}

	bool Device::setDspClockPercent(uint32_t /*_percent*/)
	{
		return false;
	}

	uint32_t Device::getDspClockPercent() const
	{
		return 100;
	}

	uint64_t Device::getDspClockHz() const
	{
		return 10'000'000;
	}

	uint32_t Device::getInternalLatencyMidiToOutput() const
	{
		// The analog path's HF stage is a linear-phase FIR, so switching it on
		// delays the output by half its length. Reported so the host can
		// compensate; it is a handful of samples at the device rate.
		return m_jade ? m_jade->analogLatencySamples() : 0;
	}

	uint32_t Device::getInternalLatencyInputToOutput() const
	{
		return m_audioInput ? g_inputLatency + getInternalLatencyMidiToOutput() : 0;
	}

	void Device::setAnalogEmulation(const bool _enabled) const
	{
		if (m_jade)
			m_jade->setAnalogEmulation(_enabled);
		for (const auto& f : m_followers)
			f.board->setAnalogEmulation(_enabled);
	}

	bool Device::getAnalogEmulation() const
	{
		return m_jade && m_jade->getAnalogEmulation();
	}

	void Device::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		if (_midiOut.empty())
			std::swap(m_midiOut, _midiOut);
		else
			_midiOut.insert(_midiOut.end(), m_midiOut.begin(), m_midiOut.end());
		m_midiOut.clear();

		m_state.receive(_midiOut);
	}

	void Device::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, const size_t _samples)
	{
		const Jade::SampleFrame* input = nullptr;

		if (m_audioInput)
		{
			if (const auto step = m_inputGainStep.load(std::memory_order_relaxed); step != m_appliedInputGainStep)
			{
				m_appliedInputGainStep = step;
				const float db = (static_cast<float>(step) - static_cast<float>(g_inputGainUnity)) * g_inputGainStepDb;
				m_inputGain = std::pow(10.0f, db / 20.0f);
			}

			const float scale = g_inputScale * m_inputGain;
			const auto toWord = [scale](const float* _in, const size_t _i)
			{
				if (!_in)
					return 0;
				const float v = std::clamp(_in[_i] * scale, -8388608.0f, 8388607.0f);
				return static_cast<int32_t>(v);
			};

			m_input.resize(_samples);
			for (size_t i = 0; i < _samples; ++i)
				m_input[i] = {toWord(_inputs[0], i), toWord(_inputs[1], i)};
			input = m_input.data();
		}

		const auto count = static_cast<uint32_t>(_samples);
		const auto latency = getExtraLatencySamples();

		// A stack: every unit gets the block's MIDI at the same samples. The followers start on their workers,
		// this thread goes on with the first unit meanwhile
		for (auto& f : m_followers)
		{
			f.midiIn.assign(m_midiIn.begin(), m_midiIn.end());
			f.thread->begin(count, latency, f.midiIn);
		}

		const auto* frames = m_thread->process(count, latency, m_midiIn, m_midiOut, input);

		const float gain = (m_audioInput ? g_inputMakeupGain : 1.0f) / 131072.0f;

		for (size_t i = 0; i < _samples; ++i)
		{
			const auto& s = frames[i];
			_outputs[0][i] = static_cast<float>(s.first) * gain;
			_outputs[1][i] = static_cast<float>(s.second) * gain;
		}

		// The units' outputs are summed as a mixer would, each one plays its share of the notes
		for (auto& f : m_followers)
		{
			const auto* followerFrames = f.thread->finish(count, m_followerMidiOut);

			for (size_t i = 0; i < _samples; ++i)
			{
				const auto& s = followerFrames[i];
				_outputs[0][i] += static_cast<float>(s.first) * gain;
				_outputs[1][i] += static_cast<float>(s.second) * gain;
			}
		}
	}

	void Device::onTransportDiscontinuity(const synthLib::SMidiEvent& _ev)
	{
		m_midiIn.emplace_back(_ev);
	}

	bool Device::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& /*_response*/)
	{
		// The FX plugin's input lanes are EP voices 18/19: a note could take them over. Only the editor gets through,
		// and only with sysex (panel frames, patch loads), which never starts a voice
		if (m_audioInput && (_ev.sysex.empty() || _ev.source == synthLib::MidiEventSource::Host ||
			_ev.source == synthLib::MidiEventSource::Physical))
			return true;

		// The Input knob: applied here, the board never sees it. A RequestState (an editor that connects) gets it back
		// beside the LCD and the LEDs the board sends
		uint8_t inputGainStep;
		if (SysexRemoteControl::parseInputGain(_ev.sysex, inputGainStep))
		{
			m_inputGainStep.store(inputGainStep, std::memory_order_relaxed);
			return true;
		}
		if (SysexRemoteControl::isRequestState(_ev.sysex))
			emitInputGain();

		// An editor mode request passes through here; pin it so the next
		// getState() saves the mode the user switched to.
		uint8_t mode;
		const bool modeChanged = SysexRemoteControl::parseSetPlayMode(_ev.sysex, mode) &&
		    mode <= static_cast<uint8_t>(fw::PlayMode::Rhythm) &&
		    static_cast<fw::PlayMode>(mode) != m_playMode;
		if (modeChanged)
			m_playMode = static_cast<fw::PlayMode>(mode);

		// Forward everything to the board; it consumes the F0 7D transport
		// frames (panel input, state/temp-patch requests, UI augmentation) on
		// its own thread and feeds real MIDI to the firmware. Anything the
		// board publishes in response comes back through readMidiOut and lands
		// in the mirror there.
		m_midiIn.emplace_back(_ev);
		m_state.receive(_ev);

		// Boot restores the firmware's records for the new mode. Queue the session's temporary records after the
		// mode frame to restore its edits. A saved state already carries its records in that order.
		if (modeChanged)
		{
			std::vector<synthLib::SMidiEvent> dumps;
			m_state.createDumps(dumps);
			for (auto& d : dumps)
			{
				// Only restore this mode's temporary records. System or cross-mode writes can switch modes again.
				if (sysex::belongsToPlayMode(d.sysex, m_playMode) && !sysex::isSystemDt1(d.sysex))
					m_midiIn.emplace_back(std::move(d));
			}
		}

		return true;
	}
}
