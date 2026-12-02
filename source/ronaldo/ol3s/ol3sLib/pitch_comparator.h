#pragma once

// Pitch-detection front-end: the SE-70's analog pitch extractor, fed from
// IC16a (left input, volts). Its 4013 latch drives the H8/510's FTI1 pin, so
// FRT1 input-capture sees one rising and one falling edge per period and the
// firmware turns the captured period into a pitch.
//
// Schematic:
//   * R4 22k / C34 10n, then IC2 as a unity Sallen-Key (R5 R6 330k, C9 1n,
//     C35 220p): a real pole at 733 Hz and a pair at 1021 Hz, Q 1.02.
//   * R7 33k into node D, loaded by R10 33k -> node E -> C39 10n + R34 68k to
//     ground. D, the comparator signal, is shelved by the load (119 -> 158 Hz,
//     down to 0.75); E, the envelope source, is shelved once more (158 ->
//     234 Hz, down to 0.67) and lags D. C38 330p (14 kHz) is left out.
//   * IC6: two precision peak detectors on E, one per polarity. C41 / C42
//     charge through R13 / R15 1k (1 ms) and leak back towards E, not ground,
//     through R11 / R12 47k and the op-amp's clamp diode (48 ms).
//   * IC5: D above the positive envelope sets the 4013, D below the negative
//     envelope resets it. Set wins while both are active (Q = /Q = 1 on a
//     4013). The comparator offset keeps silence quiet and sets the detection
//     floor at about 5x itself; real parts vary unit to unit, calibrate it
//     from the level where the hardware stops tracking.
//
// So the threshold is the envelope of a lagged, attenuated copy of the
// signal: roughly 0.67 of the peak above ~250 Hz, closer to the peak below.

namespace boss
{
	class PitchComparator
	{
	public:
		struct Edge
		{
			bool occurred {false};	// true if the SR latch flipped this sample
			bool rising   {false};	// direction (matches FTI1 polarity)
		};

		PitchComparator()
		{
			setSampleRate(32000.f);
		}

		// One sample of the IC16a output, in volts.
		Edge processSample(float _in);

		// Clear all filter / envelope state and the latch (Q low).
		void reset();

		void setSampleRate(float _sampleRate);

	private:
		struct Shelf	// (1 + s tz) / (1 + s tp), matched-z, DC gain 1
		{
			double b0 {1.0}, b1 {0.0}, a1 {0.0}, x1 {0.0}, y1 {0.0};
			void set(double _tz, double _tp, double _fs);
			double tick(double _x);
		};

		// IC2 front-end: bilinear one-pole + biquad
		double m_lpB {0.0}, m_lpA {0.0}, m_lpX1 {0.0}, m_lpY1 {0.0};
		double m_bq[5] {};		// b0 b1 b2 a1 a2
		double m_bqX1 {0.0}, m_bqX2 {0.0}, m_bqY1 {0.0}, m_bqY2 {0.0};

		Shelf m_shelfD;	// IC2 out -> node D
		Shelf m_shelfE;	// node D -> node E

		double m_charge {0.0};	// per-sample envelope coefficients
		double m_leak {0.0};
		double m_peakPos {0.0};	// C41
		double m_peakNeg {0.0};	// C42

		bool m_latchQ {false};	// 4013 Q -> FTI1
	};
}
