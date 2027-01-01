#pragma once
#include <array>
#include <complex>
#include <cstdint>

namespace digiSpaceLib
{
    // The RE-3's analog circuit in volts, read off the service notes (first edition, March 1989): the rear jack board
    // with LEVEL at +4 (line amplifier, direct path, output amplifiers, meter rectifiers) and the converter side of the
    // main board (input filter, pre-emphasis, the PCM54 as ADC and DAC, de-emphasis, output filters).
    //
    // Not on the unit, kept as the plugin's controls: INPUT, a level trim ahead of LINE IN, and BALANCE, which stands
    // for the DIRECT switch: centre is the unit with DIRECT on, fully effect the unit with DIRECT at CANCEL.
    //
    // The unit is mono in: both stream channels go through a line amplifier of their own, the direct signal stays
    // stereo, the effect is fed their mean.
    //
    // Not in the service notes, and assumed:
    // - the three GM-606 filter modules (sealed): flat up to 12 kHz, as the unit's rated effect response needs them
    //   to be, between the circuit's own terminations
    // - the analog switches' on resistance in the ADC's input leg (150 ohms of 7.42k)
    // - the meter driver's thresholds (IR2E02): the panel's figures, as steps below the +12 LED
    // - op-amp overload: a hard bound below the supply
    class AnalogIo
    {
    public:
        static constexpr unsigned Rate = 256000, DspRate = 32000, Factor = Rate / DspRate;
        static constexpr unsigned MeterLeds = 6;
        // LINE IN to OUTPUT through the direct path: IC5B -1, the +4 pad R36/R37, IC5A 3.7, IC3 -4.7, then R23 into
        // R26 || R24. +0.29 dB.
        static constexpr double DirectGain = 2200.0 / 35200 * 3.7 * 4.7 * (100000.0 / 11) / (470 + 100000.0 / 11);
        static constexpr double UnityInput = 348.0 / 1023; // the INPUT position that leaves the level alone (34 %)

        struct Calibration
        {
            // The host stream in volts at the jacks. Full scale is +6 dBu at LINE IN: the converter clips 7.7 dB above
            // that at 1 kHz (+13.7 dBu) and just above it at the top of the band, where the pre-emphasis has added
            // 7 dB. The output reference takes the direct path's gain out, so the direct signal keeps its level.
            double inputVoltsPerFullScale = 2.1862;
            double outputVoltsPerFullScale = 2.1862 * DirectGain;
            double railVolts = 13.5; // op-amp swing on +-15 V; the knee is not characterized
            double dacFullScaleAmps = 0.001; // PCM54, +-1 mA
            // R36 470 + IC3d's on resistance + R37 6.8k: the held input against the DAC's current at the comparator
            double adcInputOhms = 470 + 150 + 6800;
            // The I/V converter's feedback, R34 4.7k + VR1 20k. Zero: trimmed as the service notes say, in the test
            // mode's BYPASS (the reverb chip passes the input on unchanged) for +4 dBm out from +4 dBm at 1 kHz in
            double dacIvOhms = 0;
        };
        struct Controls
        {
            double input = UnityInput, balance = 0.5; // 0..1
        };
        using Stereo = std::array<double, 2>;

        AnalogIo();
        explicit AnalogIo(const Calibration& _calibration);
        void configure(const Calibration& _calibration); // validates and resets history
        void reset();
        void setControls(const Controls& _controls);
        const Calibration& calibration() const { return m_calibration; }
        double dacIvOhms() const { return m_ivOhms; } // as trimmed
        // The circuit split for a host stream (synthLib::HostRateBridge): the line amplifiers and the output
        // amplifiers run at the host rate, so the direct signal is never resampled; feedTick and wetTick are the
        // converter side at Rate. Per host sample hostHead, then per tick feedTick(feedVolts(head)) and wetTick, then
        // hostOutput.
        void setHostRate(double _rate);
        Stereo hostHead(Stereo _jackVolts); // LINE IN to the line amplifier's output, per channel
        Stereo hostOutput(Stereo _head, Stereo _wet); // the output amplifiers to the OUTPUT jacks
        static double feedVolts(const Stereo _head) { return (_head[0] + _head[1]) / 2; }
        void feedTick(double _volts); // mix amplifier to the ADC's input
        Stereo wetTick(); // DAC holds to the OUT A / OUT B lines of the jack board
        // `_back`: how far before the end of the current tick the event happened, 0..1 of a tick
        // (the DSP frame is not a whole number of ticks while the firmware stretches it).
        int16_t sampleAdc(double _back = 0);
        void writeDac(int16_t _a, int16_t _b, double _back = 0);
        // The level meter: how many of the six LEDs (-6, -3, 0, +3, +6, +12) the highest level since the last call
        // lit. It shows the greater of the ADC's input and the effect outputs.
        unsigned takeMeterLeds();
        double meterTopVolts() const { return m_meterTop; } // at the rectifiers, where the +12 LED lights

        static double inputGain(double _position);
        static Stereo balanceWeights(double _position); // direct, effect
        static std::complex<double> preEmphasis(double _hz); // at the ADC's input, from the input filter's output
        static std::complex<double> deEmphasis(double _hz);

    private:
        struct Filter
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            // Continuous-time polynomials in ascending powers of s, bilinear at `_rate`.
            void set(std::array<double, 3> _numerator, std::array<double, 3> _denominator, double _rate = Rate);
            double tick(double _x)
            {
                const double y = b0 * _x + z1;
                z1 = b1 * _x - a1 * y + z2;
                z2 = b2 * _x - a2 * y;
                return y;
            }
            void reset() { z1 = z2 = 0; }
            std::complex<double> response(double _hz, double _rate = Rate) const;
        };
        using Lpf = std::array<Filter, 4>;
        // The jack board's part of the direct path, at the host rate.
        struct HostStage
        {
            double rate = 0;
            std::array<Filter, 2> lineCoupling, lineAmp, directCoupling, outputCoupling;
        };
        static Filter highpass(double _r, double _c, double _rate = Rate);
        static Lpf lpfModule();
        static double lpfTick(Lpf& _lpf, double _x);
        void buildHostStage(double _rate);
        double limit(double _volts) const;

        Calibration m_calibration;
        Controls m_controls;
        double m_inputGain = 1, m_ivOhms = 0;
        Stereo m_balance{1, 1};
        HostStage m_host;
        Filter m_inputCoupling, m_pre;
        Lpf m_inputLpf;
        std::array<Lpf, 2> m_outputLpf;
        std::array<Filter, 2> m_de, m_deCoupling, m_outCoupling;
        double m_adcInput = 0, m_adcInputPrevious = 0;
        Stereo m_dacHold{}, m_dacPending{};
        bool m_hasDacPending = false;
        double m_meter = 0, m_meterPeak = 0, m_meterTop = 1, m_meterRelease = 1;
    };
} // namespace digiSpaceLib
