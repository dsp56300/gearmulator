#pragma once
#include <cstdint>
#include <vector>
#include <array>
#include <cstddef>

namespace synthLib
{
	// Fixed-delay converter boundary. InputChannels feeds enter a native-rate callback;
	// its stereo result returns to the host. Only the wet path is band-limited. Both
	// halves span halfWidth host samples, giving a total delay of 2 * halfWidth.
	// Prepare all rates off the audio thread; reset drops history without allocating.
	template<size_t InputChannels> class HostRateBridge
	{
	public:
		using Feed = std::array<double, InputChannels>;
		using Stereo = std::array<double, 2>;
		static constexpr unsigned HalfWidth = 16;
		static constexpr uint32_t latency() { return 2 * HalfWidth; } // host samples, input to output

		void setRate(uint32_t _hostRate, uint32_t _converterRate, unsigned _halfWidth = HalfWidth);
		uint32_t latencySamples() const { return 2 * m_halfWidth; }
		uint32_t rate() const { return m_rate; }
		void reset();
		size_t ticksForHostSamples(size_t _samples) const
		{
			return ((m_hostSamples + _samples) * m_converterRate + m_rate - 1) / m_rate - m_ticks;
		}

		template <typename TTick> Stereo process(const Feed& _feed, TTick&& _tick)
		{
			pushFeed(_feed);
			while (tickPending())
				pushWet(_tick(nextFeed()));
			return wet();
		}
		Stereo delayDry(Stereo _head);

	private:
		void pushFeed(const Feed& _feed);
		bool tickPending() const { return m_ticks * m_rate < m_hostSamples * m_converterRate; }
		Feed nextFeed();
		void pushWet(Stereo _wet);
		Stereo wet() const;
		double kernel(double _distance) const; // _distance in host samples, 0 at and beyond m_halfWidth

		static constexpr unsigned KernelSteps = 1024; // table points per host sample
		static constexpr unsigned FeedSize = 64, DrySize = 64; // powers of two above 2 * HalfWidth
		unsigned m_halfWidth = HalfWidth;
		uint32_t m_rate = 0, m_converterRate = 0;
		struct Phase
		{
			std::vector<double> weights, sums;
		};
		uint32_t m_phaseStep = 1;
		std::vector<Phase> m_feedPhases, m_wetPhases;
		std::vector<double> m_kernel;
		std::vector<Feed> m_feed = std::vector<Feed>(FeedSize);
		std::vector<Stereo> m_wet, m_dry = std::vector<Stereo>(DrySize);
		uint64_t m_hostSamples = 0, m_ticks = 0;
	};
} // namespace synthLib
