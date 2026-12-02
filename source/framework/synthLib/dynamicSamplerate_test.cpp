#include "device.h"
#include "plugin.h"
#include "resamplerInOut.h"
#include "baseLib/os.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>

namespace
{
	bool g_countAllocations = false;
	size_t g_allocations = 0;

	void require(bool _condition, const char* _message)
	{
		if(_condition)
			return;
		std::fprintf(stderr, "dynamicSamplerate: %s\n", _message);
		std::exit(1);
	}

	class ClockDevice final : public synthLib::Device
	{
	public:
		ClockDevice() : Device({}) {}
		float m_rate = 32000;
		size_t m_samples = 0;
		float getSamplerate() const override { return m_rate; }
		void getDynamicSamplerates(std::vector<float>& _dst) const override { _dst = {32000, 48000}; }
		bool isValid() const override { return true; }
		bool getState(std::vector<uint8_t>&, synthLib::StateType) override { return true; }
		bool setState(const std::vector<uint8_t>&, synthLib::StateType) override { m_rate = 48000; return true; }
		uint32_t getChannelCountIn() override { return 2; }
		uint32_t getChannelCountOut() override { return 2; }
		uint64_t getDspClockHz() const override { return 8000000; }
		uint32_t getInternalLatencyInputToOutput() const override { return 32; }
	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>&) override {}
		bool sendMidi(const synthLib::SMidiEvent&, std::vector<synthLib::SMidiEvent>&) override { return true; }
		void processAudio(const synthLib::TAudioInputs& _ins, const synthLib::TAudioOutputs& _outs, size_t _count) override
		{
			m_samples += _count;
			for(size_t c = 0; c < 2; ++c)
				std::copy_n(_ins[c], _count, _outs[c]);
		}
	};

	void test(const synthLib::Resampler::Mode _mode, float _host)
	{
		float in[256]{}, left[256]{}, right[256]{};
		synthLib::TAudioInputs ins{};
		synthLib::TAudioOutputs outs{};
		ins[0] = ins[1] = in;
		outs[0] = left; outs[1] = right;
		synthLib::ResamplerInOut resampler(2, 2);
		resampler.setResamplerMode(_mode);
		resampler.prepareDeviceSamplerates({32000, 48000});
		resampler.setSamplerates(_host, 32000);
		std::vector<synthLib::SMidiEvent> midi, midiOut;
		size_t received = 0;
		uint32_t lastOffset = 0;
		auto render = [&](const synthLib::TAudioInputs& _ins, const synthLib::TAudioOutputs& _outs,
			size_t _count, const auto& _midi, auto&)
		{
			received += _midi.size();
			if(!_midi.empty()) lastOffset = _midi.back().offset;
			// A device is entitled to index a per-block array by offset.
			for(const auto& e : _midi)
				require(_count == 0 || e.offset < _count, "midi offset past the end of the block");
			for(size_t c = 0; c < 2; ++c)
				std::copy_n(_ins[c], _count, _outs[c]);
		};

		// Returning to a used rate must not replay its old signal. A switch
		// itself must not allocate/rebuild filters, for any conversion mode.
		for(int pass = 0; pass < 8; ++pass)
		{
			g_allocations = 0;
			g_countAllocations = true;
			resampler.setDeviceSamplerate(pass % 2 ? 48000.0f : 32000.0f);
			g_countAllocations = false;
			require(g_allocations == 0, "prepared rate switch allocated");
			std::fill_n(in, 256, 0.0f);
			for(int block = 0; block < 8; ++block)
			{
				resampler.process(ins, outs, {}, midiOut, 256, render);
				for(float sample : left)
					require(std::isfinite(sample) && std::abs(sample) < 1e-7f, "cached rate replayed old audio");
			}
			std::fill_n(in, 256, 0.25f);
			for(int block = 0; block < 16; ++block)
				resampler.process(ins, outs, {}, midiOut, 256, render);
			require(std::abs(left[255] - 0.25f) < 0.005f, "conversion lost steady signal");
		}

		// Tiny host blocks leave MIDI pending in some resamplers. Switch
		// immediately after each event, including into the equal-rate bypass.
		for(int i = 0; i < 200; ++i)
		{
			midi.assign(1, synthLib::SMidiEvent{});
			resampler.process(ins, outs, midi, midiOut, 1, render);
			resampler.setDeviceSamplerate(i % 2 ? 32000.0f : 48000.0f);
		}
		for(int i = 0; i < 8; ++i)
			resampler.process(ins, outs, {}, midiOut, 256, render);
		require(received == 200, "rate switch lost or duplicated queued MIDI");
		const float oldRate = _host == 32000.0f ? 48000.0f : 32000.0f;
		const float newRate = oldRate == 32000.0f ? 48000.0f : 32000.0f;
		resampler.setDeviceSamplerate(oldRate);
		midi.front().offset = 17;
		resampler.process(ins, outs, midi, midiOut, 0, render);
		resampler.setDeviceSamplerate(newRate);
		for(int i = 0; i < 8; ++i)
			resampler.process(ins, outs, {}, midiOut, 256, render);
		const auto expectedOffset = static_cast<uint32_t>(std::floor(std::floor(17 * oldRate / _host) * newRate / oldRate));
		require(received == 201 && lastOffset == expectedOffset, "pending MIDI offset did not follow the new rate");

		resampler.setDeviceSamplerate(oldRate);
		resampler.process(ins, outs, midi, midiOut, 0, render);
		resampler.clearMidi();
		resampler.setDeviceSamplerate(newRate);
		for (int i = 0; i < 8; ++i)
			resampler.process(ins, outs, {}, midiOut, 256, render);
		require(received == 201, "cleared MIDI survived a state restore or cached rate switch");

		// setHostSamplerate() does not rescale queued events, unlike setDeviceSamplerate(). So an
		// event staged while the rates differed keeps its device-scaled offset once the host rate
		// equalises them, and lands in the equal-rate fast path with an offset past the block end.
		resampler.setSamplerates(32000, 48000);
		midi.assign(1, synthLib::SMidiEvent{});
		midi.front().offset = 250;
		resampler.process(ins, outs, midi, midiOut, 0, render);
		resampler.setHostSamplerate(48000);
		resampler.process(ins, outs, {}, midiOut, 8, render);
		resampler.setSamplerates(_host, 32000);

		ClockDevice device;
		synthLib::Plugin plugin(&device, [](auto* _d) { return _d; });
		plugin.setMidiClockEnabled(false);
		plugin.setResamplerMode(_mode);
		plugin.setHostSamplerate(_host, 0);
		plugin.setBlockSize(256);
		// Plugin::process() only records a new device rate - switching the resampler over builds
		// and prewarms filters, which must not happen on the audio thread. Stand in for the host
		// wrapper that applies it between blocks.
		auto block = [&]
		{
			plugin.process(ins, outs, 256, 120, 0, false, false);
			plugin.applyPendingDeviceSamplerate();
		};

		for(float rate : {32000.0f, 48000.0f, 32000.0f, 48000.0f})
		{
			device.m_rate = rate;
			for(int i = 0; i < 8; ++i)
				block();
			const auto start = device.m_samples;
			for(int i = 0; i < 100; ++i)
				block();
			const double expected = 25600.0 * rate / _host;
			require(std::abs(static_cast<double>(device.m_samples - start) - expected) < 4,
				"framework did not follow the device clock");
		}
		device.m_rate = 32000;
		block();
		require(plugin.setState({1, synthLib::StateTypeGlobal}), "state restore failed");
		for(int i = 0; i < 8; ++i)
			block();
		const auto start = device.m_samples;
		for(int i = 0; i < 100; ++i)
			block();
		require(std::abs(static_cast<double>(device.m_samples - start) - 25600.0 * 48000 / _host) < 4,
			"state-restored clock did not reach resampler");
		std::printf("PASS mode=%d host=%.0f\n", static_cast<int>(_mode), _host);
	}
}

void* operator new(std::size_t _size)
{
	if(g_countAllocations) ++g_allocations;
	if(void* p = std::malloc(std::max<std::size_t>(_size, 1))) return p;
	throw std::bad_alloc();
}
void operator delete(void* _p) noexcept { std::free(_p); }
void* operator new[](std::size_t _size) { return ::operator new(_size); }
void operator delete[](void* _p) noexcept { std::free(_p); }

int main()
{
	baseLib::disableErrorDialogs();

	for(auto mode : {synthLib::Resampler::Mode::Legacy, synthLib::Resampler::Mode::MameHq,
		synthLib::Resampler::Mode::MameLofi})
		for(float host : {32000.0f, 44100.0f, 48000.0f, 96000.0f})
			test(mode, host);
}
