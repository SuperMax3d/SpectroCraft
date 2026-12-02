#pragma once
// SpectroCraft Mobile - A weighting (IEC 61672-1) as a real-time filter, for
// the level meter's dB-A reading (issue #85). Headless, tested in
// tests/MobileTests.cpp.
//
// The analog weighting
//   H(s) = K s^4 / ((s + w1)^2 (s + w2) (s + w3) (s + w4)^2)
// with w1..w4 = 2 pi x 20.6, 107.7, 737.9 and 12194 Hz is split into three
// second-order sections, each taken to the z plane by the bilinear transform
// (c = 2 fs). K makes the gain 0 dB at 1 kHz. The transform compresses the
// top octave (the 12.2 kHz poles): at 48 kHz the response stays within about
// 0.5 dB of the standard up to 8 kHz, less above - enough for a phone meter.
#include <array>
#include <cmath>

namespace scm
{
class AWeighting
{
public:
    void prepare (double sampleRate)
    {
        const double pi = 3.14159265358979323846;
        const double w1 = 2.0 * pi * 20.598997, w2 = 2.0 * pi * 107.65265,
                     w3 = 2.0 * pi * 737.86223, w4 = 2.0 * pi * 12194.217;
        const double c = 2.0 * sampleRate;
        // s^2 / (s + w1)^2,  s^2 / ((s + w2)(s + w3)),  1 / (s + w4)^2
        sections[0] = bilinear ({ 1.0, 0.0, 0.0 }, { 1.0, 2.0 * w1, w1 * w1 }, c);
        sections[1] = bilinear ({ 1.0, 0.0, 0.0 }, { 1.0, w2 + w3, w2 * w3 }, c);
        sections[2] = bilinear ({ 0.0, 0.0, 1.0 }, { 1.0, 2.0 * w4, w4 * w4 }, c);
        gain = 1.0;
        gain = 1.0 / magnitudeAt (1000.0, sampleRate);   // 0 dB at 1 kHz
        reset();
    }

    void reset()
    {
        for (auto& st : state) st = {};
    }

    float process (float x) noexcept
    {
        double v = (double) x * gain;
        for (size_t k = 0; k < sections.size(); ++k)
        {
            const auto& q = sections[k];
            auto& st = state[k];
            const double y = q.b0 * v + st.z1;   // transposed direct form II
            st.z1 = q.b1 * v - q.a1 * y + st.z2;
            st.z2 = q.b2 * v - q.a2 * y;
            v = y;
        }
        return (float) v;
    }

    /** |H| of the digital filter at `hz` (tests, and the 1 kHz normalisation). */
    double magnitudeAt (double hz, double sampleRate) const
    {
        const double pi = 3.14159265358979323846;
        const double w = 2.0 * pi * hz / sampleRate;
        double re = gain, im = 0.0;
        for (const auto& q : sections)
        {
            // (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2) at z = e^jw
            const double nr = q.b0 + q.b1 * std::cos (w) + q.b2 * std::cos (2 * w);
            const double ni = -q.b1 * std::sin (w) - q.b2 * std::sin (2 * w);
            const double dr = 1.0 + q.a1 * std::cos (w) + q.a2 * std::cos (2 * w);
            const double di = -q.a1 * std::sin (w) - q.a2 * std::sin (2 * w);
            const double d2 = dr * dr + di * di;
            const double hr = (nr * dr + ni * di) / d2, hi = (ni * dr - nr * di) / d2;
            const double r2 = re * hr - im * hi, i2 = re * hi + im * hr;
            re = r2;
            im = i2;
        }
        return std::sqrt (re * re + im * im);
    }

private:
    struct Biquad { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };
    struct State { double z1 = 0, z2 = 0; };

    // Analog (b2 s^2 + b1 s + b0) / (a2 s^2 + a1 s + a0), coefficients given
    // highest power first, through s = c (1 - z^-1) / (1 + z^-1).
    static Biquad bilinear (std::array<double, 3> b, std::array<double, 3> a, double c)
    {
        const double c2 = c * c;
        const double B0 = b[0] * c2 + b[1] * c + b[2], B1 = 2.0 * b[2] - 2.0 * b[0] * c2, B2 = b[0] * c2 - b[1] * c + b[2];
        const double A0 = a[0] * c2 + a[1] * c + a[2], A1 = 2.0 * a[2] - 2.0 * a[0] * c2, A2 = a[0] * c2 - a[1] * c + a[2];
        return { B0 / A0, B1 / A0, B2 / A0, A1 / A0, A2 / A0 };
    }

    std::array<Biquad, 3> sections {};
    std::array<State, 3> state {};
    double gain = 1.0;
};
} // namespace scm
