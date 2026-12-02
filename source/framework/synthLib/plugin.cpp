#include "plugin.h"
#include "device.h"

#include <algorithm>
#include <cmath>
#include <chrono>

#include "baseLib/os.h"

using namespace synthLib;

namespace synthLib
{
	namespace
	{
		int64_t steadyMilliseconds()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		struct AudioCallbackActivity
		{
			std::atomic<int64_t>& timestamp;
			std::atomic<uint32_t>& active;
			AudioCallbackActivity(std::atomic<int64_t>& _timestamp, std::atomic<uint32_t>& _active)
				: timestamp(_timestamp), active(_active)
			{
				active.fetch_add(1, std::memory_order_acq_rel);
				timestamp.store(steadyMilliseconds(), std::memory_order_release);
			}
			~AudioCallbackActivity()
			{
				timestamp.store(steadyMilliseconds(), std::memory_order_release);
				active.fetch_sub(1, std::memory_order_acq_rel);
			}
		};
	}

	constexpr uint8_t g_stateVersion = 1;

	Plugin::Plugin(Device* _device, CallbackDeviceInvalid _callbackDeviceInvalid)
	: m_resampler(_device->getChannelCountIn(), _device->getChannelCountOut())
	, m_device(_device)
	, m_midiClock(*this)
	, m_deviceSamplerate(_device->getSamplerate())
	, m_callbackDeviceInvalid(std::move(_callbackDeviceInvalid))
	{
		std::vector<float> rates;
		m_device->getDynamicSamplerates(rates);
		m_resampler.prepareDeviceSamplerates(rates);
	}

	void Plugin::addMidiEvent(const SMidiEvent& _ev)
	{
		std::lock_guard lock(m_lockAddMidiEvent);

		if(m_midiInRingBuffer.full())
		{
			std::lock_guard l(m_lock);
			processMidiInEvent(m_midiInRingBuffer.pop_front());
		}
		m_midiInRingBuffer.push_back(_ev);
	}

	bool Plugin::setDspClockPercent(const uint32_t _percent)
	{
		std::lock_guard lock(m_lock);
		return m_device && m_device->setDspClockPercent(_percent);
	}

	bool Plugin::setPreferredDeviceSamplerate(const float _samplerate)
	{
		std::lock_guard lock(m_lock);

		const auto sr = m_device->getDeviceSamplerate(_samplerate, m_hostSamplerate);

		if(sr == m_deviceSamplerate)  // NOLINT(clang-diagnostic-float-equal)
			return true;

		if(!m_device->setSamplerate(sr))
			return false;

		m_deviceSamplerate = m_device->getSamplerate();
		m_resampler.setSamplerates(m_hostSamplerate, m_deviceSamplerate);

		updateDeviceLatency();
		return true;
	}

	void Plugin::setHostSamplerate(const float _hostSamplerate, const float _preferredDeviceSamplerate)
	{
		std::lock_guard lock(m_lock);

		m_deviceSamplerate = m_device->getDeviceSamplerate(_preferredDeviceSamplerate, _hostSamplerate);
		m_device->setSamplerate(m_deviceSamplerate);
		m_deviceSamplerate = m_device->getSamplerate();
		m_resampler.setSamplerates(_hostSamplerate, m_deviceSamplerate);

		m_hostSamplerate = _hostSamplerate;
		m_hostSamplerateInv = _hostSamplerate > 0 ? 1.0f / _hostSamplerate : 0.0f;

		updateDeviceLatency();
	}

	void Plugin::setResamplerMode(const Resampler::Mode _mode)
	{
		std::lock_guard lock(m_lock);
		m_resampler.setResamplerMode(_mode);
		updateDeviceLatency();
	}

	void Plugin::process(const TAudioInputs& _inputs, const TAudioOutputs& _outputs, size_t _count, const float _bpm,
		const double _ppqPos, const bool _isPlaying, const bool _hasPpqPosition, const HostLoop& _loop, const bool _nonRealtime)
	{
		AudioCallbackActivity activity(m_lastAudioCallback, m_activeAudioCallbacks);
		baseLib::setFlushDenormalsToZero();

		TAudioInputs inputs(_inputs);
		TAudioOutputs outputs(_outputs);

		for(size_t i=0; i<inputs.size(); ++i)
			inputs[i] = _inputs[i] ? _inputs[i] : getSilence(_count);

		for(size_t i=0; i<outputs.size(); ++i)
			outputs[i] = _outputs[i] ? _outputs[i] : getDummyBuffer(_count);

		std::lock_guard lock(m_lock);

		m_device->setNonRealtime(_nonRealtime);
		m_lastAudioBlockSize = _count;

		if(!m_device->isValid())
		{
			if(!m_deviceInvalidReported)
			{
				m_deviceInvalidReported = true;
				if(m_callbackDeviceInvalid)
					m_callbackDeviceInvalid(m_device);
			}

			for(auto* output : outputs)
				std::fill_n(output, _count, 0.0f);
			return;
		}

		// Firmware can change the device clock during a patch/state change. Switching the
		// resampler over means building new filter tables and prewarming them, which must not
		// happen on this thread, so only note it down here.
		const auto deviceRate = m_device->getSamplerate();
		if(deviceRate > 0 && deviceRate != m_deviceSamplerate)
			m_pendingDeviceSamplerate.store(deviceRate, std::memory_order_relaxed);

		m_clockJumps.clear();

		const auto discontinuity = updateTransport(_bpm, _ppqPos, _isPlaying, _hasPpqPosition, _count);
		if (discontinuity == TransportDiscontinuity::Seek)
			m_clockJumps.push_back({0, _ppqPos});
		if (discontinuity != TransportDiscontinuity::None)
		{
			SMidiEvent marker(MidiEventSource::Internal);
			marker.type = MidiEventType::TransportDiscontinuity;
			marker.transportGeneration = m_transportGeneration.fetch_add(1, std::memory_order_relaxed) + 1;

			// A very large host block can overflow the input ring and stage some of
			// that same block's events early. They belong to the new transport
			// generation, and the marker must still reach the device before them.
			for (auto& event : m_midiIn)
				stampTransportGeneration(event);
			m_midiIn.insert(m_midiIn.begin(), marker);
		}

		// Where the host is, for everything in the device that follows it, the arpeggiator for example. It goes first,
		// after a discontinuity marker, so that the device knows the position before the notes at the block start
		{
			SMidiEvent transport(MidiEventSource::Internal);
			transport.type = MidiEventType::HostTransport;
			transport.transport = {_ppqPos, _bpm, _isPlaying, _hasPpqPosition};
			const auto first = discontinuity != TransportDiscontinuity::None ? 1 : 0;
			stampTransportGeneration(*m_midiIn.insert(m_midiIn.begin() + first, transport));
		}

		processMidiInEvents();
		insertLoopWraps(_bpm, _ppqPos, _isPlaying, _hasPpqPosition, _count, _loop);
		processMidiClock(_bpm, _ppqPos, _isPlaying, _count);

		m_resampler.process(inputs, outputs, m_midiIn, m_midiOut, static_cast<uint32_t>(_count), 
			[&](const TAudioInputs& _ins, const TAudioOutputs& _outs, size_t _c, const ResamplerInOut::TMidiVec& _midiIn, ResamplerInOut::TMidiVec& _midiOut)
		{
			m_device->process(_ins, _outs, _c, _midiIn, _midiOut);
		});

		m_midiIn.clear();
	}

	size_t Plugin::serviceIdle(std::vector<SMidiEvent>& _midiOut, const std::function<bool()>& _canService)
	{
		using Clock = std::chrono::steady_clock;
		const auto deadline = Clock::now() + std::chrono::milliseconds(2);
		baseLib::setFlushDenormalsToZero();
		std::array<float, 64> silence{}, discard{};
		TAudioInputs inputs{};
		TAudioOutputs outputs{};
		inputs.fill(silence.data());
		outputs.fill(discard.data());
		size_t processed = 0, budget = 0;
		std::vector<SMidiEvent> sliceMidi, sliceMidiIn;
		sliceMidiIn.reserve(16);
		while (Clock::now() < deadline)
		{
			std::unique_lock lock(m_lock, std::try_to_lock);
			// A callback announces itself before taking this lock, and the grace
			// interval starts on completion. Large host blocks need a longer gap.
			if (!lock.owns_lock() || m_activeAudioCallbacks.load(std::memory_order_acquire) != 0
				|| (_canService && !_canService()) || !m_device || !m_device->isValid())
				break;
			const auto blockSize = std::max<size_t>(m_blockSize, m_lastAudioBlockSize);
			const auto blockMs = m_hostSamplerate > 0 ? 1000.0 * blockSize / m_hostSamplerate : 0.0;
			const auto graceMs = std::max<int64_t>(100, int64_t(std::ceil(3 * blockMs)));
			if (steadyMilliseconds() - m_lastAudioCallback.load(std::memory_order_acquire) < graceMs)
				break;
			if (!budget)
				budget = std::min<size_t>(2048, std::max<size_t>(1, size_t(m_device->getSamplerate() / 100)));
			if (processed >= budget)
				break;
			const auto samples = std::min<size_t>(silence.size(), budget - processed);
			if (m_midiIn.size() < 16)
				processMidiInEvents(16 - m_midiIn.size());
			const auto eventCount = std::min<size_t>(16, m_midiIn.size());
			sliceMidiIn.clear();
			for (size_t i = 0; i < eventCount; ++i)
			{
				sliceMidiIn.push_back(std::move(m_midiIn[i]));
				sliceMidiIn.back().offset = 0;
			}
			m_midiIn.erase(m_midiIn.begin(), m_midiIn.begin() + eventCount);
			// No host transport or outer resampler history is advanced. Device MIDI (LCD,
			// parameter replies) goes back to the controller on the message thread.
			m_device->process(inputs, outputs, samples, sliceMidiIn, sliceMidi);
			_midiOut.insert(_midiOut.end(), sliceMidi.begin(), sliceMidi.end());
			processed += samples;
		}
		return processed;
	}

	void Plugin::getMidiOut(std::vector<SMidiEvent>& _midiOut)
	{
		// setState() clears it on the host's thread
		std::lock_guard lock(m_lock);
		std::swap(_midiOut, m_midiOut);
		m_midiOut.clear();
	}

	bool Plugin::isValid() const
	{
		return m_device->isValid();
	}

	void Plugin::setDevice(Device* _device)
	{
		if(!_device)
			return;

		// Both locks at once, like setState() below takes them: holding m_lock alone here, setState() would wait for
		// m_lockAddMidiEvent while addMidiEvent() holds that one and waits for m_lock
		std::scoped_lock lock(m_lock, m_lockAddMidiEvent);

		std::vector<uint8_t> deviceState;
		getState(deviceState, StateTypeGlobal);

		_device->setResetOnTransport(m_device->getResetOnTransport());

		delete m_device;

		m_device = _device;
		m_deviceInvalidReported = false;

		m_device->setSamplerate(m_deviceSamplerate);
		if(!deviceState.empty())
			setState(deviceState);
		m_deviceSamplerate = m_device->getSamplerate();
		std::vector<float> rates;
		m_device->getDynamicSamplerates(rates);
		m_resampler.prepareDeviceSamplerates(rates);
		m_resampler.setSamplerates(m_hostSamplerate, m_deviceSamplerate);

		// MIDI clock has to send the start event again, some device find it confusing and do strange things if there isn't any
		if (m_midiClockEnabled)
			m_midiClock.restart();

		updateDeviceLatency();
	}

	bool Plugin::getState(std::vector<uint8_t>& _state, StateType _type)
	{
		// Hosts save and load on their own thread, usually while audio is running. Without the lock, the device's state
		// code and process() work on the same data at the same time
		std::lock_guard lock(m_lock);

		if(!m_device)
			return false;

		_state.push_back(g_stateVersion);
		_state.push_back(_type);

		// What the host or the editor sent since the last process() call still waits in the queue, but it is part of
		// the state already: a host that saves before it processes the plugin again would save without it
		processMidiInEvents();

		return m_device->getStateWithPendingMidi(_state, _type, m_midiIn);
	}

	bool Plugin::setState(const std::vector<uint8_t>& _state)
	{
		std::scoped_lock lock(m_lock, m_lockAddMidiEvent);

		if(!m_device)
			return false;

		if(_state.empty())
			return false;

		if(_state.size() < 2)
			return m_device->setStateFromUnknownCustomData(_state);

		const auto version = _state[0];

		if(version != g_stateVersion)
			return m_device->setStateFromUnknownCustomData(_state);

		const auto stateType = static_cast<StateType>(_state[1]);

		auto state = _state;
		state.erase(state.begin(), state.begin() + 2);

		const auto restored = m_device->setState(state, stateType);
		if (restored)
		{
			// Pending events belong to the previous state. New input waits for restore.
			m_midiInRingBuffer.clear();
			m_midiIn.clear();
			m_midiOut.clear();
			m_pendingSysexInput = {};
			m_resampler.clearMidi();
		}
		return restored;
	}
	void Plugin::insertMidiEvent(const SMidiEvent& _ev)
	{
		// Find the slot before inserting: stampTransportGeneration() only writes
		// transportGeneration, never offset, so the position does not depend on it. That lets the
		// event be copied into place once and stamped there, instead of copied into a local and
		// then again into the vector - this runs per clock tick on the audio thread.
		auto it = m_midiIn.end();

		if(!m_midiIn.empty() && m_midiIn.back().offset > _ev.offset)
		{
			it = m_midiIn.begin();
			while (it != m_midiIn.end() && it->offset <= _ev.offset)
				++it;
		}

		stampTransportGeneration(*m_midiIn.insert(it, _ev));
	}

	bool Plugin::setLatencyBlocks(uint32_t _latencyBlocks)
	{
		std::lock_guard lock(m_lock);

		if(m_extraLatencyBlocks == _latencyBlocks)
			return false;

		m_extraLatencyBlocks = _latencyBlocks;
		updateDeviceLatency();
		return true;
	}

	void Plugin::setMidiClockEnabled(bool _enabled)
	{
		if (m_midiClockEnabled == _enabled)
			return;

		m_midiClockEnabled = _enabled;

		if (_enabled)
			m_midiClock.restart();
	}

	void Plugin::processMidiClock(const float _bpm, const double _ppqPos, const bool _isPlaying, const size_t _sampleCount)
	{
		if (m_midiClockEnabled)
			m_midiClock.process(_bpm, _ppqPos, _isPlaying, _sampleCount, m_clockJumps);
	}

	float* Plugin::getDummyBuffer(size_t _minimumSize)
	{
		if(m_dummyBuffer.size() < _minimumSize)
			m_dummyBuffer.resize(_minimumSize);

		return m_dummyBuffer.data();
	}

	const float* Plugin::getSilence(const size_t _minimumSize)
	{
		if(m_silence.size() < _minimumSize)
			m_silence.resize(_minimumSize, 0.0f);

		return m_silence.data();
	}

	bool Plugin::applyPendingDeviceSamplerate()
	{
		const auto rate = m_pendingDeviceSamplerate.exchange(0.0f, std::memory_order_relaxed);

		if(rate <= 0.0f)
			return false;

		std::lock_guard lock(m_lock);

		if(rate == m_deviceSamplerate)
			return false;

		m_deviceSamplerate = rate;
		m_resampler.setDeviceSamplerate(rate);
		updateDeviceLatency();

		return true;
	}

	void Plugin::updateDeviceLatency()
	{
		if(m_blockSize <= 0 || m_hostSamplerate <= 0)
			return;

		const auto latency = static_cast<uint32_t>(std::ceil(static_cast<float>(m_blockSize * m_extraLatencyBlocks) * m_device->getSamplerate() * m_hostSamplerateInv));
		m_device->setExtraLatencySamples(latency);

		m_deviceLatencyMidiToOutput = static_cast<float>(m_device->getInternalLatencyMidiToOutput()) * m_hostSamplerate / m_device->getSamplerate();
		m_deviceLatencyInputToOutput = static_cast<float>(m_device->getInternalLatencyInputToOutput()) * m_hostSamplerate / m_device->getSamplerate();

		updateLatencies();
	}

	void Plugin::updateLatencies()
	{
		const auto blocks = m_blockSize * m_extraLatencyBlocks;
		const auto out = m_resampler.getOutputLatency();
		const auto in = m_resampler.getInputLatency();

		const auto round = [](const float _samples) { return static_cast<uint32_t>(std::lround(_samples)); };

		m_latencyMidiToOutput.store(blocks + round(m_deviceLatencyMidiToOutput + out), std::memory_order_relaxed);
		m_latencyInputToOutput.store(blocks + round(m_deviceLatencyInputToOutput + out + in), std::memory_order_relaxed);
	}

	void Plugin::processMidiInEvents(size_t _maxEvents)
	{
		while (_maxEvents-- && !m_midiInRingBuffer.empty())
		{
			const auto ev = m_midiInRingBuffer.pop_front();

			processMidiInEvent(ev);
		}
	}

	void Plugin::processMidiInEvent(const SMidiEvent& _ev)
	{
		if (_ev.type == MidiEventType::TransportDiscontinuity)
		{
			auto marker = _ev;
			marker.transportGeneration = m_transportGeneration.fetch_add(1, std::memory_order_relaxed) + 1;
			m_midiIn.push_back(std::move(marker));
			return;
		}

		// sysex might be sent in multiple chunks. Happens if coming from hardware.
		// Stamp in place after copying, including file-player SysEx that opted
		// into cancellation when its song changes.
		if (!_ev.sysex.empty())
		{
			const bool isComplete = _ev.sysex.front() == M_STARTOFSYSEX && _ev.sysex.back() == M_ENDOFSYSEX;

			if (isComplete)
			{
				m_midiIn.push_back(_ev);
				stampTransportGeneration(m_midiIn.back());
				return;
			}

			const bool isStart = _ev.sysex.front() == M_STARTOFSYSEX && _ev.sysex.back() != M_ENDOFSYSEX;
			const bool isEnd = _ev.sysex.front() != M_STARTOFSYSEX && _ev.sysex.back() == M_ENDOFSYSEX;

			if (isStart)
			{
				m_pendingSysexInput = _ev;
				return;
			}

			if (!m_pendingSysexInput.sysex.empty())
			{
				m_pendingSysexInput.sysex.insert(m_pendingSysexInput.sysex.end(), _ev.sysex.begin(), _ev.sysex.end());

				if (isEnd)
				{
					m_midiIn.push_back(m_pendingSysexInput);
					stampTransportGeneration(m_midiIn.back());
					m_pendingSysexInput.sysex.clear();
				}
			}

			// The chunk has been folded into m_pendingSysexInput, and the whole message pushed if this
			// was its last piece. Falling through used to push the raw fragment as well, so the device
			// got headless slices of the dump on top of the reassembled message. A fragment with no
			// start before it is garbage to the firmware's parser too, so it is dropped the same way.
			return;
		}

		m_midiIn.push_back(_ev);
		stampTransportGeneration(m_midiIn.back());
	}

	void Plugin::stampTransportGeneration(SMidiEvent& _event) const
	{
		if (isTransportBound(_event))
			_event.transportGeneration = m_transportGeneration.load(std::memory_order_relaxed);
	}

	TransportDiscontinuity Plugin::updateTransport(const float _bpm, const double _ppqPos, const bool _isPlaying,
		const bool _hasPpqPosition, const size_t _sampleCount)
	{
		TransportDiscontinuity result = TransportDiscontinuity::None;
		if (m_transportInitialized)
		{
			if (_isPlaying != m_lastIsPlaying)
				result = _isPlaying ? TransportDiscontinuity::Start : TransportDiscontinuity::Stop;
			else if (_isPlaying && _hasPpqPosition && m_lastHasPpqPosition &&
				_bpm > 0.0f && m_lastBpm > 0.0f && m_hostSamplerate > 0.0f)
			{
				const auto expected = static_cast<double>(m_lastSampleCount) * static_cast<double>(m_lastBpm) /
					(60.0 * static_cast<double>(m_hostSamplerate));

				// The position does not have to move as fast as the tempo says. A tracker stretches its timeline
				// instead: OpenMPT plays a pattern delay or swing by moving it slower or faster, down to standing
				// still. So a jump is a move back, by more than 5 ms at 120 BPM for float jitter, or a move
				// forward that no stretch of the block explains. That catches seeks, loop wraps and bounce
				// restarts. A forward seek by less than a quarter note passes, the host's notes carry on there
				const auto isJumpFrom = [&](const double _from)
				{
					const auto moved = _ppqPos - _from;
					return moved < -0.01 || moved > 2.0 * expected + 0.25;
				};

				// A wrap already placed in the last block is not a jump. Should the host not have taken it after
				// all, a second marker would only cut the notes again, so a straight run passes as well.
				if (isJumpFrom(m_lastPpqPos) && isJumpFrom(m_lastPpqPos - m_loopWrapPpq))
					result = TransportDiscontinuity::Seek;
			}
		}

		m_transportInitialized = true;
		m_lastIsPlaying = _isPlaying;
		m_lastBpm = _bpm;
		m_lastPpqPos = _ppqPos;
		m_lastHasPpqPosition = _hasPpqPosition;
		m_lastSampleCount = _sampleCount;
		m_loopWrapPpq = 0.0;
		return result;
	}

	void Plugin::insertLoopWraps(const float _bpm, const double _ppqPos, const bool _isPlaying,
		const bool _hasPpqPosition, const size_t _sampleCount, const HostLoop& _loop)
	{
		const auto length = _loop.ppqEnd - _loop.ppqStart;

		if (!_loop.active || !_isPlaying || !_hasPpqPosition || _bpm <= 0.0f || m_hostSamplerate <= 0.0f || length <= 0.0)
			return;

		// Only a position inside the loop goes back at its end. The tolerance is the one updateTransport() allows
		if (_ppqPos < _loop.ppqStart - 0.01 || _ppqPos >= _loop.ppqEnd)
			return;

		const auto samplesPerQuarter = 60.0 * static_cast<double>(m_hostSamplerate) / static_cast<double>(_bpm);
		const auto loopSamples = length * samplesPerQuarter;

		// A loop shorter than a sample cannot be told apart from standing still
		if (loopSamples < 1.0)
			return;

		// A wrap on the last sample or later is the next block's start, updateTransport() catches it there
		for (auto wrapAt = (_loop.ppqEnd - _ppqPos) * samplesPerQuarter; wrapAt < static_cast<double>(_sampleCount); wrapAt += loopSamples)
		{
			// The host puts the first event of the new pass on the wrap sample rounded either way. One sample early
			// keeps it behind the marker, while all an event of the old pass there can be is the note-off at its end
			const auto offset = std::max(0, static_cast<int>(std::lround(wrapAt)) - 1);

			SMidiEvent marker(MidiEventSource::Internal);
			marker.type = MidiEventType::TransportDiscontinuity;
			marker.transportGeneration = m_transportGeneration.fetch_add(1, std::memory_order_relaxed) + 1;
			marker.offset = offset;

			for (auto& event : m_midiIn)
			{
				if (event.offset >= offset && event.type != MidiEventType::TransportDiscontinuity)
					stampTransportGeneration(event);
			}

			const auto it = std::find_if(m_midiIn.begin(), m_midiIn.end(), [offset](const SMidiEvent& _event)
			{
				return _event.offset >= offset && _event.type != MidiEventType::TransportDiscontinuity;
			});
			const auto markerIt = m_midiIn.insert(it, marker);

			// Where the host is from there on, the start of the loop, so that the arpeggiator follows the wrap on its
			// sample and not with the next block
			SMidiEvent transport(MidiEventSource::Internal);
			transport.type = MidiEventType::HostTransport;
			transport.transport = {_loop.ppqStart - (wrapAt - offset) / samplesPerQuarter, _bpm, true, true};
			transport.offset = offset;
			stampTransportGeneration(transport);
			m_midiIn.insert(markerIt + 1, transport);
			m_clockJumps.push_back({static_cast<uint32_t>(offset), transport.transport.ppqPos});

			m_loopWrapPpq += length;
		}
	}

	void Plugin::setBlockSize(const uint32_t _blockSize)
	{
		std::lock_guard lock(m_lock);
		m_blockSize = _blockSize;
		updateDeviceLatency();
	}

	uint32_t Plugin::getLatencyMidiToOutput() const
	{
		return m_latencyMidiToOutput.load(std::memory_order_relaxed);
	}

	uint32_t Plugin::getLatencyInputToOutput() const
	{
		return m_latencyInputToOutput.load(std::memory_order_relaxed);
	}
}
