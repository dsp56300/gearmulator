#include "analogIo.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace candyVerbLib
{
	namespace
	{
		constexpr double Pi = 3.14159265358979323846;
		double parallel(double a, double b) { return a * b / (a + b); }
	} // namespace
	void AnalogIo::Filter::set(std::array<double, 3> n, std::array<double, 3> d, double rate)
	{
		// Continuous-time polynomial in ascending powers of s, bilinear at `rate`.
		const double k = 2.0 * rate;
		const auto transform = [k](auto p)
		{
			return std::array<double, 3>{p[0] + k * p[1] + k * k * p[2], 2 * p[0] - 2 * k * k * p[2],
										 p[0] - k * p[1] + k * k * p[2]};
		};
		const auto b = transform(n), a = transform(d);
		b0 = b[0] / a[0];
		b1 = b[1] / a[0];
		b2 = b[2] / a[0];
		a1 = a[1] / a[0];
		a2 = a[2] / a[0];
		// Cancel the artificial z=-1 pole for first-order sections.
		if (n[2] == 0 && d[2] == 0)
		{
			b0 = (n[0] + k * n[1]) / (d[0] + k * d[1]);
			b1 = (n[0] - k * n[1]) / (d[0] + k * d[1]);
			b2 = 0;
			a1 = (d[0] - k * d[1]) / (d[0] + k * d[1]);
			a2 = 0;
		}
	}
	double AnalogIo::Filter::tick(double x)
	{
		const double y = b0 * x + z1;
		z1 = b1 * x - a1 * y + z2;
		z2 = b2 * x - a2 * y;
		return y;
	}
	AnalogIo::Filter AnalogIo::highpass(double r, double c, double rate)
	{
		Filter f;
		f.set({0, r * c, 0}, {1, r * c, 0}, rate);
		return f;
	}
	AnalogIo::Filter AnalogIo::lowpass(double r, double c)
	{
		Filter f;
		f.set({1, 0, 0}, {1, r * c, 0});
		return f;
	}
	AnalogIo::Filter AnalogIo::headFilter(double p)
	{
		// R190/R191/C152 ground leg; (VR11+R192) || C147 feedback.
		const double g1 = 1.0 / 3300, g2 = 1.0 / 100000;
		const double gf = 1.0 / (820 + 100000 * p), c = 10e-6, cf = 22e-12;
		const std::array<double, 3> d{gf * (g1 + g2) + g1 * g2, gf * c + cf * (g1 + g2), cf * c};
		Filter f;
		f.set({d[0], d[1] + g1 * c, d[2]}, d);
		return f;
	}
	AnalogIo::Filter AnalogIo::headFilter(double p, double rate)
	{
		// The same stage at a host rate, where C147's corner (72 kHz and up) can sit above Nyquist and the bilinear
		// transform would pull it into the audio band (-4 dB at 20 kHz at 44.1 kHz). Factored into the C152 section,
		// bilinear, and the C147 section, one pole matched in magnitude at DC, a quarter of the rate and Nyquist:
		// within 0.06 dB of the circuit up to 20 kHz from 44.1 kHz up.
		const double g1 = 1.0 / 3300, g2 = 1.0 / 100000;
		const double gf = 1.0 / (820 + 100000 * std::clamp(p, 0.0, 1.0)), c = 10e-6, cf = 22e-12;
		const std::array<double, 3> d{gf * (g1 + g2) + g1 * g2, gf * c + cf * (g1 + g2), cf * c};
		const std::array<double, 3> n{d[0], d[1] + g1 * c, d[2]};
		// Real roots of q0 + q1 s + q2 s^2, slow then fast.
		const auto roots = [](const std::array<double, 3>& q)
		{
			const double fast = -(q[1] + std::sqrt(q[1] * q[1] - 4 * q[0] * q[2])) / (2 * q[2]);
			return std::pair{q[0] / (q[2] * fast), fast};
		};
		const auto [zl, zh] = roots(n);
		const auto [pl, ph] = roots(d);
		// C152 section (s - zl) / (s - pl), bilinear; the gain n2/d2 = 1 times zh/ph goes with it.
		const double k = 2 * rate, gain = zh / ph / (k - pl);
		const double l0 = (k - zl) * gain, l1 = (-k - zl) * gain, la = (-k - pl) / (k - pl);
		// C147 section (1 - s/zh) / (1 - s/ph) as (h0 + h1 z^-1) / (1 - q z^-1).
		const auto magnitude = [zh = zh, ph = ph](double hz)
		{
			const std::complex<double> s(0, 2 * Pi * hz);
			return std::abs((1.0 - s / zh) / (1.0 - s / ph));
		};
		const double nyquist = magnitude(rate / 2), quarter = magnitude(rate / 4);
		// |H|^2 at a quarter of the rate is (h0^2 + h1^2) / (1 + q^2); with h0 + h1 = 1 - q and h0 - h1 = N (1 + q):
		// a q^2 + b q + a = 0, whose roots are q and 1/q.
		const double a = (1 + nyquist * nyquist) / 2 - quarter * quarter, b = nyquist * nyquist - 1;
		double q = std::exp(ph / rate);
		if (std::abs(a) > 1e-12 && b * b > 4 * a * a)
		{
			const double r = (-b - std::copysign(std::sqrt(b * b - 4 * a * a), b)) / (2 * a);
			q = std::abs(r) < 1 ? r : 1 / r;
		}
		const double h0 = ((1 - q) + nyquist * (1 + q)) / 2, h1 = ((1 - q) - nyquist * (1 + q)) / 2;
		Filter f;
		f.b0 = l0 * h0;
		f.b1 = l0 * h1 + l1 * h0;
		f.b2 = l1 * h1;
		f.a1 = la - q;
		f.a2 = -la * q;
		return f;
	}
	AnalogIo::Filter AnalogIo::preFilter()
	{
		// -Zf / Zi, Zi = 18k || (4.7k + 1/sC157); Zf = 56k || C156.
		constexpr double tz = (18000 + 4700) * 1.8e-9, tp = 4700 * 1.8e-9, tf = 56000 * 5e-12;
		Filter f;
		f.set({-56000.0 / 18000, -56000.0 / 18000 * tz, 0}, {1, tp + tf, tp * tf});
		return f;
	}
	AnalogIo::Filter AnalogIo::deFilter()
	{
		// -[47k || (15k + 1/sC74) || C75] / [10k || (10k + 1/sC76)].
		// Factor the feedback quadratic into a slow pole here and a fast pole in m_deRf.
		constexpr double ti = 10000 * 2.7e-9, tz = 15000 * 1e-9;
		constexpr double sum = 62000 * 1e-9 + 47000 * 6e-12, product = 47000 * 15000 * 1e-9 * 6e-12;
		const double tp = (sum + std::sqrt(sum * sum - 4 * product)) / 2;
		Filter f;
		f.set({-4.7, -4.7 * (tz + 2 * ti), -4.7 * tz * 2 * ti}, {1, tp + ti, tp * ti});
		return f;
	}
	std::complex<double> AnalogIo::preEmphasis(double hz)
	{
		const std::complex<double> s(0, 2 * Pi * hz);
		return -56000.0 / 18000 * (1.0 + s * (22700 * 1.8e-9)) /
			((1.0 + s * (4700 * 1.8e-9)) * (1.0 + s * (56000 * 5e-12)));
	}
	double AnalogIo::outputGain(bool low)
	{
		// The −20 position removes the input pad and attenuates the output by 24 dB.
		// The model uses the input pad ratio for the unidentified output network.
		const double pad = parallel(3900, 165000) / (56000 + parallel(3900, 165000));
		return (1 + 68000.0 / 18000) * (low ? pad : 1.0);
	}
	AnalogIo::Stereo AnalogIo::balanceWeights(double position)
	{
		// VR10 wipers are grounded; solve dry endpoint, wet endpoint, and 220k summing input.
		const double p = std::clamp(position, 0.0, 1.0);
		const double gd = 1.0 / 18000, gw = 1.0 / 4700, gs = 1.0 / 56000, gl = 1.0 / 220000;
		const auto ohms = balanceOhms(p);
		const double ad = gd + gs + 1 / ohms[0];
		const double aw = gw + gs + 1 / ohms[1];
		const double den = 2 * gs + gl - gs * gs / ad - gs * gs / aw;
		return {gs * gd / ad / den, gs * gw / aw / den};
	}
	AnalogIo::Stereo AnalogIo::balanceOhms(double position)
	{
		// Both paths stay at full level at centre. Each gang falls from 50 kΩ to zero over the other half of its travel.
		const double p = std::clamp(position, 0.0, 1.0);
		return {std::max(1e-6, 50000 * std::min(1.0, 2 * (1 - p))), std::max(1e-6, 50000 * std::min(1.0, 2 * p))};
	}
	AnalogIo::AnalogIo() { configure(Calibration{}); }
	AnalogIo::AnalogIo(const Calibration& c) { configure(c); }
	void AnalogIo::configure(const Calibration& c)
	{
		const auto positive = [](double v) { return std::isfinite(v) && v > 0; };
		if (!positive(c.inputVoltsPerFullScale) || !positive(c.outputVoltsPerFullScale) || !positive(c.railVolts) ||
			!positive(c.dacFullScaleAmps) || !positive(c.adcInputOhms) || !positive(c.dacIvOhms) ||
			!positive(c.holdBufferGain) || !positive(c.inputLpfLoadOhms) || !positive(c.outputLpfLoadOhms) ||
			!positive(c.inputLpfGain) || !positive(c.outputLpfGain) || !positive(c.inputLpfHz) ||
			!positive(c.outputLpfHz) || c.inputLpfHz >= Rate / 2 || c.outputLpfHz >= Rate / 2 ||
			!std::isfinite(c.dacOffsetAmps) || !std::isfinite(c.comparatorOffsetVolts) ||
			!(c.inputHoldRetention > 0 && c.inputHoldRetention <= 1) ||
			!(c.outputHoldRetention > 0 && c.outputHoldRetention <= 1) ||
			!(c.inputAcquisitionRetention >= 0 && c.inputAcquisitionRetention < 1) ||
			!(c.dacSettlingRetention >= 0 && c.dacSettlingRetention < 1) ||
			!(c.outputAcquisitionRetention >= 0 && c.outputAcquisitionRetention < 1) ||
			(c.lpfOrder != 2 && c.lpfOrder != 4 && c.lpfOrder != 6))
			throw std::invalid_argument("Invalid DEP-5 analog calibration");
		for (auto e : c.dacBitErrorAmps)
			if (!std::isfinite(e))
				throw std::invalid_argument("Invalid PCM54 bit error");
		m_calibration = c;
		m_hasDacBitErrors = std::any_of(c.dacBitErrorAmps.begin(), c.dacBitErrorAmps.end(),
			[](double _error) { return _error != 0; });
		m_inputFrameRetention = std::pow(c.inputHoldRetention, 16);
		buildDryStage(m_dry, Rate);
		if (m_hostDry.rate > 0)
			buildDryStage(m_hostDry, m_hostDry.rate);
		for (unsigned i = 0; i < 2; ++i)
		{
			m_de[i] = deFilter();
			constexpr double sum = 62000 * 1e-9 + 47000 * 6e-12, product = 47000 * 15000 * 1e-9 * 6e-12;
			const double fast = 2 * product / (sum + std::sqrt(sum * sum - 4 * product));
			m_deRf[i] = lowpass(1, fast);
			m_deCoupling[i] = highpass(2700 + parallel(2200, c.outputLpfLoadOhms), 10e-6);
			m_bufferCoupling[i] = highpass(2670, 10e-6);
			buildLpf(m_outputLpf[i], c.outputLpfHz, false);
		}
		m_mix = lowpass(22000, 5e-12);
		m_mixCoupling = highpass(3300 + parallel(4700, c.inputLpfLoadOhms), 10e-6);
		m_preCoupling = highpass(18000, 10e-6);
		m_pre = preFilter();
		buildLpf(m_inputLpf, c.inputLpfHz, true);
		setControls(m_controls);
		reset();
	}
	void AnalogIo::buildLpf(std::array<Filter, 3>& filters, double frequency, bool input)
	{
		filters = {};
		if (m_calibration.measuredLpf)
		{
			// Module response parameters in pole frequency, Q and notch frequency order. Zero disables the notch.
			struct Section
			{
				double pole, q, notch;
			};
			static constexpr Section in[3]{{6710, 0.606, 16406}, {9662, 2.014, 19764}, {12014, 10.573, 19764}};
			static constexpr Section out[3]{{11699, 0.666, 20739}, {14175, 5.324, 20739}, {0, 0, 0}};
			const auto warp = [](double hz) { return 2 * Rate * std::tan(Pi * hz / Rate); };
			for (unsigned i = 0; i < 3; ++i)
			{
				const auto& s = (input ? in : out)[i];
				if (s.pole == 0)
					continue;
				const double wp = warp(s.pole), wz = s.notch ? warp(s.notch) : 0;
				filters[i].set({1, 0, wz ? 1 / (wz * wz) : 0}, {1, 1 / (s.q * wp), 1 / (wp * wp)});
			}
			return;
		}
		// Published cutoff, provisional module topology; prewarp only the module cutoff.
		const double w = 2 * Rate * std::tan(Pi * frequency / Rate);
		for (unsigned i = 0; i < m_calibration.lpfOrder / 2; ++i)
		{
			const double q = 1 / (2 * std::sin((2 * i + 1) * Pi / (2 * m_calibration.lpfOrder)));
			filters[i].set({w * w, 0, 0}, {w * w, w / q, 1});
		}
	}
	void AnalogIo::setControls(const Controls& c)
	{
		if (!std::isfinite(c.input) || !std::isfinite(c.balance))
			throw std::invalid_argument("Invalid analog control");
		m_controls = c;
		m_controls.input = std::clamp(c.input, 0.0, 1.0);
		m_controls.balance = std::clamp(c.balance, 0.0, 1.0);
		setHeadFilter(m_dry);
		if (m_hostDry.rate > 0)
			setHeadFilter(m_hostDry);
		m_pad = c.lowLevel ? 1.0 : parallel(3900, 165000) / (56000 + parallel(3900, 165000));
		m_balanceWeights = balanceWeights(m_controls.balance);
		const auto balance = balanceOhms(m_controls.balance);
		const double dryLoad = parallel(18000, balance[0]);
		const double sumLoad = parallel(220000, 56000 + dryLoad);
		const double wetLoad = parallel(balance[1], 56000 + sumLoad);
		for (auto& f : m_wetCoupling)
		{
			auto n = highpass(4700 + wetLoad, 10e-6);
			n.z1 = f.z1;
			n.z2 = f.z2;
			f = n;
		}
		m_outputGain = outputGain(c.lowLevel);
	}
	void AnalogIo::reset()
	{
		m_head = m_dacHold = {};
		m_adcInput = m_adcInputPrevious = m_inputHold = m_sharedCurrent = 0;
		m_hasDacPending = false;
		for (auto* stage : {&m_dry, &m_hostDry})
			for (auto* bank : {&stage->inputCoupling, &stage->headFilter, &stage->headCoupling, &stage->mixOutCoupling,
							   &stage->jackCoupling})
				for (auto& f : *bank)
					f.reset();
		for (auto* bank : {&m_de, &m_deRf, &m_deCoupling, &m_bufferCoupling, &m_wetCoupling})
			for (auto& f : *bank)
				f.reset();
		for (auto* f : {&m_mix, &m_mixCoupling, &m_preCoupling, &m_pre})
			f->reset();
		for (auto& f : m_inputLpf)
			f.reset();
		for (auto& bank : m_outputLpf)
			for (auto& f : bank)
				f.reset();
	}
	double AnalogIo::limit(double v) const { return std::clamp(v, -m_calibration.railVolts, m_calibration.railVolts); }
	void AnalogIo::buildDryStage(DryStage& stage, double rate) const
	{
		stage.rate = rate;
		for (unsigned i = 0; i < 2; ++i)
		{
			stage.inputCoupling[i] = highpass(330000, 10e-6, rate);
			stage.headCoupling[i] = highpass(18000, 10e-6, rate); // reduced load model; see report
			stage.mixOutCoupling[i] = highpass(220000, 10e-6, rate);
			stage.jackCoupling[i] =
				highpass(10100, 47e-6, rate); // 100 ohm series / 10k shunt; external load assumed high impedance
		}
		setHeadFilter(stage);
	}
	void AnalogIo::setHeadFilter(DryStage& stage) const
	{
		// Preserve histories when rotating pots.
		for (auto& f : stage.headFilter)
		{
			auto n = stage.rate == Rate ? headFilter(m_controls.input) : headFilter(m_controls.input, stage.rate);
			n.z1 = f.z1;
			n.z2 = f.z2;
			f = n;
		}
	}
	void AnalogIo::setHostRate(double rate)
	{
		if (!(std::isfinite(rate) && rate > 0))
			throw std::invalid_argument("Invalid host rate");
		m_hostDry = {};
		buildDryStage(m_hostDry, rate);
	}
	AnalogIo::Stereo AnalogIo::headTick(DryStage& stage, Stereo volts)
	{
		Stereo head;
		for (unsigned i = 0; i < 2; ++i)
			head[i] = stage.headCoupling[i].tick(
				limit(stage.headFilter[i].tick(stage.inputCoupling[i].tick(volts[i] * m_pad))));
		return head;
	}
	AnalogIo::Stereo AnalogIo::hostHead(Stereo volts) { return headTick(m_hostDry, volts); }
	void AnalogIo::feedTick(double volts)
	{
		double mono = limit(m_mix.tick(volts));
		mono = m_mixCoupling.tick(mono) * parallel(4700, m_calibration.inputLpfLoadOhms) /
			(3300 + parallel(4700, m_calibration.inputLpfLoadOhms));
		for (auto& f : m_inputLpf)
			mono = f.tick(mono);
		m_adcInputPrevious = m_adcInput;
		m_adcInput = limit(m_pre.tick(m_preCoupling.tick(mono * m_calibration.inputLpfGain)));
	}
	double AnalogIo::dacCurrent(int16_t code) const
	{
		// Positive signed code sinks current. Same physical transfer is used in every SAR trial.
		double current = -double(code) * m_calibration.dacFullScaleAmps / 32768 + m_calibration.dacOffsetAmps;
		if (!m_hasDacBitErrors)
			return current;
		const uint16_t bits = uint16_t(code) ^ 0x8000; // monotone bipolar search domain
		for (unsigned i = 0; i < 16; ++i)
			if (bits & (1u << i))
				current += m_calibration.dacBitErrorAmps[i];
		return current;
	}
	int16_t AnalogIo::convert(double held, double& current, std::array<int16_t, 16>* trials) const
	{
		uint16_t result = 0;
		for (int bit = 15; bit >= 0; --bit)
		{
			const uint16_t trial = result | uint16_t(1u << bit);
			const int16_t signedCode = int16_t(int32_t(trial) - 32768);
			if (trials)
				(*trials)[15 - bit] = signedCode;
			// held / (R234 + internal 3k) + I_DAC = 0 at the comparator.
			current = dacCurrent(signedCode) * (1 - m_calibration.dacSettlingRetention) +
				current * m_calibration.dacSettlingRetention;
			if (held + m_calibration.comparatorOffsetVolts >= -m_calibration.adcInputOhms * current)
				result = trial;
			held *= m_calibration.inputHoldRetention;
		}
		return int16_t(int32_t(result) - 32768);
	}
	int16_t AnalogIo::sampleAdc(double back)
	{
		const double input = m_adcInput - back * (m_adcInput - m_adcInputPrevious);
		m_inputHold = input * (1 - m_calibration.inputAcquisitionRetention) +
			m_inputHold * m_calibration.inputAcquisitionRetention;
		const auto code = convert(m_inputHold, m_sharedCurrent, nullptr);
		m_inputHold *= m_inputFrameRetention;
		return code;
	}
	void AnalogIo::writeDac(int16_t a, int16_t b, double back)
	{
		const std::array<int16_t, 2> codes{a, b};
		for (unsigned i = 0; i < 2; ++i)
		{
			m_sharedCurrent = dacCurrent(codes[i]) * (1 - m_calibration.outputAcquisitionRetention) +
				m_sharedCurrent * m_calibration.outputAcquisitionRetention;
			const double hold = -m_calibration.dacIvOhms * m_calibration.holdBufferGain * m_sharedCurrent;
			// The step fell `back` ticks before this one, inside the tick already output: this tick carries
			// that tick's mean of the old and the new level, the next one the new level (one tick late, for every
			// step alike). Taking back == 0 as "new level now" put those steps a tick early: with a stretched
			// sample clock 1 frame in 80 jittered by 3.9 us, a signal-dependent HF noise floor.
			m_dacPending[i] = hold;
			m_dacHold[i] = m_dacHold[i] * (1 - back) + hold * back;
		}
		m_hasDacPending = true;
	}
	AnalogIo::Stereo AnalogIo::hostOutput(Stereo head, Stereo wet, bool mute, bool dryOnly)
	{
		return outputStage(m_hostDry, head, wet, mute, dryOnly);
	}
	AnalogIo::Stereo AnalogIo::outputStage(DryStage& stage, Stereo head, Stereo wet, bool mute, bool dryOnly)
	{
		const auto weights = dryOnly ? balanceWeights(0) : m_balanceWeights;
		Stereo out;
		for (unsigned i = 0; i < 2; ++i)
		{
			const double mix = head[i] * weights[0] + (dryOnly ? 0 : wet[i]) * weights[1];
			out[i] =
				stage.jackCoupling[i].tick(limit(stage.mixOutCoupling[i].tick(mix) * m_outputGain)) * (10000.0 / 10100);
			if (mute)
				out[i] = 0; // firmware output mute, switch transient not characterized
		}
		return out;
	}
	AnalogIo::Stereo AnalogIo::wetTick()
	{
		Stereo out;
		for (unsigned i = 0; i < 2; ++i)
		{
			double wet = limit(m_de[i].tick(m_deRf[i].tick(m_dacHold[i])));
			wet = m_deCoupling[i].tick(wet) * parallel(2200, m_calibration.outputLpfLoadOhms) /
				(2700 + parallel(2200, m_calibration.outputLpfLoadOhms));
			for (auto& f : m_outputLpf[i])
				wet = f.tick(wet);
			wet = m_bufferCoupling[i].tick(
				limit(wet * (2200.0 / 2670) * m_calibration.outputLpfGain * (1 + 4700.0 / 2700)));
			out[i] = m_wetCoupling[i].tick(wet);
			if (m_hasDacPending)
				m_dacHold[i] = m_dacPending[i];
			m_dacHold[i] *= m_calibration.outputHoldRetention;
		}
		m_hasDacPending = false;
		return out;
	}
} // namespace candyVerbLib
