#pragma once

#include "firMagnitudeFit.h"

#include <cmath>
#include <algorithm>

namespace jadeLib
{

// MSVC does not define M_PI
constexpr double kPi = 3.14159265358979323846;

// The PCM61P output passes through the demultiplexer sample-and-hold and the reconstruction filter.
// R408 and C407+C408 form the +6 dB low shelf (43.8 Hz pole, 87.7 Hz zero).
// IC406B peaks at 20.2 kHz. The 44.1 kHz DAC contributes zero-order-hold droop.
// A 2.49 µs acquisition window leaves 8.6% of the previous sample on C406.
// The model uses unity midband gain and omits the coupling and RF poles, mute transistor and acquisition slew.
// The omitted slew leaves DAC images about 5 dB higher than on hardware.

namespace detail
{
// The FIR is a least-squares magnitude fit (firMagnitudeFit.h): a
// bilinear biquad can neither place the 22.66 kHz MFB resonance at 44.1/48 kHz
// host rates nor reproduce its STOPBAND at higher rates (the RBJ double zero
// at Nyquist warps the response far off the analog curve near fs/2).
using jadeLib::fitSymmetricFir;

inline double mfbMag(double f)
{
    const double w0 = 2.0 * kPi * 22664.0, q = 1.554;
    const double u = 2.0 * kPi * f;
    const double reD = w0 * w0 - u * u, imD = u * w0 / q;
    return w0 * w0 / std::sqrt(reD * reD + imD * imD);
}

struct Shelf   // R408 / C407+C408 low shelf, exact bilinear
{
    void set(double fs)
    {
        const double wz = 2.0 * kPi * 87.7, wp = 2.0 * kPi * 43.8;
        const double k = 2.0 * fs, a0 = k + wp;
        b0 = float((k + wz) / a0);
        b1 = float((wz - k) / a0);
        a1 = float((wp - k) / a0);
        x1 = y1 = 0.f;
    }
    float process(float x)
    {
        const float y = b0 * x + b1 * x1 - a1 * y1;
        x1 = x;
        y1 = y;
        return y;
    }
    float b0 = 1, b1 = 0, a1 = 0, x1 = 0, y1 = 0;
};
}  // namespace detail

// Filter-only model for use at the engine rate (or any host rate) on the
// clean 44.1 kHz render: shelf + one FIR fitted to MFB x sinc x S/H.
class AnalogPath
{
public:
    static constexpr float kDacRate = 44100.0f;

    explicit AnalogPath(double sampleRate = 44100.0)
        { setSampleRate(sampleRate); }

    void setSampleRate(double fs)
    {
        m_fs = fs;
        m_shelf.set(fs);
        m_half = std::min(kMaxHalf, 2 + int(4.0 * fs / kDacRate));
        detail::fitSymmetricFir(fs, m_half,
            [](double f) {
                const double z = kPi * f / kDacRate;
                const double sinc = z > 1e-9 ? std::fabs(std::sin(z) / z) : 1.0;
                const double shRe = 0.914 + 0.086 * std::cos(2.0 * z);
                const double shIm = 0.086 * std::sin(2.0 * z);
                return detail::mfbMag(f) * sinc * std::sqrt(shRe * shRe + shIm * shIm);
            },
            [](double f) { return f <= 20000.0 ? 4.0 : 1.0; },
            m_fir);
        reset();
    }

    void reset()
    {
        m_shelf.set(m_fs);
        for (int i = 0; i < 2 * kMaxHalf + 1; ++i) m_hist[i] = 0.f;
        m_pos = 0;
    }

    float process(float x)
    {
        float f = x;
        const int len = 2 * m_half + 1;
        m_hist[m_pos] = x;
        const int center = (m_pos - m_half + len) % len;
        f = m_fir[0] * m_hist[center];
        for (int k = 1; k <= m_half; ++k)
            f += m_fir[k] * (m_hist[(center + k) % len] + m_hist[(center - k + len) % len]);
        m_pos = (m_pos + 1) % len;
        return m_shelf.process(f);
    }

    void processBlock(float* buf, int n)
    {
        for (int i = 0; i < n; ++i)
            buf[i] = process(buf[i]);
    }

    int latencySamples() const { return m_half; }

private:
    static constexpr int kMaxHalf = 15;

    double m_fs = 44100.0;
    detail::Shelf m_shelf;
    int m_half = 2, m_pos = 0;
    float m_fir[kMaxHalf + 1] = {1.f};
    float m_hist[2 * kMaxHalf + 1] = {};
};

}  // namespace jadeLib
