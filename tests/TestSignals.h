#pragma once

#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

namespace vrq::test
{

/** A 440 Hz tone (plus a little 3.3 kHz) whose RMS level follows
    levelDb(t). Below -150 dB it is silent. */
inline std::vector<float> shapedTone (double seconds, const std::function<double (double)>& levelDb,
                                      double sampleRate = 48000.0, double brightMix = 0.1)
{
    const auto n = static_cast<size_t> (seconds * sampleRate);
    std::vector<float> out (n);
    const double norm = std::sqrt (2.0 / (1.0 + brightMix * brightMix));   // RMS of the mix = 1
    for (size_t i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sampleRate;
        const double db = levelDb (t);
        if (db < -150.0)
            continue;
        const double g = std::pow (10.0, db / 20.0) * norm;
        out[i] = static_cast<float> (g * (std::sin (2.0 * std::numbers::pi * 440.0 * t)
                                          + brightMix * std::sin (2.0 * std::numbers::pi * 3300.0 * t)));
    }
    return out;
}

constexpr double silence = -200.0;

} // namespace vrq::test
