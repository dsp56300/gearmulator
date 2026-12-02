#include "device.h"

#include "audioTypes.h"

#include "dsp56kBase/logging.h"

#include <algorithm>
#include <cmath>

namespace synthLib
{
	namespace
	{
		// The time a firmware may take to start its answer or to send its next part. A JP-8000 answers an RQ1 about a
		// second after a state load, with a DT1 per block 130 to 210 ms apart
		constexpr float g_replyTimeoutSeconds = 3.0f;
	}

	Device::Device(const DeviceCreateParams& _params) : m_createParams(_params)  // NOLINT(modernize-pass-by-value) dll transition, do not mess with the input data
	{
	}
	Device::~Device() = default;

	const std::vector<SMidiEvent>& Device::bridgeProcess(const TAudioInputs& _inputs, const TAudioOutputs& _outputs, const size_t _size, const std::vector<SMidiEvent>& _midiIn)
	{
		process(_inputs, _outputs, _size, _midiIn, m_bridgeMidiOut);
		return m_bridgeMidiOut;
	}

	const std::vector<uint8_t>& Device::bridgeGetState(const StateType _type)
	{
		m_bridgeState.clear();
		getState(m_bridgeState, _type);
		return m_bridgeState;
	}

	const std::vector<float>& Device::bridgeGetSupportedSamplerates()
	{
		m_bridgeSupportedSamplerates.clear();
		getSupportedSamplerates(m_bridgeSupportedSamplerates);
		return m_bridgeSupportedSamplerates;
	}

	const std::vector<float>& Device::bridgeGetPreferredSamplerates()
	{
		m_bridgePreferredSamplerates.clear();
		getPreferredSamplerates(m_bridgePreferredSamplerates);
		return m_bridgePreferredSamplerates;
	}

	void Device::dummyProcess(const uint32_t _numSamples)
	{
		std::vector<float> buf;
		buf.resize(_numSamples);
		const auto ptr = buf.data();

		const TAudioInputs in = {ptr, ptr, nullptr, nullptr};//, nullptr, nullptr, nullptr, nullptr};
		const TAudioOutputs out = {ptr, ptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

		std::vector<SMidiEvent> midi;

		process(in, out, _numSamples, midi, midi);
	}

	void Device::runSilent(const size_t _samples, const TAudioOutputs& _outputs)
	{
		// in blocks, the outputs moving along; a null output stays null
		constexpr size_t kBlock = 256;
		m_silence.assign(kBlock, 0.0f);
		const TAudioInputs inputs = {m_silence.data(), m_silence.data(), nullptr, nullptr};

		for (size_t done = 0; done < _samples; done += kBlock)
		{
			TAudioOutputs outputs{};
			for (size_t c = 0; c < outputs.size(); ++c)
				outputs[c] = _outputs[c] ? _outputs[c] + done : nullptr;
			processAudio(inputs, outputs, std::min(kBlock, _samples - done));
		}
	}

	void Device::resetForPlay(const TAudioOutputs& _outputs)
	{
		m_fadeLength = static_cast<size_t>(static_cast<double>(kResetFadeMs) * getSamplerate() / 1000.0);
		m_fadePos = 0;
		m_renderedFade = isNonRealtime();
		if (!m_renderedFade)
		{
			// Measure the jump caused by the reset with one silent frame. The first sample of new input
			// then comes through at its own level, even when it starts with a transient.
			resetOnTransport();
			float silence = 0.0f;
			TAudioInputs inputs{};
			inputs.fill(&silence);
			TAudioOutputs outputs{};
			for (size_t c = 0; c < outputs.size(); ++c)
				outputs[c] = _outputs[c] ? &m_fadeOffset[c] : nullptr;
			processAudio(inputs, outputs, 1);
			for (size_t c = 0; c < outputs.size(); ++c)
				m_fadeOffset[c] = outputs[c] ? m_lastOutput[c] - m_fadeOffset[c] : 0.0f;
			return;
		}

		// Offline rendering can capture the outgoing tail and settle the firmware before playback.
		m_fade.assign(m_fadeLength * m_fadeOutputs.size(), 0.0f);
		TAudioOutputs fade{};
		for (size_t c = 0; c < fade.size(); ++c)
		{
			m_fadeOutputs[c] = _outputs[c] != nullptr;
			fade[c] = m_fadeOutputs[c] ? m_fade.data() + c * m_fadeLength : nullptr;
		}
		runSilent(m_fadeLength, fade);

		resetOnTransport();

		// what the clear left in the working memory dies away on its own, in silence, at full speed
		const auto settle = static_cast<size_t>(static_cast<double>(getResetOnTransportSettleMs()) * getSamplerate() / 1000.0);
		m_settle.assign(256, 0.0f);
		TAudioOutputs scratch{};
		for (size_t c = 0; c < scratch.size(); ++c)
			scratch[c] = _outputs[c] ? m_settle.data() : nullptr;
		for (size_t done = 0; done < settle; done += m_settle.size())
			runSilent(std::min(m_settle.size(), settle - done), scratch);

		resetOnTransportSettled();
	}

	void Device::mixResetFade(const TAudioOutputs& _outputs, const size_t _size)
	{
		const auto count = std::min(_size, m_fadeLength - m_fadePos);
		for (size_t c = 0; c < _outputs.size(); ++c)
		{
			if (!_outputs[c] || (m_renderedFade && !m_fadeOutputs[c]))
				continue;
			for (size_t i = 0; i < count; ++i)
			{
				const auto pos = m_fadePos + i;
				const auto gain = 0.5f + 0.5f * std::cos(3.14159265f * static_cast<float>(pos) / static_cast<float>(m_fadeLength));
				const float tail = m_renderedFade ? m_fade[c * m_fadeLength + pos] : m_fadeOffset[c];
				_outputs[c][i] += gain * tail;
			}
		}
		m_fadePos += count;
	}

	void Device::process(const TAudioInputs& _inputs, const TAudioOutputs& _outputs, const size_t _size, const std::vector<SMidiEvent>& _midiIn, std::vector<SMidiEvent>& _midiOut)
	{
		_midiOut.clear();

		const auto& midiIn = arpeggiate(_midiIn, _size);

		// Playback starts with this block: a discontinuity marker on its first sample, and behind it the host's
		// transport playing while it did not before. Stop, a seek and a loop wrap leave the tails ringing
		bool start = false;
		bool marker = false;
		for (const auto& ev : midiIn)
		{
			if (ev.type == MidiEventType::TransportDiscontinuity)
			{
				marker = true;
			}
			else if (ev.type == MidiEventType::HostTransport)
			{
				start = start || (marker && !m_hostPlaying && ev.transport.isPlaying);
				m_hostPlaying = ev.transport.isPlaying;
				marker = false;
			}
		}

		if (start && getResetOnTransport() && canResetOnTransport())
			resetForPlay(_outputs);

		for (const auto& ev : midiIn)
		{
			if (ev.type == MidiEventType::TransportDiscontinuity)
			{
				onTransportDiscontinuity(ev);
				continue;
			}

			if (ev.type == MidiEventType::HostTransport)
			{
				onHostTransport(ev);
				continue;
			}

			m_translatorOut.clear();

			m_midiTranslator.process(m_translatorOut, ev);

			for(auto & e : m_translatorOut)
			{
				if (e.sysex.empty())
				{
					sendMidi(e, _midiOut);
					continue;
				}

				// requests are SysEx, what a device answers to one right away is its reply
				const auto first = _midiOut.size();
				sendMidi(e, _midiOut);
				markReplies(_midiOut, first, e.source);
			}
		}

		processAudio(_inputs, _outputs, _size);

		if (m_fadePos < m_fadeLength)
			mixResetFade(_outputs, _size);

		if (_size && canResetOnTransport())
		{
			for (size_t c = 0; c < _outputs.size(); ++c)
				m_lastOutput[c] = _outputs[c] ? _outputs[c][_size - 1] : 0.0f;
		}

		readMidiOut(_midiOut);

		markExpectedReplies(_midiOut, _size);

		m_numSamplesProcessed += static_cast<uint32_t>(_size);
	}

	void Device::parseMidiOutBytes(std::vector<SMidiEvent>& _midiOut)
	{
		m_midiOutParser.write(m_midiOutBytes);
		m_midiOutBytes.clear();
		m_midiOutParser.getEvents(_midiOut);
	}

	void Device::expectReply(const MidiEventSource _requester, ReplyMatcher _matcher)
	{
		m_expectedReplies.push_back({_requester, std::move(_matcher), getReplyTimeoutSamples()});
	}

	void Device::markExpectedReplies(std::vector<SMidiEvent>& _midiOut, const size_t _size)
	{
		if (m_expectedReplies.empty())
			return;

		for (auto& e : _midiOut)
		{
			// what the device answered in C++ is a reply already
			if (e.sysex.empty() || e.replyTo != MidiEventSource::Unknown)
				continue;

			for (auto it = m_expectedReplies.begin(); it != m_expectedReplies.end(); ++it)
			{
				const auto match = it->matcher(e);

				if (match == ReplyMatch::None)
					continue;

				e.replyTo = it->requester;

				if (match == ReplyMatch::Complete)
					m_expectedReplies.erase(it);
				else
					it->samplesLeft = getReplyTimeoutSamples();
				break;
			}
		}

		const auto samples = static_cast<uint32_t>(_size);

		m_expectedReplies.erase(std::remove_if(m_expectedReplies.begin(), m_expectedReplies.end(), [samples](ExpectedReply& _r)
		{
			if (_r.samplesLeft <= samples)
				return true;
			_r.samplesLeft -= samples;
			return false;
		}), m_expectedReplies.end());
	}

	uint32_t Device::getReplyTimeoutSamples() const
	{
		return static_cast<uint32_t>(getSamplerate() * g_replyTimeoutSeconds);
	}

	const std::vector<SMidiEvent>& Device::arpeggiate(const std::vector<SMidiEvent>& _midiIn, const size_t _size)
	{
		if (!hasArpeggiators())
			return _midiIn;

		m_arpMidi.assign(_midiIn.begin(), _midiIn.end());
		m_arpOut.clear();

		processArpeggiators(m_arpMidi, m_arpOut, static_cast<uint32_t>(_size));

		// What the arpeggiators play goes in by its offset, after what is there at the same offset already
		for (const auto& ev : m_arpOut)
		{
			auto it = m_arpMidi.end();

			if (!m_arpMidi.empty() && m_arpMidi.back().offset > ev.offset)
			{
				it = m_arpMidi.begin();
				while (it != m_arpMidi.end() && it->offset <= ev.offset)
					++it;
			}

			m_arpMidi.insert(it, ev);
		}

		return m_arpMidi;
	}

	void Device::setExtraLatencySamples(const uint32_t _size)
	{
		constexpr uint32_t maxLatency = 16384;  // must match Audio::RingBufferSize / 2 in dsp56kEmu

		m_extraLatency = std::min(_size, maxLatency);

		LOG("Latency set to " << m_extraLatency << " samples at " << getSamplerate() << " Hz");

		if(_size > maxLatency)
		{
			LOG("Warning, limited requested latency " << _size << " to maximum value " << maxLatency << ", audio will be out of sync!");
		}
	}

	bool Device::isSamplerateSupported(const float& _samplerate) const
	{
		if(followsHostSamplerate())
			return _samplerate > 0.0f;
		std::vector<float> srs;
		getSupportedSamplerates(srs);
		for (const auto& sr : srs)
		{
			if(std::fabs(sr - _samplerate) < 1.0f)
				return true;
		}
		return false;
	}

	bool Device::setSamplerate(const float _samplerate)
	{
		return isSamplerateSupported(_samplerate);
	}

	float Device::getDeviceSamplerate(const float _preferredDeviceSamplerate, const float _hostSamplerate) const
	{
		if(followsHostSamplerate() && _hostSamplerate > 0.0f)
			return _hostSamplerate;
		if(_preferredDeviceSamplerate > 0.0f && isSamplerateSupported(_preferredDeviceSamplerate))
			return _preferredDeviceSamplerate;
		return getDeviceSamplerateForHostSamplerate(_hostSamplerate);
	}

	float Device::getDeviceSamplerateForHostSamplerate(const float _hostSamplerate) const
	{
		std::vector<float> preferred;
		getPreferredSamplerates(preferred);

		// if there is no choice we need to use the only one that is supported
		if(preferred.size() == 1)
			return preferred.front();

		// find the lowest possible samplerate that is higher than the host samplerate
		const std::set<float> samplerates(preferred.begin(), preferred.end());

		for (const float sr : preferred)
		{
			if(sr >= _hostSamplerate)
				return sr;
		}

		// if all supported device samplerates are lower than the host samplerate, use the maximum that the device supports
		return *samplerates.rbegin();
	}
}
