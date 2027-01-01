#include "analogIo.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace digiSpaceLib
{
    namespace
    {
        constexpr double Pi = 3.14159265358979323846;
        constexpr double parallel(const double _a, const double _b) { return _a * _b / (_a + _b); }

        // Rear jack board, LEVEL at +4. Coupling capacitors with a corner below 1 Hz are left out (C18, C17, the
        // output's C14/C10; on the main board C3).
        constexpr double Pad = 2200.0 / (33000 + 2200); // R36/R37 behind IC5B (-1, R43/R39 56k)
        constexpr double MixAmp = -15000.0 / 10000; // IC4A: R28 over R30, to the main board's IN
        constexpr double DirectAmp = -47000.0 / 10000; // IC3: R12/R13 over R34/R31
        constexpr double EffectAmp = -47000.0 / 22000; // IC3: R12/R13 over R20/R22
        constexpr double JackShunt = parallel(10000, 100000); // R26/R17 || R24/R18
        constexpr double JackDivider = JackShunt / (470 + JackShunt); // behind R23/R16
        // What the line amplifier's C15 drives: the mix amplifier's R30 and the two output amplifiers' R34, R31
        constexpr double DirectLoad = 10000.0 / 3;

        // Main board. The filter modules sit between 3.3k and about 3.4k on either side of the converters: the input
        // one sees R2 || R3, the output ones R11/R12 and, on the jack board, the output amplifier's 22k and the
        // meter's 6.8k.
        constexpr double LpfSource = 3300; // R1, R13/R14
        constexpr double InputLpfLoad = parallel(3900, 27000);
        constexpr double OutputLpfLoad = parallel(parallel(10000, 22000), 6800);
        constexpr double InputLpfDivider = InputLpfLoad / (LpfSource + InputLpfLoad);
        constexpr double OutputLpfDivider = OutputLpfLoad / (LpfSource + OutputLpfLoad);
        // Pre-emphasis, IC1a non-inverting: R6 feedback over [R4 || (R5 + C4)] + C2 to ground. 16.6 dB rising to
        // 25.6 dB between 1.4 and 4.0 kHz. C5 (22p across R6, 268 kHz) is left out.
        constexpr double PreR4 = 4700, PreR5 = 2200, PreR6 = 27000, PreC4 = 18e-9, PreC2 = 10e-6;
        constexpr std::array<double, 3> PreDenominator{1, (PreR4 + PreR5) * PreC4 + PreC2* PreR4,
                                                       PreC2 * PreR4 * PreR5* PreC4};
        constexpr std::array<double, 3> PreNumerator{1, PreDenominator[1] + PreR6* PreC2,
                                                     PreDenominator[2] + PreR6 * PreC2 * (PreR4 + PreR5) * PreC4};
        // De-emphasis, IC4a/IC5a inverting: R16/R17 || (R15/R18 + C12/C13) over R19/R20. -6.6 dB falling to -16.5 dB
        // between 1.3 and 4.0 kHz: with the pre-emphasis a shelf of -0.9 dB above 1.4 kHz, not a flat response.
        constexpr double DeRin = 10000, DeRf = 4700, DeRs = 2200, DeC = 18e-9;
        constexpr std::array<double, 3> DeNumerator{-DeRf / DeRin, -DeRf / DeRin * DeRs * DeC, 0};
        constexpr std::array<double, 3> DeDenominator{1, (DeRf + DeRs) * DeC, 0};

        // Meter, jack board: two inverting amplifiers into a diode each, the greater one to the LED driver. IC2B takes
        // the ADC's input (R5 10k over R4 15k). IC2A takes OUT A + OUT B through R19/R21 6.8k; its feedback R6 is
        // printed 56K, which would drive it into the supply at any effect level worth metering (8.2 times two
        // outputs, each half the line level when the effect is at unity). Taken as 5.6k: the effect then reads on
        // the input's scale, 1.4 dB below it at unity.
        constexpr double MeterInput = 10000.0 / 15000;
        constexpr double MeterEffect = 5600.0 / 6800;
        constexpr double MeterReleaseSeconds = 47000 * 1e-6; // R9 || C6 at the driver's rectifier
        constexpr std::array<double, AnalogIo::MeterLeds> MeterDb{-6, -3, 0, 3, 6, 12};
        // VR1 on the jack board: +12 dBm at 1 kHz at LINE IN just lights the +12 LED
        constexpr double MeterTrimHz = 1000;
        const double MeterTrimVolts = 0.7745966692 * std::pow(10.0, 12.0 / 20) * std::sqrt(2.0);

        constexpr double GainTrimHz = 1000; // VR1 on the main board: unity through the effect path at this frequency
    } // namespace

    void AnalogIo::Filter::set(const std::array<double, 3> _numerator, const std::array<double, 3> _denominator,
                               const double _rate)
    {
        const double k = 2.0 * _rate;
        if (_numerator[2] == 0 && _denominator[2] == 0)
        {
            // first order: no pole at z = -1
            const double a0 = _denominator[0] + k * _denominator[1];
            b0 = (_numerator[0] + k * _numerator[1]) / a0;
            b1 = (_numerator[0] - k * _numerator[1]) / a0;
            a1 = (_denominator[0] - k * _denominator[1]) / a0;
            b2 = a2 = 0;
            return;
        }
        const auto transform = [k](const std::array<double, 3>& _p)
        {
            return std::array<double, 3>{_p[0] + k * _p[1] + k * k * _p[2], 2 * _p[0] - 2 * k * k * _p[2],
                                         _p[0] - k * _p[1] + k * k * _p[2]};
        };
        const auto b = transform(_numerator), a = transform(_denominator);
        b0 = b[0] / a[0];
        b1 = b[1] / a[0];
        b2 = b[2] / a[0];
        a1 = a[1] / a[0];
        a2 = a[2] / a[0];
    }

    std::complex<double> AnalogIo::Filter::response(const double _hz, const double _rate) const
    {
        const auto z1 = std::polar(1.0, -2 * Pi * _hz / _rate), z2 = z1 * z1;
        return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
    }

    AnalogIo::Filter AnalogIo::highpass(const double _r, const double _c, const double _rate)
    {
        Filter f;
        f.set({0, _r * _c, 0}, {1, _r * _c, 0}, _rate);
        return f;
    }

    AnalogIo::Lpf AnalogIo::lpfModule()
    {
        // GM-606: a sealed three-pin module, the same part ahead of the ADC and behind each DAC hold; its response is
        // not published. The unit is rated 20 Hz to 12 kHz (-3 dB) through the effect. The coupling capacitors give
        // the 20 Hz, and at 12 kHz the output holds (sin(x) / x, -2.1 dB) and the emphasis pair (-0.9 dB) use up the
        // 3 dB: the modules are flat up to there. The DEP-5's modules are not (-3.3 dB at 12 kHz as measured; its
        // emphasis pair lifts the top by 4 dB instead). Stand-in: an elliptic low-pass of seventh order, 0.1 dB of
        // ripple up to 12 kHz, 80 dB down from 20 kHz on (the image of 12 kHz), as pole frequency, Q and notch
        // frequency plus the real pole.
        struct Section
        {
            double pole, q, notch;
        };
        static constexpr Section sections[3]{
            {12440.4, 7.9986, 20410.2}, {10800.7, 2.1721, 24560.7}, {7593.6, 0.8904, 42251.4}};
        static constexpr double realPole = 5122.9;
        const auto warp = [](const double _hz) { return 2 * Rate * std::tan(Pi * _hz / Rate); };
        Lpf lpf;
        for (unsigned i = 0; i < 3; ++i)
        {
            const double wp = warp(sections[i].pole), wz = warp(sections[i].notch);
            lpf[i].set({1, 0, 1 / (wz * wz)}, {1, 1 / (sections[i].q * wp), 1 / (wp * wp)});
        }
        lpf[3].set({1, 0, 0}, {1, 1 / warp(realPole), 0});
        return lpf;
    }

    double AnalogIo::lpfTick(Lpf& _lpf, double _x)
    {
        for (auto& f : _lpf)
            _x = f.tick(_x);
        return _x;
    }

    double AnalogIo::inputGain(const double _position)
    {
        // The taper of the DEP-5's INPUT (its head amplifier, 1 + (820 + 100k p) / 3.3k), as a plain level trim:
        // -19 dB to +9 dB around UnityInput.
        const auto taper = [](const double _p) { return 1 + (820 + 100000 * _p) / 3300; };
        return taper(std::clamp(_position, 0.0, 1.0)) / taper(UnityInput);
    }

    AnalogIo::Stereo AnalogIo::balanceWeights(const double _position)
    {
        // Each leg is at the unit's level over its own half of the travel and falls to nothing over the other, along
        // the taper of the DEP-5's BALANCE: a 50k gang to ground behind the leg's source resistance.
        const auto leg = [](const double _travel, const double _source)
        {
            const double r = 50000 * std::clamp(2 * _travel, 0.0, 1.0);
            return r / (r + _source) * (50000 + _source) / 50000;
        };
        return {leg(1 - _position, parallel(18000, 56000)), leg(_position, parallel(4700, 56000))};
    }

    std::complex<double> AnalogIo::preEmphasis(const double _hz)
    {
        const std::complex<double> s(0, 2 * Pi * _hz);
        return (PreNumerator[0] + s * PreNumerator[1] + s * s * PreNumerator[2]) /
            (PreDenominator[0] + s * PreDenominator[1] + s * s * PreDenominator[2]);
    }

    std::complex<double> AnalogIo::deEmphasis(const double _hz)
    {
        const std::complex<double> s(0, 2 * Pi * _hz);
        return (DeNumerator[0] + s * DeNumerator[1]) / (DeDenominator[0] + s * DeDenominator[1]);
    }

    AnalogIo::AnalogIo() { configure(Calibration{}); }
    AnalogIo::AnalogIo(const Calibration& _calibration) { configure(_calibration); }

    void AnalogIo::configure(const Calibration& _calibration)
    {
        const auto positive = [](const double _v) { return std::isfinite(_v) && _v > 0; };
        const auto& c = _calibration;
        if (!positive(c.inputVoltsPerFullScale) || !positive(c.outputVoltsPerFullScale) || !positive(c.railVolts) ||
            !positive(c.dacFullScaleAmps) || !positive(c.adcInputOhms) ||
            !(std::isfinite(c.dacIvOhms) && c.dacIvOhms >= 0))
            throw std::invalid_argument("Invalid RE-3 analog calibration");
        m_calibration = c;

        m_inputCoupling = highpass(LpfSource + InputLpfLoad, 10e-6); // C1
        m_inputLpf = lpfModule();
        m_pre.set(PreNumerator, PreDenominator);
        for (unsigned i = 0; i < 2; ++i)
        {
            m_de[i].set(DeNumerator, DeDenominator);
            m_deCoupling[i] = highpass(LpfSource + OutputLpfLoad, 10e-6); // C10/C11
            m_outputLpf[i] = lpfModule();
            // C8/C9, between R11/R12 and the jack board
            m_outCoupling[i] = highpass(parallel(LpfSource, 10000) + parallel(22000, 6800), 10e-6);
        }
        buildHostStage(m_host.rate > 0 ? m_host.rate : double(DspRate));

        // Both trims are made with a 1 kHz sine at LINE IN; the coupling capacitors are nowhere near it.
        const auto lpf = [this](const double _hz)
        {
            std::complex<double> h = 1;
            for (const auto& f : m_inputLpf)
                h *= f.response(_hz);
            return std::abs(h);
        };
        const double head = Pad * (1 + 27000.0 / 10000); // LINE IN to the line amplifier's output
        const auto adcInput = [&](const double _hz)
        { return head * -MixAmp * InputLpfDivider * lpf(_hz) * std::abs(m_pre.response(_hz)); };
        m_ivOhms = c.dacIvOhms;
        if (m_ivOhms == 0)
        {
            // a sample held for a whole frame: sin(x) / x
            const double x = Pi * GainTrimHz / DspRate, hold = std::sin(x) / x;
            const double output = hold * std::abs(m_de[0].response(GainTrimHz)) * OutputLpfDivider * lpf(GainTrimHz) *
                -EffectAmp * JackDivider;
            m_ivOhms = c.adcInputOhms / (adcInput(GainTrimHz) * output);
        }
        m_meterTop = MeterInput * adcInput(MeterTrimHz) * MeterTrimVolts;
        m_meterRelease = std::exp(-1.0 / (MeterReleaseSeconds * Rate));
        setControls(m_controls);
        reset();
    }

    void AnalogIo::buildHostStage(const double _rate)
    {
        m_host = {};
        m_host.rate = _rate;
        for (unsigned i = 0; i < 2; ++i)
        {
            m_host.lineCoupling[i] = highpass(56000, 1e-6, _rate); // C19 into R43
            // IC5A: 1 + R40 / (R41 + C18), 3.7 above 1.6 Hz
            m_host.lineAmp[i].set({1, (27000 + 10000) * 10e-6, 0}, {1, 10000 * 10e-6, 0}, _rate);
            m_host.directCoupling[i] = highpass(DirectLoad, 10e-6, _rate); // C15
            m_host.outputCoupling[i] = highpass(470 + JackShunt, 10e-6, _rate); // C13/C9
        }
    }

    void AnalogIo::setHostRate(const double _rate)
    {
        if (!(std::isfinite(_rate) && _rate > 0))
            throw std::invalid_argument("Invalid host rate");
        buildHostStage(_rate);
    }

    void AnalogIo::setControls(const Controls& _controls)
    {
        if (!std::isfinite(_controls.input) || !std::isfinite(_controls.balance))
            throw std::invalid_argument("Invalid analog control");
        m_controls.input = std::clamp(_controls.input, 0.0, 1.0);
        m_controls.balance = std::clamp(_controls.balance, 0.0, 1.0);
        m_inputGain = inputGain(m_controls.input);
        m_balance = balanceWeights(m_controls.balance);
    }

    void AnalogIo::reset()
    {
        for (auto* bank : {&m_host.lineCoupling, &m_host.lineAmp, &m_host.directCoupling, &m_host.outputCoupling, &m_de,
                           &m_deCoupling, &m_outCoupling})
            for (auto& f : *bank)
                f.reset();
        for (auto* lpf : {&m_inputLpf, &m_outputLpf[0], &m_outputLpf[1]})
            for (auto& f : *lpf)
                f.reset();
        m_inputCoupling.reset();
        m_pre.reset();
        m_adcInput = m_adcInputPrevious = 0;
        m_dacHold = m_dacPending = {};
        m_hasDacPending = false;
        m_meter = m_meterPeak = 0;
    }

    double AnalogIo::limit(const double _volts) const
    {
        return std::clamp(_volts, -m_calibration.railVolts, m_calibration.railVolts);
    }

    AnalogIo::Stereo AnalogIo::hostHead(const Stereo _jackVolts)
    {
        Stereo head;
        for (unsigned i = 0; i < 2; ++i)
        {
            const double buffered = limit(-m_host.lineCoupling[i].tick(_jackVolts[i] * m_inputGain)); // IC5B
            head[i] = m_host.directCoupling[i].tick(limit(m_host.lineAmp[i].tick(buffered * Pad))); // IC5A
        }
        return head;
    }

    void AnalogIo::feedTick(const double _volts)
    {
        const double filtered = lpfTick(m_inputLpf, m_inputCoupling.tick(limit(MixAmp * _volts)) * InputLpfDivider);
        m_adcInputPrevious = m_adcInput;
        m_adcInput = limit(m_pre.tick(filtered));
    }

    int16_t AnalogIo::sampleAdc(const double _back)
    {
        // The input hold follows IC1a until the frame's sample instant. The successive approximation then settles on
        // the highest code whose DAC current the held level still outweighs across adcInputOhms.
        const double held = m_adcInput - _back * (m_adcInput - m_adcInputPrevious);
        const double code = std::floor(held / (m_calibration.dacFullScaleAmps * m_calibration.adcInputOhms) * 32768);
        return int16_t(std::clamp(code, -32768.0, 32767.0));
    }

    void AnalogIo::writeDac(const int16_t _a, const int16_t _b, const double _back)
    {
        const std::array<int16_t, 2> codes{_a, _b};
        for (unsigned i = 0; i < 2; ++i)
        {
            // The I/V converter's output (TP5), taken over by the channel's hold and its follower (IC4b/IC5b).
            const double hold = limit(double(codes[i]) / 32768 * m_calibration.dacFullScaleAmps * m_ivOhms);
            // The step fell `_back` ticks before the end of the tick already output: this tick carries that tick's
            // mean of the old and the new level, the next one the new level (one tick late, for every step alike).
            m_dacPending[i] = hold;
            m_dacHold[i] = m_dacHold[i] * (1 - _back) + hold * _back;
        }
        m_hasDacPending = true;
    }

    AnalogIo::Stereo AnalogIo::wetTick()
    {
        Stereo out;
        for (unsigned i = 0; i < 2; ++i)
        {
            const double de = limit(m_de[i].tick(m_dacHold[i]));
            out[i] = m_outCoupling[i].tick(lpfTick(m_outputLpf[i], m_deCoupling[i].tick(de) * OutputLpfDivider));
            if (m_hasDacPending)
                m_dacHold[i] = m_dacPending[i];
        }
        m_hasDacPending = false;
        // Both meter amplifiers invert and only their positive swing passes the diodes.
        const double level = std::max(-MeterInput * m_adcInput, limit(-MeterEffect * (out[0] + out[1])));
        m_meter = std::max(m_meter * m_meterRelease, level);
        m_meterPeak = std::max(m_meterPeak, m_meter);
        return out;
    }

    AnalogIo::Stereo AnalogIo::hostOutput(const Stereo _head, const Stereo _wet)
    {
        Stereo out;
        for (unsigned i = 0; i < 2; ++i)
        {
            const double sum = limit(DirectAmp * m_balance[0] * _head[i] + EffectAmp * m_balance[1] * _wet[i]); // IC3
            out[i] = m_host.outputCoupling[i].tick(sum) * JackDivider;
        }
        return out;
    }

    unsigned AnalogIo::takeMeterLeds()
    {
        unsigned leds = 0;
        while (leds < MeterLeds && m_meterPeak >= m_meterTop * std::pow(10.0, (MeterDb[leds] - MeterDb.back()) / 20))
            ++leds;
        m_meterPeak = m_meter;
        return leds;
    }
} // namespace digiSpaceLib
