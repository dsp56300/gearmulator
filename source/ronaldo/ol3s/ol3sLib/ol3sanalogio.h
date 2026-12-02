#pragma once

#include <cmath>

namespace boss::ol3s
{
	// INPUT pot: 50k A taper, wired as a rheostat in IC19's feedback,
	// R65 56k || (R64 820 + pot), against R66 8.2k at the input. Returns the
	// IC19 gain for a knob position in [0, 1]: -20.2 dB at minimum, +10.2 dB at
	// maximum. The A taper is modelled as an exponential track with 15 % of the
	// resistance at mid rotation.
	inline double inputVolumeGain(const double _knob)
	{
		constexpr double kTaper = (0.85 / 0.15) * (0.85 / 0.15);	// track ratio 0..100 %
		const double pot = 50e3 * (std::pow(kTaper, _knob) - 1.0) / (kTaper - 1.0);
		const double feedback = 1.0 / (1.0 / 56e3 + 1.0 / (820.0 + pot));
		return feedback / 8.2e3;
	}

	// knob position for unity gain (pot at 8.79k)
	constexpr float kInputVolumeUnity = 0.538f;

	// Main analog I/O around the converters, per channel.
	//
	// Output (schematic): DAC -> IC17 follower + Sallen-Key low-pass
	// (10k/10k, 1n/330p, 27.7 kHz, Q 0.87, gain 6.6) -> 10u/100k coupling ->
	// effect MOSFET -> R115 8.2k -> IC23 inverting summer, which also takes
	// the dry input through Q29 (effectOff) and R112 8.2k. IC23's feedback,
	// R116 8.2k || (R114 1.8k + C77 10n), makes it a first-order
	// de-emphasis shelf: pole 1/(2pi 100us) = 1.59 kHz, zero 1/(2pi 18us) =
	// 8.84 kHz, -14.9 dB at HF. Then 10u/1k/100k/10u/100k/1k to the jack, a
	// DC block around 0.5 Hz.
	//
	// The IC17 stages stay within +0.7 dB up to 24 kHz (they only filter
	// DAC images) and are not modelled.
	//
	// Input (schematic): jack -> R56/C57 -> IC14 follower -> IC19, whose
	// input network R66 8.2k || (R59 1.8k + C59 10n) is the pre-emphasis:
	// the same 100 us / 18 us pair, the exact inverse of IC23. IC19's
	// feedback R65 56k || (R64 820 + INPUT pot) sets the gain (-20 dB at
	// 0 ohm, unity at 8.8k) -> C116 -> IC16a (x -1 with the level switch
	// bypassed) -> IC16b (x 0.27 into the ADC; the distortion return joins
	// there). The dry tap and the pitch detector see the IC16a signal. The
	// coupling caps on this side corner around 2 Hz and are left out.
	//
	// Both shelves are matched-z first-order filters (pole and zero mapped
	// with exp(-T/tau), DC gain 1): within 0.2 dB of the analog curve below
	// 10 kHz, 0.6 dB at 15 kHz / 32 kHz. The pre-emphasis is the exact
	// digital inverse of the de-emphasis, so any linear path stays flat.
	class AnalogIo
	{
	public:
		void setSampleRate(const double _fs)
		{
			m_pole = std::exp(-1.0 / (kTauPole * _fs));
			m_zero = std::exp(-1.0 / (kTauZero * _fs));
			m_gain = (1.0 - m_pole) / (1.0 - m_zero);
			m_dcR  = std::exp(-2.0 * 3.14159265358979323846 * kDcBlockHz / _fs);
		}

		// input jack -> IC19 pre-emphasis; feeds the ADC, the dry tap and the pitch detector
		double preEmphasis(const double _x)
		{
			const double y = (_x - m_pole * m_preX) / m_gain + m_zero * m_preY;
			m_preX = _x;
			m_preY = y;
			return y;
		}

		// IC23 summer (de-emphasis) + coupling network -> output jack
		double output(const double _x)
		{
			const double d = m_gain * (_x - m_zero * m_deX) + m_pole * m_deY;
			m_deX = _x;
			m_deY = d;

			const double y = d - m_dcX + m_dcR * m_dcY;
			m_dcX = d;
			m_dcY = y;
			return y;
		}

	private:
		static constexpr double kTauPole   = 100e-6;	// (R116 + R114) * C77
		static constexpr double kTauZero   = 18e-6;		// R114 * C77
		static constexpr double kDcBlockHz = 0.5;		// coupling caps, -3 dB point of the chain

		double m_pole {0.0}, m_zero {0.0}, m_gain {1.0}, m_dcR {0.0};
		double m_preX {0.0}, m_preY {0.0};
		double m_deX {0.0}, m_deY {0.0};
		double m_dcX {0.0}, m_dcY {0.0};
	};
}
