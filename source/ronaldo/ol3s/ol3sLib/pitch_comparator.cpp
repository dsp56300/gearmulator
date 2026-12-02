#include "pitch_comparator.h"

#include <cmath>

namespace boss
{
	namespace
	{
		constexpr double kPi = 3.14159265358979323846;

		// IC2 front-end poles, from R4 R5 R6 C34 C35 C9 (see the header):
		// 1/H(s) = (1 + s R4 C34)(1 + s (R5 + R6) C35 + s^2 R5 R6 C9 C35)
		//        + s R4 C35 (1 + s R6 C9)
		constexpr double kFrontPoleHz = 733.4;
		constexpr double kFrontPairHz = 1021.2;
		constexpr double kFrontPairQ  = 1.018;

		// node D / node E shelves: C39 against R34, R10 + R34 and R7 + R10 + R34
		constexpr double kC39 = 10e-9;
		constexpr double kR7  = 33e3;
		constexpr double kR10 = 33e3;
		constexpr double kR34 = 68e3;

		constexpr double kChargeTau = 1e3 * 1e-6;			// R13 1k * C41 1u
		constexpr double kLeakTau   = (47e3 + 1e3) * 1e-6;	// (R11 + R13) * C41

		constexpr double kComparatorOffset = 0.001;			// V, uPC4072 + IC6; sets a ~5 mV detection floor, uncalibrated
	}

	void PitchComparator::Shelf::set(const double _tz, const double _tp, const double _fs)
	{
		const double z = std::exp(-1.0 / (_tz * _fs));
		const double p = std::exp(-1.0 / (_tp * _fs));
		const double g = (1.0 - p) / (1.0 - z);
		b0 = g;
		b1 = -g * z;
		a1 = p;
	}

	double PitchComparator::Shelf::tick(const double _x)
	{
		const double y = b0 * _x + b1 * x1 + a1 * y1;
		x1 = _x;
		y1 = y;
		return y;
	}

	void PitchComparator::setSampleRate(float _sampleRate)
	{
		if(_sampleRate <= 0.f)
			_sampleRate = 32000.f;
		const double fs = _sampleRate;

		// bilinear one-pole low-pass, prewarped at its pole
		const double k1 = std::tan(kPi * kFrontPoleHz / fs);
		m_lpB = k1 / (1.0 + k1);
		m_lpA = (1.0 - k1) / (1.0 + k1);

		// bilinear two-pole low-pass, prewarped at its pole pair
		const double w0 = 2.0 * kPi * kFrontPairHz / fs;
		const double alpha = std::sin(w0) / (2.0 * kFrontPairQ);
		const double c = std::cos(w0);
		const double a0 = 1.0 + alpha;
		m_bq[0] = (1.0 - c) / 2.0 / a0;
		m_bq[1] = (1.0 - c) / a0;
		m_bq[2] = m_bq[0];
		m_bq[3] = -2.0 * c / a0;
		m_bq[4] = (1.0 - alpha) / a0;

		m_shelfD.set((kR10 + kR34) * kC39, (kR7 + kR10 + kR34) * kC39, fs);
		m_shelfE.set(kR34 * kC39, (kR10 + kR34) * kC39, fs);

		m_charge = 1.0 - std::exp(-1.0 / (kChargeTau * fs));
		m_leak   = 1.0 - std::exp(-1.0 / (kLeakTau * fs));
	}

	PitchComparator::Edge PitchComparator::processSample(const float _in)
	{
		// IC2 front-end
		const double lp = m_lpB * (_in + m_lpX1) + m_lpA * m_lpY1;
		m_lpX1 = _in;
		m_lpY1 = lp;

		const double ic2 = m_bq[0] * lp + m_bq[1] * m_bqX1 + m_bq[2] * m_bqX2 - m_bq[3] * m_bqY1 - m_bq[4] * m_bqY2;
		m_bqX2 = m_bqX1;
		m_bqX1 = lp;
		m_bqY2 = m_bqY1;
		m_bqY1 = ic2;

		const double d = m_shelfD.tick(ic2);
		const double e = m_shelfE.tick(d);

		// IC6 peak detectors: fast charge towards E, slow leak back to it
		m_peakPos += (e - m_peakPos) * (e > m_peakPos ? m_charge : m_leak);
		m_peakNeg += (e - m_peakNeg) * (e < m_peakNeg ? m_charge : m_leak);

		// IC5 comparators into the 4013, set-dominant
		const bool set   = d > m_peakPos + kComparatorOffset;
		const bool reset = d < m_peakNeg - kComparatorOffset;
		const bool q = set || (!reset && m_latchQ);

		Edge edge;
		if(q != m_latchQ)
		{
			edge.occurred = true;
			edge.rising   = q;
			m_latchQ      = q;
		}
		return edge;
	}

	void PitchComparator::reset()
	{
		m_lpX1 = m_lpY1 = 0.0;
		m_bqX1 = m_bqX2 = m_bqY1 = m_bqY2 = 0.0;
		m_shelfD.x1 = m_shelfD.y1 = 0.0;
		m_shelfE.x1 = m_shelfE.y1 = 0.0;
		m_peakPos = m_peakNeg = 0.0;
		m_latchQ = false;
	}
}
