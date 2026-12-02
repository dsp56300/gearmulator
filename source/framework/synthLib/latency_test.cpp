#include "device.h"
#include "plugin.h"
#include "baseLib/os.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

// The input to output latency the plugin reports against where a pulse through it actually lands. Hosts that
// compensate plugin latency rely on this: a wrong figure puts an effect off the grid by the difference.

namespace
{
	void require(const bool _condition, const char* _message)
	{
		if(_condition)
			return;
		std::fprintf(stderr, "latency: %s\n", _message);
		std::exit(1);
	}

	// Copies its input to its output, delayed by its own latency and the extra one, as a device has to
	class PassThroughDevice final : public synthLib::Device
	{
	public:
		static constexpr uint32_t Latency = 16;

		explicit PassThroughDevice(const bool _followsHost = false) : Device({}), m_followsHost(_followsHost) {}
		float getSamplerate() const override { return m_samplerate; }
		bool followsHostSamplerate() const override { return m_followsHost; }
		bool setSamplerate(const float _samplerate) override
		{
			if(!Device::setSamplerate(_samplerate))
				return false;
			m_samplerate = _samplerate;
			return true;
		}
		bool isValid() const override { return true; }
		bool getState(std::vector<uint8_t>&, synthLib::StateType) override { return true; }
		bool setState(const std::vector<uint8_t>&, synthLib::StateType) override { return true; }
		uint32_t getChannelCountIn() override { return 2; }
		uint32_t getChannelCountOut() override { return 2; }
		bool setDspClockPercent(uint32_t) override { return false; }
		uint32_t getDspClockPercent() const override { return 100; }
		uint64_t getDspClockHz() const override { return 8000000; }
		uint32_t getInternalLatencyInputToOutput() const override { return Latency; }
	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>&) override {}
		bool sendMidi(const synthLib::SMidiEvent&, std::vector<synthLib::SMidiEvent>&) override { return true; }
		void processAudio(const synthLib::TAudioInputs& _ins, const synthLib::TAudioOutputs& _outs, const size_t _count) override
		{
			const auto delay = Latency + getExtraLatencySamples();
			for(size_t i = 0; i < _count; ++i)
			{
				m_history.push_back(_ins[0][i]);
				const auto out = m_history.size() > delay ? m_history[m_history.size() - 1 - delay] : 0.0f;
				_outs[0][i] = _outs[1][i] = out;
			}
		}
	private:
		std::vector<float> m_history;
		const bool m_followsHost;
		float m_samplerate = 32000;
	};

	// Where the output lags the input most, parabolic-interpolated between samples
	double measureLag(const std::vector<float>& _in, const std::vector<float>& _out, const int _maxLag)
	{
		std::vector<double> xc(_maxLag + 1, 0.0);
		for(int k = 0; k <= _maxLag; ++k)
			for(size_t n = static_cast<size_t>(k); n < _out.size(); ++n)
				xc[k] += static_cast<double>(_out[n]) * _in[n - k];
		int best = 1;
		for(int k = 2; k < _maxLag; ++k)
			if(xc[k] > xc[best])
				best = k;
		const double a = xc[best - 1], b = xc[best], c = xc[best + 1];
		return best + 0.5 * (a - c) / (a - 2 * b + c);
	}

	void test(const synthLib::Resampler::Mode _mode, const float _host, const uint32_t _latencyBlocks,
		const bool _followsHost = false)
	{
		constexpr uint32_t blockSize = 256;

		PassThroughDevice device(_followsHost);
		synthLib::Plugin plugin(&device, [](auto* _d) { return _d; });
		plugin.setMidiClockEnabled(false);
		plugin.setResamplerMode(_mode);
		plugin.setLatencyBlocks(_latencyBlocks);
		plugin.setHostSamplerate(_host, 0);
		plugin.setBlockSize(blockSize);
		const auto reported = plugin.getLatencyInputToOutput();

		// A raised cosine pulse, well inside the passband of every converter
		const auto length = static_cast<size_t>(_host / 4);
		const auto centre = static_cast<int>(_host / 50);
		const auto halfWidth = static_cast<int>(_host / 4000);
		std::vector<float> in(length, 0.0f), out(length, 0.0f);
		for(int i = -halfWidth; i <= halfWidth; ++i)
			in[centre + i] = 0.25f * (1.0f + std::cos(3.14159265f * static_cast<float>(i) / static_cast<float>(halfWidth)));

		std::vector<float> right(blockSize);
		for(size_t pos = 0; pos + blockSize <= length; pos += blockSize)
		{
			synthLib::TAudioInputs ins{};
			synthLib::TAudioOutputs outs{};
			ins[0] = ins[1] = &in[pos];
			outs[0] = &out[pos];
			outs[1] = right.data();
			plugin.process(ins, outs, blockSize, 120, 0, false, false);
		}

		// The legacy converter primes itself during the first blocks and the processor passes the change on. The MAME
		// ones are known up front, and most hosts only read the latency in prepareToPlay.
		if(_mode != synthLib::Resampler::Mode::Legacy)
			require(plugin.getLatencyInputToOutput() == reported, "latency changed after prepareToPlay");
		const auto latency = plugin.getLatencyInputToOutput();

		if(_followsHost)
		{
			// Never resampled, whatever the resampler setting: the output is the input, sample for sample
			require(device.getSamplerate() == _host, "a device following the host runs at the host rate");
			for(size_t n = latency; n < length - length % blockSize; ++n)
				require(out[n] == in[n - latency], "a device following the host is not resampled");
		}

		const auto lag = measureLag(in, out, static_cast<int>(_host / 10));
		std::printf("mode=%d host=%.0f blocks=%u reported=%u measured=%.2f\n", static_cast<int>(_mode), _host,
			_latencyBlocks, latency, lag);
		// Rounding the device's extra delay up to whole device samples adds up to one of them
		const double tolerance = 1.0 + (_latencyBlocks ? _host / 32000.0 : 0.0);
		require(std::abs(lag - latency) < tolerance, "reported latency does not match the output");
	}
}

int main()
{
	baseLib::disableErrorDialogs();

	for(auto mode : {synthLib::Resampler::Mode::Legacy, synthLib::Resampler::Mode::MameHq,
		synthLib::Resampler::Mode::MameLofi})
		for(float host : {32000.0f, 44100.0f, 48000.0f, 88200.0f, 96000.0f})
			for(uint32_t blocks : {0u, 1u})
				test(mode, host, blocks);
	for(auto mode : {synthLib::Resampler::Mode::Legacy, synthLib::Resampler::Mode::MameHq})
		for(float host : {32000.0f, 44100.0f, 48000.0f, 50000.0f, 96000.0f})
			for(uint32_t blocks : {0u, 1u})
				test(mode, host, blocks, true);
	return 0;
}
