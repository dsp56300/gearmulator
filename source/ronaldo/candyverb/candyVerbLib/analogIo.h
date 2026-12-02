#pragma once
#include <array>
#include <complex>
#include <cstdint>

namespace candyVerbLib
{
	// Voltage-domain schematic model.
	class AnalogIo
	{
	public:
		static constexpr unsigned Rate = 256000, DspRate = 32000, Factor = Rate / DspRate;
		struct Calibration
		{
			// Explicit stream reference levels, not inferred device gain.
			double inputVoltsPerFullScale = 0.112; // 224 mVpp service-test sine
			double outputVoltsPerFullScale = 0.35; // the unit runs near unity gain: ~10 dB over the input reference
			double railVolts = 15.0; // supply bound; actual overload knee needs measurement
			double dacFullScaleAmps = 0.001, dacOffsetAmps = 0.0;
			std::array<double, 16> dacBitErrorAmps{}; // LSB first, shared by ADC and DAC
			double comparatorOffsetVolts = 0.1175; // measured on the DAC bus: 500 codes of converter offset
			double inputHoldRetention = 1.0, outputHoldRetention = 1.0;
			double inputAcquisitionRetention = 0.0, dacSettlingRetention = 0.0;
			double outputAcquisitionRetention = 0.0; // fraction of preceding shared-DAC current
			// LPF modules: cutoff is known, internal poles/load are not published.
			unsigned lpfOrder = 6; // explicit Butterworth hypothesis, change after measurements
			double inputLpfLoadOhms = 2200.0, outputLpfLoadOhms = 2200.0;
			double inputLpfGain = 0.91, outputLpfGain = 1.0;
			double inputLpfHz = 12000, outputLpfHz = 14400;
			double adcInputOhms = 7700; // R234 4.7k in series with the PCM54's 3k
			double dacIvOhms = 2580; // R56 2.7k + trim; fitted to the measured loop gain
			double holdBufferGain = 0.76; // FET followers, 875 mVpp in / 665 mVpp out in the service notes
			bool measuredLpf = true; // modules as measured on a unit; false = Butterworth at the rated cutoff
		};
		struct Controls
		{
			double input = 512.0 / 1023, balance = 512.0 / 1023;
			bool lowLevel = true;
		};
		using Stereo = std::array<double, 2>;
		AnalogIo();
		explicit AnalogIo(const Calibration& _calibration);
		void configure(const Calibration& _calibration); // validates and resets history
		void reset();
		void setControls(const Controls& _controls);
		const Calibration& calibration() const { return m_calibration; }
		// The same circuit split for a host stream (see HostLink): the head amplifiers, BALANCE and the output stage
		// run at the host rate, so the direct signal is never resampled; feedTick and wetTick are the converter side
		// at Rate. Per host sample hostHead, then per tick feedTick(feedVolts(head)) and wetTick, then hostOutput.
		void setHostRate(double _rate);
		Stereo hostHead(Stereo _jackVolts);
		Stereo hostOutput(Stereo _head, Stereo _wet, bool _mute, bool _dryOnly = false);
		static double feedVolts(Stereo _head) { return -(_head[0] + _head[1]) * 22000 / 47000; } // IC36b mono sum
		void feedTick(double _volts);
		Stereo wetTick(); // the wet leg up to BALANCE
		// `_back`: how far before the end of the current tick the event happened, 0..1 of a tick
		// (the DSP frame is not a whole number of ticks while the firmware stretches it).
		int16_t sampleAdc(double _back = 0);
		void writeDac(int16_t _a, int16_t _b, double _back = 0);
		double dacCurrent(int16_t _code) const;
		static double outputGain(bool _lowLevel);
		static Stereo balanceWeights(double _position);
		static Stereo balanceOhms(double _position); // dry, wet wiper-to-ground resistance
		static std::complex<double> preEmphasis(double _hz);

	private:
		struct Filter
		{
			double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
			void set(std::array<double, 3> _numerator, std::array<double, 3> _denominator, double _rate = Rate);
			double tick(double _x);
			void reset() { z1 = z2 = 0; }
		};
		// Direct path: input coupling, head amplifier, head coupling, then after BALANCE the output stage. Built at
		// Rate for inputTick/outputTick and at the host rate for hostHead/hostOutput.
		struct DryStage
		{
			double rate = 0;
			std::array<Filter, 2> inputCoupling, headFilter, headCoupling, mixOutCoupling, jackCoupling;
		};
		static Filter highpass(double _r, double _c, double _rate = Rate);
		static Filter lowpass(double _r, double _c);
		static Filter headFilter(double _position);
		static Filter headFilter(double _position, double _rate);
		void buildDryStage(DryStage& _stage, double _rate) const;
		void setHeadFilter(DryStage& _stage) const;
		Stereo headTick(DryStage& _stage, Stereo _jackVolts);
		Stereo outputStage(DryStage& _stage, Stereo _head, Stereo _wet, bool _mute, bool _dryOnly);
		static Filter preFilter();
		static Filter deFilter();
		void buildLpf(std::array<Filter, 3>& _filters, double _frequency, bool _input);
		double limit(double _volts) const;
		Calibration m_calibration;
		bool m_hasDacBitErrors = false;
		double m_inputFrameRetention = 1;
		Controls m_controls;
		Stereo m_head{}, m_dacHold{};
		int16_t convert(double _held, double& _current, std::array<int16_t, 16>* _trials) const;
		double m_adcInput = 0, m_adcInputPrevious = 0, m_inputHold = 0, m_sharedCurrent = 0;
		Stereo m_dacPending{};
		bool m_hasDacPending = false;
		Stereo m_balanceWeights{};
		double m_pad = 1, m_outputGain = 1;
		DryStage m_dry, m_hostDry;
		Filter m_mix, m_mixCoupling, m_preCoupling, m_pre;
		std::array<Filter, 3> m_inputLpf;
		std::array<std::array<Filter, 3>, 2> m_outputLpf;
		std::array<Filter, 2> m_de, m_deRf, m_deCoupling, m_bufferCoupling, m_wetCoupling;
	};
} // namespace candyVerbLib
