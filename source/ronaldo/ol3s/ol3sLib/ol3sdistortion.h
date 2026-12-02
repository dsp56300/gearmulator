#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>

#include "ol3sdistortiondata.h"

namespace boss
{
	// The audio DAC feeds the M5222 VCA through a 5 kHz reconstruction filter. The second DAC sets drive.
	// IC20a clips with antiparallel 1SS302 diodes, then IC20b clips with a back-to-back RD4.7 zener pair.
	// OD ON controls Q23 (stage-one gain). DS GAIN controls Q24 (diode branch) and Q22 (stage-two feedback).
	// The clipper runs at 4× with first-order antiderivative antialiasing and a filtered ADC return.
	// The model omits the feedback capacitors C66 and C63 and op-amp slew limiting. The VCA input bias,
	// op-amp swing and converter loop delay are approximate.
	class ol3sdistortion
	{
	public:

		ol3sdistortion()
		{
			tables();	// build the shared curve tables on first construction
		}

		void reset()
		{
			// clears state only; filter coefficients (setSampleRate) survive
			m_recon.clear();
			m_ctrlLp.clear(); m_postLp.clear(); m_hp16.clear(); m_hp22.clear();
			m_up32 = {}; m_up64 = {};
			m_down64 = {};
			m_ellip = {};
			m_adaaS1 = m_adaaS2 = 0.0;
		}

		void setSampleRate(const float _sampleRate)
		{
			const double fs = _sampleRate;

			// DAC ch1 reconstruction Sallen-Key: fc = 1/(2pi*R93*sqrt(C95*C96)),
			// Q = sqrt(C95/C96)/2 with R93=R92=10k, C95=10n, C96=1n
			m_recon.set(5032.9212104487, 1.5811388300842, fs);

			m_ctrlLp.setLp(rcHz(1e3, 100e-9), fs);		// R90 1k / C71 100n
			m_postLp.setLp(rcHz(56e3, 1e-9), fs);		// R147 56k / C90 1n
			m_hp16.setHp(rcHz(1e3, 10e-6), fs);			// R82 1k / C118 10u
			m_hp22.setHp(rcHz(22e3, 0.33e-6), fs * 4.0);	// R78 22k / C64 330n, at 4x rate
		}

		// The two 24-bit DAC slots carry audio and drive. Both switch arguments are active low. Returns the stage-two output in volts.
		float process(const int32_t _dacL, const int32_t _dacR, const bool _dsGain, const bool _od)
		{
			// The audio DAC inverts the signed CSP sample and has ±1.625 V full scale.
			double dL = -1.625 * _dacL / 8388608.0;
			dL = m_recon.tick(dL);
			dL += kVcaInputBias;

			// Drive uses signed 24-bit samples. The parked code 0x800000 holds the DAC at its 2.24 V midpoint.
			const uint32_t raw24 = static_cast<uint32_t>(_dacR) & 0xFFFFFF;
			const int32_t drive = raw24 == 0x800000 ? 0 : static_cast<int32_t>(raw24 << 8) >> 8;

			// control path: pin5 = -pin20/27 + 15 mV (R91/R90, R151 to -15V)
			double vc = (1.625 * drive / 8388608.0) * (-1.0 / 27.0) + kVcaCtrlBias;
			vc = m_ctrlLp.tick(vc);

			// Use the zero-drive row for the M5222 input transfer curve. Its gain varies exponentially with drive voltage.
			const double col = std::clamp(100.0 * (dL + 1.7) / 3.4, 0.0, 99.0);
			const int ci = static_cast<int>(col);
			const double tc = col - ci;
			constexpr double kRefRow = 100.0 * kVcaCtrlBias / -0.15;	// drive-0 row (~44)
			constexpr int riRef = static_cast<int>(kRefRow);
			constexpr double trRef = kRefRow - riRef;
			const float* lut = ol3sdist::kVcaLut + riRef * 101 + ci;
			const double v0 = lut[0] + (lut[1] - lut[0]) * tc;
			const double v1 = lut[101] + (lut[102] - lut[101]) * tc;
			const double vShape = v0 + (v1 - v0) * trRef;
			const double gainMul = std::exp(kVcaExpSlope * (vc - kVcaCtrlBias));
			double vca = vShape * gainMul;

			vca = m_postLp.tick(vca);	// VCA current out into R147 || C90
			vca = m_hp16.tick(vca);		// C118/R82 drive-path AC coupling

			// ---- 4x oversampled clipper core ----
			double u0, u1;
			m_up32.tick(vca, u0, u1);
			double out = 0.0;
			for(int j = 0; j < 2; ++j)
			{
				double w0, w1;
				m_up64.tick(j ? u1 : u0, w0, w1);
				const double c0 = clipperCore(w0, _dsGain, _od);
				const double c1 = clipperCore(w1, _dsGain, _od);
				const double y64 = m_down64.tick(c0, c1);
				// ADC-decimator-style elliptic AA at the 2x rate; keep the even phase
				const double e = m_ellip.tick(y64);
				if(j == 0)
					out = e;
			}
			return static_cast<float>(out);
		}

	private:
		// ---------------- component constants ----------------
		static constexpr double kR82 = 1e3;			// stage-1 gain leg
		static constexpr double kR81 = 220e3;		// stage-1 feedback
		static constexpr double kR77 = 22e3;		// stage-1 Q23 branch
		static constexpr double kR78 = 22e3;		// stage-2 input
		static constexpr double kRf2Lo = 47e3;		// stage-2 feedback, Q22 on (R76)
		static constexpr double kRf2Hi = 517e3;		// stage-2 feedback, Q22 off (R76+R73)
		static constexpr double kGainHi = 1.0 + kR81 / kR82;								// 221
		static constexpr double kGainLo = 1.0 + (kR81 * kR77 / (kR81 + kR77)) / kR82;	// 21

		// 1SS302 Shockley parameters.
		static constexpr double kDiodeIs = 4.294e-9;
		static constexpr double kDiodeNVt = 0.04828;

		static constexpr double kVcaInputBias = 0.04545454545 - 0.0227;
		static constexpr double kVcaCtrlBias = -2.18798 / 27.0 + 0.015;
		// The VCA gain is exp(-2 × drive fraction). The control amplifier scales the DAC voltage by -1/27.
		static constexpr double kVcaExpSlope = 2.0 * 27.0 / 1.625;

		static constexpr double kPi = 3.14159265358979323846;

		static double rcHz(const double _r, const double _c)
		{
			return 1.0 / (2.0 * kPi * _r * _c);
		}

		// ---------------- component models ----------------
		// anti-parallel 1SS302 pair current at voltage v
		static double diodePairI(const double _v)
		{
			return kDiodeIs * (std::expm1(_v / kDiodeNVt) - std::expm1(-_v / kDiodeNVt));
		}

		// series back-to-back RD4.7 pair: voltage at current i (one diode in
		// breakdown + one forward), measured breakpoints, log-I interpolation
		static double zenerPairV(const double _i)
		{
			using namespace ol3sdist;
			const double li = std::log(std::max(_i, 1e-12));
			double u = (li - kZenerLogI0) / kZenerDLogI;
			u = std::clamp(u, 0.0, static_cast<double>(kZenerN - 1) - 1e-9);
			const int k = static_cast<int>(u);
			return kZenerPairV[k] + (u - k) * (kZenerPairV[k + 1] - kZenerPairV[k]);
		}

		// stage 1 static solve: non-inverting, V- = x, feedback current
		// I = x/R82 splits between R81 (|| R77) and the diode pair;
		// out = x + delta with delta the feedback-network voltage
		static double solveStage1(const double _x, const bool _withR77)
		{
			const double i = _x / kR82;
			const double gPar = 1.0 / kR81 + (_withR77 ? 1.0 / kR77 : 0.0);
			double lo = -0.9, hi = 0.9;	// |delta| < nVt*ln(15mA/Is) ~ 0.73
			for(int it = 0; it < 70; ++it)
			{
				const double mid = 0.5 * (lo + hi);
				if(mid * gPar + diodePairI(mid) < i)
					lo = mid;
				else
					hi = mid;
			}
			return _x + 0.5 * (lo + hi);
		}

		// stage 2 static solve: inverting, input current I = x/R78 splits
		// between Rf and the zener pair; solve for the zener current
		static double solveStage2(const double _x, const double _rf)
		{
			const double i = std::abs(_x) / kR78;
			const double s = _x < 0 ? -1.0 : 1.0;
			const double iMin = std::exp(ol3sdist::kZenerLogI0);
			if(i * _rf <= zenerPairV(iMin))
				return -s * i * _rf;	// pair below conduction: resistive only
			double lo = iMin, hi = i;
			for(int it = 0; it < 70; ++it)
			{
				const double mid = 0.5 * (lo + hi);
				if(zenerPairV(mid) / _rf + mid < i)
					lo = mid;
				else
					hi = mid;
			}
			return -s * (i - 0.5 * (lo + hi)) * _rf;
		}

		// ---------------- ADAA curve tables ----------------
		// two-scale knot grid on [-15,15] V: 1 mV inside +-1 V (where the
		// 221x diode curve needs the resolution), 10 mV outside; F holds the
		// antiderivative at the knots, exact for the piecewise-linear f, so
		// the first-order ADAA secant (F(x1)-F(x0))/(x1-x0) is consistent
		static constexpr double kXMax = 15.0;
		static constexpr double kXDense = 1.0;
		static constexpr double kHCoarse = 0.01;
		static constexpr double kHDense = 0.001;
		static constexpr int kNCoarse = 1400;	// coarse segments per side
		static constexpr int kNDense = 2000;	// dense segments
		static constexpr int kKnots = 2 * kNCoarse + kNDense + 1;

		struct Curve
		{
			std::array<double, kKnots> f{}, F{};

			static double knotX(const int _i)
			{
				if(_i <= kNCoarse)
					return -kXMax + _i * kHCoarse;
				if(_i <= kNCoarse + kNDense)
					return -kXDense + (_i - kNCoarse) * kHDense;
				return kXDense + (_i - kNCoarse - kNDense) * kHCoarse;
			}

			// segment index i, local offset t, local step h for x in (-15,15)
			static void locate(const double _x, int& _i, double& _t, double& _h)
			{
				if(_x < -kXDense)
				{
					const int j = std::clamp(static_cast<int>((_x + kXMax) / kHCoarse), 0, kNCoarse - 1);
					_i = j; _h = kHCoarse; _t = _x - (-kXMax + j * kHCoarse);
				}
				else if(_x < kXDense)
				{
					const int j = std::clamp(static_cast<int>((_x + kXDense) / kHDense), 0, kNDense - 1);
					_i = kNCoarse + j; _h = kHDense; _t = _x - (-kXDense + j * kHDense);
				}
				else
				{
					const int j = std::clamp(static_cast<int>((_x - kXDense) / kHCoarse), 0, kNCoarse - 1);
					_i = kNCoarse + kNDense + j; _h = kHCoarse; _t = _x - (kXDense + j * kHCoarse);
				}
			}

			template<typename Solver> void build(const Solver& _solve)
			{
				for(int i = 0; i < kKnots; ++i)
					f[i] = _solve(knotX(i));
				F[0] = 0.0;
				for(int i = 1; i < kKnots; ++i)
					F[i] = F[i - 1] + 0.5 * (f[i] + f[i - 1]) * (knotX(i) - knotX(i - 1));
			}

			double evalf(const double _x) const
			{
				if(_x <= -kXMax) return f.front();
				if(_x >= kXMax) return f.back();
				int i; double t, h;
				locate(_x, i, t, h);
				return f[i] + (f[i + 1] - f[i]) / h * t;
			}

			double evalF(const double _x) const
			{
				if(_x <= -kXMax) return F.front() + f.front() * (_x + kXMax);
				if(_x >= kXMax) return F.back() + f.back() * (_x - kXMax);
				int i; double t, h;
				locate(_x, i, t, h);
				const double s = (f[i + 1] - f[i]) / h;
				return F[i] + t * (f[i] + 0.5 * s * t);
			}

			double adaa(const double _x0, const double _x1) const
			{
				if(std::abs(_x1 - _x0) < 1e-6)
					return evalf(0.5 * (_x0 + _x1));
				return (evalF(_x1) - evalF(_x0)) / (_x1 - _x0);
			}
		};

		struct Tables
		{
			Curve s1od;	// stage 1, diodes + 220k          (DS GAIN on, OD ON off)
			Curve s1ds;	// stage 1, diodes + 220k || 22k   (DS GAIN on, OD ON on)
			Curve s2lo;	// stage 2, zeners + 47k           (DS GAIN on)
			Curve s2hi;	// stage 2, zeners + 517k          (DS GAIN off)

			Tables()
			{
				s1od.build([](const double x) { return solveStage1(x, false); });
				s1ds.build([](const double x) { return solveStage1(x, true); });
				s2lo.build([](const double x) { return solveStage2(x, kRf2Lo); });
				s2hi.build([](const double x) { return solveStage2(x, kRf2Hi); });
			}
		};

		static const Tables& tables()
		{
			static const Tables t;	// built once, shared by all instances
			return t;
		}

		// linear stage-1 modes: y = clamp(g*x, +-rail) with analytic ADAA
		double clampF(const double _x, const double _g) const
		{
			const double xc = m_opampRail / _g;
			const double ax = std::abs(_x);
			if(ax <= xc)
				return 0.5 * _g * _x * _x;
			return 0.5 * m_opampRail * xc + m_opampRail * (ax - xc);
		}

		double clampAdaa(const double _x0, const double _x1, const double _g) const
		{
			if(std::abs(_x1 - _x0) < 1e-6)
				return std::clamp(_g * 0.5 * (_x0 + _x1), -m_opampRail, m_opampRail);
			return (clampF(_x1, _g) - clampF(_x0, _g)) / (_x1 - _x0);
		}

		// one tick of the nonlinear chain at the 4x rate
		double clipperCore(const double _x, const bool _dsGain, const bool _od)
		{
			double w;
			if(_dsGain)
				w = clampAdaa(m_adaaS1, _x, _od ? kGainHi : kGainLo);
			else
				w = (_od ? tables().s1od : tables().s1ds).adaa(m_adaaS1, _x);
			m_adaaS1 = _x;

			w = m_hp22.tick(w);	// C64/R78 interstage coupling

			// DS GAIN switches Q22 and Q24 together. With Q22 open, the second stage has 517 kΩ feedback.
			const Curve& c2 = _dsGain ? tables().s2hi : tables().s2lo;
			const double y = c2.adaa(m_adaaS2, w);
			m_adaaS2 = w;
			return y;
		}

		// ---------------- filters ----------------
		struct Biquad	// TDF2 lowpass
		{
			double b{}, a1{}, a2{}, h0{}, h1{};

			void set(const double _hz, const double _q, const double _fs)
			{
				const double k = std::tan(kPi * _hz / _fs);
				const double ia0 = 1.0 / (1.0 + k * (k + 1.0 / _q));
				a1 = 2.0 * (k * k - 1.0) * ia0;
				a2 = (1.0 + k * (k - 1.0 / _q)) * ia0;
				b = k * k * ia0;
				h0 = h1 = 0.0;
			}

			void clear() { h0 = h1 = 0.0; }

			double tick(const double _x)
			{
				const double t = b * _x;
				const double y = t + h0;
				h0 = t + t - a1 * y + h1;
				h1 = t - a2 * y;
				return y;
			}
		};

		struct OnePole
		{
			double g{}, a{}, h{};
			bool hp{};

			void setLp(const double _hz, const double _fs)
			{
				const double k = std::tan(kPi * _hz / _fs);
				g = k / (k + 1.0); a = (k - 1.0) / (k + 1.0); h = 0.0; hp = false;
			}

			void setHp(const double _hz, const double _fs)
			{
				const double k = std::tan(kPi * _hz / _fs);
				g = 1.0 / (k + 1.0); a = (k - 1.0) / (k + 1.0); h = 0.0; hp = true;
			}

			void clear() { h = 0.0; }

			double tick(const double _x)
			{
				const double t = g * _x;
				const double y = t + h;
				h = hp ? (-t - a * y) : (t - a * y);
				return y;
			}
		};

		// ---------------- polyphase-allpass halfbands (~-70 dB stopband) ----------------
		struct Allpass1
		{
			double x1{}, y1{};

			double tick(const double _x, const double _a)
			{
				const double y = _a * (_x - y1) + x1;
				x1 = _x; y1 = y;
				return y;
			}
		};

		static constexpr double kHbA0a = 0.07969454, kHbA0b = 0.54501336;	// even path
		static constexpr double kHbA1a = 0.28346751, kHbA1b = 0.83428529;	// odd path

		struct HalfbandUp
		{
			Allpass1 p0a, p0b, p1a, p1b;

			void tick(const double _x, double& _o0, double& _o1)
			{
				_o0 = p0b.tick(p0a.tick(_x, kHbA0a), kHbA0b);
				_o1 = p1b.tick(p1a.tick(_x, kHbA1a), kHbA1b);
			}
		};

		struct HalfbandDown
		{
			Allpass1 p0a, p0b, p1a, p1b;
			double prevOdd{};	// the z^-1 on the odd branch of H = A0(z^2) + z^-1 A1(z^2)

			double tick(const double _x0, const double _x1)
			{
				const double y = 0.5 * (p0b.tick(p0a.tick(_x0, kHbA0a), kHbA0b)
				                      + p1b.tick(p1a.tick(prevOdd, kHbA1a), kHbA1b));
				prevOdd = _x1;
				return y;
			}
		};

		// 8th-order elliptic LPF at the 2x rate (passband 0.422 fs, 0.08 dB
		// ripple, <=-53 dB from 0.5 fs) - the return ADC's decimation filter
		struct EllipticAA
		{
			struct Sos { double b0, b1, b2, a1, a2; };

			double z[4][2]{};

			double tick(double _x)
			{
				static constexpr Sos kSos[4] =
				{
					{ 0.00789396787921922, 0.014304059486758298, 0.0078939678792192183, -0.96726867220840151, 0.28826287862103328 },
					{ 1.0, 0.94458401955451943, 1.0000000000000002, -0.7448085391130852, 0.50731851324218757 },
					{ 1.0, 0.36009035108119902, 1.0, -0.52427511408239735, 0.74584272275950414 },
					{ 1.0, 0.12916378851873517, 0.99999999999999989, -0.42005065735695246, 0.92302790017397507 },
				};
				for(int i = 0; i < 4; ++i)
				{
					const auto& s = kSos[i];
					const double y = s.b0 * _x + z[i][0];
					z[i][0] = s.b1 * _x - s.a1 * y + z[i][1];
					z[i][1] = s.b2 * _x - s.a2 * y;
					_x = y;
				}
				return _x;
			}
		};

		double m_opampRail {14.0};

		Biquad m_recon;
		OnePole m_ctrlLp, m_postLp, m_hp16, m_hp22;
		HalfbandUp m_up32, m_up64;
		HalfbandDown m_down64;
		EllipticAA m_ellip;
		double m_adaaS1{}, m_adaaS2{};
	};

} // namespace boss
