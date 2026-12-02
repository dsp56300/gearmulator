#include "hostRateBridge.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <numeric>

namespace synthLib
{
	namespace
	{
		constexpr double Pi = 3.14159265358979323846;
		// Windowed sinc at the lower Nyquist. A wider host-domain kernel keeps
		// the transition width narrow when the converter runs below the host rate.
		constexpr double KaiserBeta = 8;

		double besselI0(double x)
		{
			double sum = 1, term = 1;
			for (int k = 1; k < 50 && term > sum * 1e-17; ++k)
			{
				term *= (x / (2 * k)) * (x / (2 * k));
				sum += term;
			}
			return sum;
		}
	} // namespace

	template<size_t InputChannels>
	void HostRateBridge<InputChannels>::setRate(const uint32_t _hostRate, const uint32_t _converterRate, const unsigned _halfWidth)
	{
		if (!_hostRate || !_converterRate || !_halfWidth || _halfWidth > 2048)
			throw std::invalid_argument("Invalid host rate");
		m_rate = _hostRate;
		m_converterRate = _converterRate;
		m_halfWidth = _halfWidth;
		size_t feedSize = FeedSize;
		while (feedSize <= 2 * m_halfWidth)
			feedSize *= 2;
		m_feed.assign(feedSize, {});
		m_dry.assign(feedSize, {});
		// Cut off at the lower Nyquist, in cycles per host sample.
		const double cutoff = std::min(1.0, double(m_converterRate) / m_rate);
		m_kernel.assign(m_halfWidth * KernelSteps + 2, 0.0);
		for (unsigned i = 0; i < m_halfWidth * KernelSteps; ++i)
		{
			const double x = double(i) / KernelSteps, u = x / m_halfWidth;
			const double sinc = x == 0 ? 1 : std::sin(Pi * cutoff * x) / (Pi * cutoff * x);
			m_kernel[i] = sinc * besselI0(KaiserBeta * std::sqrt(1 - u * u)) / besselI0(KaiserBeta);
		}
		// Both phase sequences repeat at the rational rate ratio. Keep the exact kernel
		// evaluations and summation order, including partial startup normalizations.
		m_phaseStep = std::gcd(m_rate, uint32_t(m_converterRate));
		m_feedPhases.clear();
		m_wetPhases.clear();
		// Bound storage for unusual rates. The original path remains available.
		if (uint64_t(m_converterRate / m_phaseStep) * 4 * m_halfWidth + m_rate / m_phaseStep < 2000000)
		{
			m_feedPhases.resize(m_converterRate / m_phaseStep);
			m_wetPhases.resize(m_rate / m_phaseStep);
			const auto append = [](Phase& _phase, double _weight)
			{
				_phase.weights.push_back(_weight);
				_phase.sums.push_back((_phase.sums.empty() ? 0 : _phase.sums.back()) + _weight);
			};
			for (size_t phase = 0; phase < m_feedPhases.size(); ++phase)
				for (unsigned i = 0; i < 2 * m_halfWidth; ++i)
					append(m_feedPhases[phase], kernel(double(phase * m_phaseStep) / m_converterRate - m_halfWidth + i));
			for (size_t phase = 0; phase < m_wetPhases.size(); ++phase)
				for (uint64_t distance = phase * m_phaseStep; distance < 2 * m_halfWidth * m_converterRate; distance += m_rate)
					append(m_wetPhases[phase], kernel(double(distance) / m_converterRate - m_halfWidth));
		}
		// Every Rate tick within m_halfWidth host samples of either side of an output, and those run past it.
		size_t wetSize = 1;
		while (wetSize < (2 * m_halfWidth + 2) * m_converterRate / m_rate + 4)
			wetSize *= 2;
		m_wet.assign(wetSize, {});
		reset();
	}

	template<size_t InputChannels>
	void HostRateBridge<InputChannels>::reset()
	{
		std::fill(m_feed.begin(), m_feed.end(), Feed{});
		std::fill(m_wet.begin(), m_wet.end(), Stereo{});
		std::fill(m_dry.begin(), m_dry.end(), Stereo{});
		m_hostSamples = m_ticks = 0;
	}

	template<size_t InputChannels>
	double HostRateBridge<InputChannels>::kernel(const double _distance) const
	{
		const double position = std::abs(_distance) * KernelSteps;
		const auto index = size_t(position);
		if (index >= m_halfWidth * KernelSteps)
			return 0;
		const double fraction = position - double(index);
		return m_kernel[index] + (m_kernel[index + 1] - m_kernel[index]) * fraction;
	}

	template<size_t InputChannels>
	void HostRateBridge<InputChannels>::pushFeed(const Feed& _feed)
	{
		m_feed[m_hostSamples & (m_feed.size() - 1)] = _feed;
		++m_hostSamples;
	}

	// Tick m sits at m * rate / Rate host samples and takes the feed m_halfWidth host samples before that: host
	// samples up to the one it sits at, all of which are in.
	template<size_t InputChannels>
	typename HostRateBridge<InputChannels>::Feed HostRateBridge<InputChannels>::nextFeed()
	{
		const uint64_t position = m_ticks * m_rate;
		const uint64_t sample = position / m_converterRate;
		if (!m_feedPhases.empty())
		{
			const auto& phase = m_feedPhases[(position % m_converterRate) / m_phaseStep];
			const auto count = std::min<uint64_t>(phase.weights.size(), sample + 1);
			Feed sum{};
			for (size_t i = 0; i < count; ++i)
				for (size_t c = 0; c < InputChannels; ++c)
					sum[c] += phase.weights[i] * m_feed[(sample - i) & (m_feed.size() - 1)][c];
			++m_ticks;
			const double weights = phase.sums[count - 1];
			for (auto& channel : sum)
				channel = weights > 0 ? channel / weights : 0;
			return sum;
		}
		const double at = double(position % m_converterRate) / m_converterRate - m_halfWidth;
		Feed sum{};
		double weights = 0;
		for (unsigned i = 0; i < 2 * m_halfWidth && i <= sample; ++i)
		{
			const double w = kernel(at + i);
			for (size_t c = 0; c < InputChannels; ++c)
				sum[c] += w * m_feed[(sample - i) & (m_feed.size() - 1)][c];
			weights += w;
		}
		++m_ticks;
		for (auto& channel : sum)
			channel = weights > 0 ? channel / weights : 0;
		return sum;
	}

	template<size_t InputChannels>
	void HostRateBridge<InputChannels>::pushWet(const typename HostRateBridge<InputChannels>::Stereo _wet) { m_wet[(m_ticks - 1) & (m_wet.size() - 1)] = _wet; }

	// Host sample n takes the wet leg m_halfWidth host samples before it, from the ticks within m_halfWidth to either
	// side: those up to n, which ran before it.
	template<size_t InputChannels>
	typename HostRateBridge<InputChannels>::Stereo HostRateBridge<InputChannels>::wet() const
	{
		const uint64_t n = m_hostSamples - 1;
		typename HostRateBridge<InputChannels>::Stereo sum{};
		double weights = 0;
		// Ticks at or before host sample n, newest first; distance from the output in host samples.
		uint64_t tick = n * m_converterRate / m_rate;
		if (!m_wetPhases.empty())
		{
			const auto& phase = m_wetPhases[((n * m_converterRate) % m_rate) / m_phaseStep];
			const auto count = std::min<uint64_t>(phase.weights.size(), tick + 1);
			for (size_t i = 0; i < count; ++i)
			{
				const auto& v = m_wet[(tick - i) & (m_wet.size() - 1)];
				sum[0] += phase.weights[i] * v[0];
				sum[1] += phase.weights[i] * v[1];
			}
			weights = phase.sums[count - 1];
			return weights > 0 ? typename HostRateBridge<InputChannels>::Stereo{sum[0] / weights, sum[1] / weights} : Stereo{};
		}
		for (; ; --tick)
		{
			const double distance = double(n * m_converterRate - tick * m_rate) / m_converterRate - m_halfWidth;
			if (distance >= m_halfWidth)
				break;
			const double w = kernel(distance);
			const auto& v = m_wet[tick % m_wet.size()];
			sum[0] += w * v[0];
			sum[1] += w * v[1];
			weights += w;
			if (tick == 0)
				break;
		}
		if (weights <= 0)
			return {};
		return {sum[0] / weights, sum[1] / weights};
	}

	template<size_t InputChannels>
	typename HostRateBridge<InputChannels>::Stereo HostRateBridge<InputChannels>::delayDry(const typename HostRateBridge<InputChannels>::Stereo _head)
	{
		const uint64_t n = m_hostSamples - 1;
		m_dry[n & (m_dry.size() - 1)] = _head;
		return m_dry[(n + m_dry.size() - latencySamples()) & (m_dry.size() - 1)];
	}
	template class HostRateBridge<1>;
	template class HostRateBridge<2>;
} // namespace synthLib
