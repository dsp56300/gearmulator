#include "resamplerInOut.h"

#include <array>
#include <algorithm>
#include <cmath>

#include "dsp56kBase/fastmath.h"
#include "dsp56kBase/logging.h"

#include <cstring>	// memset/memcpy

using namespace dsp56k;

namespace synthLib
{
	ResamplerInOut::ResamplerInOut(uint32_t _channelCountIn, uint32_t _channelCountOut)
	: m_channelCountIn(_channelCountIn)
	, m_channelCountOut(_channelCountOut)
	, m_scaledInput(_channelCountIn)
	, m_input(_channelCountIn)
	{
	}

	void ResamplerInOut::setResamplerMode(const Resampler::Mode _mode)
	{
		if (m_mode == _mode)
			return;

		m_mode = _mode;
		recreate();
		prepareAlternatives();
	}

	void ResamplerInOut::clearMidi()
	{
		m_midiIn.clear();
		m_midiOut.clear();
		m_processedMidiIn.clear();
		for (auto& alternative : m_alternatives) alternative->clearMidi();
	}

	void ResamplerInOut::setDeviceSamplerate(float _samplerate)
	{
		if(m_samplerateDevice == _samplerate)
			return;

		rescaleQueuedMidi(_samplerate);

		for(auto& alternative : m_alternatives)
		{
			if(alternative->m_samplerateDevice != _samplerate)
				continue;
			swapStream(*alternative);
			clearAudioHistory();
			return;
		}

		m_samplerateDevice = _samplerate;
		recreate();
		prepareAlternatives();
	}
	
	void ResamplerInOut::setHostSamplerate(float _samplerate)
	{
		if(m_samplerateHost == _samplerate)
			return;

		m_samplerateHost = _samplerate;
		recreate();
		prepareAlternatives();
	}

	void ResamplerInOut::setSamplerates(const float _hostSamplerate, const float _deviceSamplerate)
	{
		if(m_samplerateDevice == _deviceSamplerate && m_samplerateHost == _hostSamplerate)
			return;

		if(m_samplerateHost == _hostSamplerate)
		{
			setDeviceSamplerate(_deviceSamplerate);
			return;
		}
		rescaleQueuedMidi(_deviceSamplerate);

		m_samplerateDevice = _deviceSamplerate;
		m_samplerateHost = _hostSamplerate;

		recreate();
		prepareAlternatives();
	}

	// Queued events carry offsets into the device stream, so changing the device rate has to move
	// them with it. Call before m_samplerateDevice is updated - the old rate is what they are
	// currently expressed in - and note there is nothing to scale from before the first rate is
	// known.
	void ResamplerInOut::rescaleQueuedMidi(const float _newDeviceSamplerate)
	{
		if(m_samplerateDevice <= 0)
			return;

		for(auto& event : m_midiIn)
			event.offset = floor_int(event.offset * _newDeviceSamplerate / m_samplerateDevice);
	}

	void ResamplerInOut::prepareDeviceSamplerates(const std::vector<float>& _samplerates)
	{
		m_dynamicSamplerates = _samplerates;
		prepareAlternatives();
	}

	void ResamplerInOut::prepareAlternatives()
	{
		m_alternatives.clear();
		if(m_samplerateHost < 1)
			return;
		for(const auto rate : m_dynamicSamplerates)
		{
			if(rate < 1 || rate == m_samplerateDevice)
				continue;
			auto alternative = std::make_unique<ResamplerInOut>(m_channelCountIn, m_channelCountOut);
			alternative->m_mode = m_mode;
			alternative->setSamplerates(m_samplerateHost, rate);
			m_alternatives.push_back(std::move(alternative));
		}
	}

	// Hands the live stream over to a cached alternative built for the new device rate. Swaps
	// exactly the "swapped by swapStream()" block in the header, in declaration order, so the two
	// can be read side by side. Anything above that block in the header stays deliberately put.
	void ResamplerInOut::swapStream(ResamplerInOut& _other)
	{
		using std::swap;
		swap(m_out, _other.m_out);
		swap(m_in, _other.m_in);
		swap(m_samplerateDevice, _other.m_samplerateDevice);
		swap(m_scaledInput, _other.m_scaledInput);
		swap(m_input, _other.m_input);
		swap(m_scaledInputSize, _other.m_scaledInputSize);
		swap(m_processedMidiIn, _other.m_processedMidiIn);
		swap(m_midiOut, _other.m_midiOut);
		swap(m_inputLatency, _other.m_inputLatency);
		swap(m_outputLatency, _other.m_outputLatency);
	}

	void ResamplerInOut::clearAudioHistory()
	{
		m_in->clearHistory();
		m_out->clearHistory();
		for(uint32_t channel = 0; channel < m_channelCountIn; ++channel)
		{
			if(m_input.size())
				std::fill_n(m_input.getChannel(channel), m_input.size(), 0.0f);
			if(m_scaledInput.size())
				std::fill_n(m_scaledInput.getChannel(channel), m_scaledInput.size(), 0.0f);
		}
	}

	void ResamplerInOut::recreate()
	{
		if(m_samplerateDevice < 1 || m_samplerateHost < 1)
			return;

		m_out.reset(new Resampler(m_samplerateDevice, m_samplerateHost, m_mode));
		m_in.reset(new Resampler(m_samplerateHost, m_samplerateDevice, m_mode));

		m_scaledInputSize = 0;
		m_input.resize(0);
		m_scaledInput.resize(0);

		// The measurement is the prewarm too: the resamplers fill their filters before the first real block
		measureLatencies();
		clearAudioHistory();
	}

	namespace
	{
		// Position of the largest sample, refined by a parabola through it and its neighbours
		double findPeak(const std::vector<float>& _x)
		{
			size_t peak = 0;
			for(size_t i = 1; i < _x.size(); ++i)
				if(std::fabs(_x[i]) > std::fabs(_x[peak]))
					peak = i;

			if(peak == 0 || peak + 1 >= _x.size())
				return static_cast<double>(peak);

			const double a = _x[peak - 1], b = _x[peak], c = _x[peak + 1];
			const double d = a - 2.0 * b + c;
			return static_cast<double>(peak) + (d != 0.0 ? 0.5 * (a - c) / d : 0.0);
		}
	}

	// Measured on the new stream itself rather than derived from the conversion settings: the device is replaced by one
	// that emits a click at the sample a MIDI event reaches it at, then by one that passes its input through. That
	// covers what each conversion mode does on its own terms, including how far it runs the device ahead of the host
	// to fill its filter, which shifts the device's timeline against the host's.
	void ResamplerInOut::measureLatencies()
	{
		m_inputLatency = 0;
		m_outputLatency = 0;

		if(m_samplerateDevice == m_samplerateHost || !m_channelCountOut)
			return;

		constexpr uint32_t blockSize = 64;
		constexpr uint32_t settleBlocks = 8;
		// 20 ms after the event, about three times the longest delay of the filters (Mame HQ, input to output)
		const auto blockCount = settleBlocks + static_cast<uint32_t>(m_samplerateHost * 0.02f) / blockSize;

		std::vector<float> in(blockSize, 0.0f), silence(blockSize, 0.0f), out(blockSize, 0.0f), scratch(blockSize, 0.0f);
		TAudioInputs ins;
		TAudioOutputs outs;
		ins.fill(silence.data());
		outs.fill(scratch.data());
		ins[0] = in.data();
		outs[0] = out.data();

		// events already queued for the device wait until the stream is measured
		TMidiVec queued;
		queued.swap(m_midiIn);

		const auto measure = [&](const bool _viaInput)
		{
			std::vector<float> recorded;
			TMidiVec midiIn, midiOut;

			for(uint32_t b = 0; b < blockCount; ++b)
			{
				const bool now = b == settleBlocks;
				in[0] = now && _viaInput ? 1.0f : 0.0f;
				midiIn.clear();
				if(now && !_viaInput)
					midiIn.emplace_back(MidiEventSource::Internal, M_NOTEON, 0, 127);

				process(ins, outs, midiIn, midiOut, blockSize, [&](const TAudioInputs& _ins, const TAudioOutputs& _outs, const size_t _count, const TMidiVec& _midi, TMidiVec&)
				{
					for(uint32_t channel = 0; channel < m_channelCountOut; ++channel)
						std::fill_n(_outs[channel], _count, 0.0f);

					if(_viaInput)
						std::copy_n(_ins[0], _count, _outs[0]);
					else
						for(const auto& e : _midi)
							_outs[0][e.offset] = 1.0f;
				});
				recorded.insert(recorded.end(), out.begin(), out.end());
			}
			return findPeak(recorded) - static_cast<double>(settleBlocks * blockSize);
		};

		const auto midiToOutput = round_int(static_cast<float>(measure(false)));
		m_outputLatency = static_cast<uint32_t>(std::max(0, midiToOutput));

		if(m_channelCountIn)
			m_inputLatency = static_cast<uint32_t>(std::max(0, round_int(static_cast<float>(measure(true))) - midiToOutput));

		queued.swap(m_midiIn);

		LOG("Resampler latency " << m_outputLatency << " samples MIDI to output, input " << m_inputLatency << " samples more");
	}

	void ResamplerInOut::appendScaledMidiEvents(TMidiVec& _dst, const TMidiVec& _src, const float _scale)
	{
		_dst.reserve(_dst.size() + _src.size());

		for(const auto& event : _src)
		{
			_dst.push_back(event);
			_dst.back().offset = floor_int(static_cast<float>(event.offset) * _scale);
		}
	}

	void ResamplerInOut::scaleMidiEvents(TMidiVec& _dst, const TMidiVec& _src, const float _scale)
	{
		_dst.clear();
		appendScaledMidiEvents(_dst, _src, _scale);
	}

	void ResamplerInOut::clampMidiEvents(TMidiVec& _dst, const TMidiVec& _src, uint32_t _offsetMin, uint32_t _offsetMax)
	{
		_dst.clear();
		_dst.reserve(_src.size());

		for(size_t i=0; i<_src.size(); ++i)
		{
			_dst.push_back(_src[i]);
			_dst[i].offset = clamp(_dst[i].offset, _offsetMin, _offsetMax);
		}
	}

	void ResamplerInOut::extractMidiEvents(TMidiVec& _dst, const TMidiVec& _src, uint32_t _offsetMin, uint32_t _offsetMax)
	{
		_dst.clear();
		_dst.reserve(_src.size());

		for(size_t i=0; i<_src.size(); ++i)
		{
			const auto& m = _src[i];
			if(m.offset < static_cast<int>(_offsetMin) || m.offset > static_cast<int>(_offsetMax))
				continue;
			_dst.push_back(m);
		}
	}

	void ResamplerInOut::process(const TAudioInputs& _inputs, TAudioOutputs& _outputs, const TMidiVec& _midiIn, TMidiVec& _midiOut, const uint32_t _numSamples, const TProcessFunc& _processFunc)
	{
		if(!m_in || !m_out)
			return;

		if(m_samplerateDevice == m_samplerateHost)
		{
			if(m_midiIn.empty())
			{
				_processFunc(_inputs, _outputs, _numSamples, _midiIn, _midiOut);
				return;
			}
			// Staged events were scaled against a device chunk of a *previous* rate pairing, and
			// setHostSamplerate() does not rescale them, so their offsets can sit past the end of
			// this block. Clamp them the same way the resampling path below does - a device that
			// indexes a per-block array by offset would otherwise read out of bounds.
			m_midiIn.insert(m_midiIn.end(), _midiIn.begin(), _midiIn.end());
			clampMidiEvents(m_processedMidiIn, m_midiIn, 0, _numSamples - 1);
			_processFunc(_inputs, _outputs, _numSamples, m_processedMidiIn, _midiOut);
			m_midiIn.clear();
			return;
		}

		const auto devDivHost = m_samplerateDevice / m_samplerateHost;
		const auto hostDivDev = m_samplerateHost / m_samplerateDevice;

		m_scaledInput.ensureSize(static_cast<uint32_t>(static_cast<float>(_numSamples) * devDivHost * 2.0f));

		// APPEND this block's (offset-scaled) events to the staged queue. Scaling into a scratch
		// vector and copying that in would copy every event twice per block; scaling straight into
		// m_midiIn with the clearing variant would destroy events a previous host block staged but
		// no device chunk has consumed yet (feedOutput does not necessarily run on every host
		// block), which at mismatched sample rates silently swallowed incoming MIDI.
		appendScaledMidiEvents(m_midiIn, _midiIn, devDivHost);

		m_input.append(_inputs, _numSamples);

		auto feedInput = [&](TAudioOutputs& _data, uint32_t _numRequestedSamples)
		{
			const auto offset = _numRequestedSamples > m_input.size() ? _numRequestedSamples - m_input.size() : 0;
			if(offset)
			{
				// resampler prewarming, wants more data than we have
				for(size_t c=0; c<m_channelCountIn; ++c)
				{
					memset(_data[c], 0, sizeof(float) * offset);
					_data[c] += offset;
				}
			}

			const auto count = (_numRequestedSamples - offset);

			if(count)
			{
				for(size_t c=0; c<m_channelCountIn; ++c)
					memcpy(_data[c], &m_input.getChannel(c)[0], sizeof(float) * count);

				m_input.remove(count);
			}
		};

		uint32_t processedSamples = 0;	// device-rate samples accumulated across feedOutput chunks this block

		auto feedOutput = [&](const TAudioOutputs& _outs, const uint32_t _numProcessedSamples)
		{
			if(m_channelCountIn)
				m_scaledInputSize += m_in->process(m_scaledInput, m_scaledInputSize, m_channelCountIn, _numProcessedSamples, false, feedInput);

			clampMidiEvents(m_processedMidiIn, m_midiIn, 0, _numProcessedSamples-1);
			m_midiIn.clear();

			TAudioInputs inputs;

			if(m_channelCountIn)
			{
				if(_numProcessedSamples > m_scaledInputSize)
				{
					// resampler prewarming, wants more data than we have
					const auto diff = _numProcessedSamples - m_scaledInputSize;
					m_scaledInput.insertZeroes(diff);
					m_scaledInputSize += diff;
				}
				m_scaledInput.fillPointers(inputs);
			}
			else
			{
				inputs.fill(nullptr);
			}

			// Device::process() clears its _midiOut at the start of every call, so if the output resampler
			// invokes this lambda more than once per block, passing the shared accumulator would leave only
			// the last chunk's MIDI output - earlier chunks (e.g. a dump request answered in chunk 0) get
			// wiped. Collect each chunk into a scratch buffer and append it, shifting offsets onto the full
			// device-rate timeline of this block so the host-rate scaling below preserves the timing.
			m_chunkMidiOut.clear();
			_processFunc(inputs, _outs, _numProcessedSamples, m_processedMidiIn, m_chunkMidiOut);

			for(auto& e : m_chunkMidiOut)
			{
				e.offset += processedSamples;
				m_midiOut.push_back(std::move(e));
			}
			processedSamples += _numProcessedSamples;

			if(m_channelCountIn)
			{
				m_scaledInput.remove(_numProcessedSamples);
				m_scaledInputSize -= _numProcessedSamples;
			}
		};

		m_midiOut.clear();
		const auto outputSize = m_out->process(_outputs, m_channelCountOut, _numSamples, false, feedOutput);

		scaleMidiEvents(_midiOut, m_midiOut, hostDivDev);
		m_midiOut.clear();
	}
}
