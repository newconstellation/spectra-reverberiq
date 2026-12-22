#include "dsp/Reverb.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>
#include <vector>

using namespace vrq::dsp;

namespace
{
    struct Stereo { std::vector<float> l, r; };

    Stereo impulse (Reverb& rv, double fs, double seconds, std::function<void (int)> each = {})
    {
        Stereo out;
        const auto n = static_cast<size_t> (seconds * fs);
        out.l.resize (n);
        out.r.resize (n);
        for (size_t i = 0; i < n; ++i)
        {
            if (each) each ((int) i);
            const float x = i == 0 ? 1.0f : 0.0f;
            rv.process (x, x, out.l[i], out.r[i]);
        }
        return out;
    }

    /** Energy decay curve (Schroeder) -> time for the -5..-25 dB fall, x3. */
    double measureRt60 (const Stereo& s, double fs)
    {
        std::vector<double> e (s.l.size());
        double acc = 0.0;
        for (size_t i = s.l.size(); i-- > 0;)
        {
            acc += (double) s.l[i] * s.l[i] + (double) s.r[i] * s.r[i];
            e[i] = acc;
        }
        const double total = e[0];
        double t5 = -1, t25 = -1;
        for (size_t i = 0; i < e.size(); ++i)
        {
            const double db = 10.0 * std::log10 (e[i] / total + 1e-30);
            if (t5 < 0 && db <= -5.0) t5 = (double) i / fs;
            if (t25 < 0 && db <= -25.0) { t25 = (double) i / fs; break; }
        }
        return 3.0 * (t25 - t5);
    }

    double rmsDb (const std::vector<float>& x, size_t a, size_t b)
    {
        double s = 0;
        for (size_t i = a; i < b; ++i) s += (double) x[i] * x[i];
        return 10.0 * std::log10 (s / (double) (b - a) + 1e-30);
    }
}

TEST (Reverb, DecayTimeMatchesTheSetting)
{
    for (double rt : { 0.8, 2.0, 4.0 })
    {
        Reverb rv;
        RoomSettings s;
        s.decaySeconds = rt;
        s.damping = 0.0;
        s.modulation = 0.0;
        rv.prepare (48000.0, s);
        const auto out = impulse (rv, 48000.0, rt * 1.6);
        EXPECT_NEAR (measureRt60 (out, 48000.0), rt, 0.15 * rt) << rt;
    }
}

TEST (Reverb, SameDecayAtOtherSampleRates)
{
    for (double fs : { 44100.0, 96000.0 })
    {
        Reverb rv;
        RoomSettings s;
        s.decaySeconds = 2.0;
        s.damping = 0.0;
        rv.prepare (fs, s);
        EXPECT_NEAR (measureRt60 (impulse (rv, fs, 3.2), fs), 2.0, 0.3) << fs;
    }
}

TEST (Reverb, StaysBoundedOnLongDecaysAndNoise)
{
    Reverb rv;
    RoomSettings s;
    s.decaySeconds = 20.0;
    s.modulation = 1.0;
    rv.prepare (48000.0, s);
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> u (-0.5f, 0.5f);
    float peak = 0.0f;
    for (int i = 0; i < 48000 * 20; ++i)
    {
        float l, r;
        rv.process (u (rng), u (rng), l, r);
        ASSERT_TRUE (std::isfinite (l) && std::isfinite (r));
        peak = std::max (peak, std::abs (l));
    }
    EXPECT_LT (peak, 8.0f);
}

TEST (Reverb, SilenceStaysSilent)
{
    Reverb rv;
    rv.prepare (48000.0, {});
    for (int i = 0; i < 48000; ++i)
    {
        float l, r;
        rv.process (0.0f, 0.0f, l, r);
        ASSERT_EQ (l, 0.0f);
        ASSERT_EQ (r, 0.0f);
    }
}

TEST (Reverb, DecayChangesMidTailDoNotClick)
{
    // Bloom: the decay jumps 1 s -> 3 s and back while the tail rings.
    Reverb rv;
    RoomSettings s;
    s.decaySeconds = 1.0;
    rv.prepare (48000.0, s);
    RoomMotion m;
    float prev = 0.0f, maxStep = 0.0f, maxLevel = 0.0f;
    std::mt19937 rng (5);
    std::uniform_real_distribution<float> u (-0.3f, 0.3f);
    for (int i = 0; i < 48000 * 3; ++i)
    {
        if (i == 48000) { m.decayScale = 3.0; rv.setMotion (m); }
        if (i == 72000) { m.decayScale = 1.0; rv.setMotion (m); }
        const float x = i < 24000 ? u (rng) : 0.0f;
        float l, r;
        rv.process (x, x, l, r);
        if (i > 30000)
        {
            maxStep = std::max (maxStep, std::abs (l - prev));
            maxLevel = std::max (maxLevel, std::abs (l));
        }
        prev = l;
    }
    // Sample-to-sample steps stay those of the tail itself (no step change).
    EXPECT_LT (maxStep, 0.6f * maxLevel + 1e-6f);
}

TEST (Reverb, BloomLengthensTheTail)
{
    auto tailAt = [] (double scale)
    {
        Reverb rv;
        RoomSettings s;
        s.decaySeconds = 1.0;
        rv.prepare (48000.0, s);
        RoomMotion m;
        m.decayScale = scale;
        rv.setMotion (m);
        const auto out = impulse (rv, 48000.0, 1.5);
        return rmsDb (out.l, 48000, 60000);   // 1.0..1.25 s
    };
    EXPECT_GT (tailAt (2.5) - tailAt (1.0), 20.0);
}

TEST (Reverb, VanishCutsTheTailFastAndItDoesNotComeBack)
{
    Reverb rv;
    RoomSettings s;
    s.decaySeconds = 4.0;
    rv.prepare (48000.0, s);
    RoomMotion m;
    std::vector<float> l (48000 * 2), r (l.size());
    for (size_t i = 0; i < l.size(); ++i)
    {
        if (i == 24000) { m.tail = 0.0; rv.setMotion (m); }
        if (i == 48000) { m.tail = 1.0; rv.setMotion (m); }   // opens again, nothing new in
        const float x = i < 12000 ? 0.3f * std::sin ((float) i * 0.05f) : 0.0f;
        rv.process (x, x, l[i], r[i]);
    }
    const auto before = rmsDb (l, 20000, 24000);
    EXPECT_LT (rmsDb (l, 24000 + 9600, 24000 + 14400), before - 40.0);   // 200..300 ms after the cut
    EXPECT_LT (rmsDb (l, 52000, 60000), before - 40.0);                  // the old tail stays gone
}

TEST (Reverb, PreDelayStepIsCrossfadedAndLands)
{
    Reverb rv;
    RoomSettings s;
    s.preDelayMs = 60.0;
    s.decaySeconds = 0.3;
    rv.prepare (48000.0, s);
    RoomMotion m;
    m.preDelayScale = 0.5;   // 30 ms
    rv.setMotion (m);
    // Let the crossfade finish, then send an impulse: the first energy
    // arrives at 32 ms (30 rounded to the 4 ms steps) + the first early
    // reflection, 7.3 ms.
    float l, r;
    for (int i = 0; i < 4800; ++i) rv.process (0.0f, 0.0f, l, r);
    int first = -1;
    for (int i = 0; i < 9600; ++i)
    {
        rv.process (i == 0 ? 1.0f : 0.0f, i == 0 ? 1.0f : 0.0f, l, r);
        if (first < 0 && (std::abs (l) > 1e-4f || std::abs (r) > 1e-4f)) first = i;
    }
    EXPECT_NEAR (first / 48.0, 32.0 + 7.3, 0.5);
}

TEST (Reverb, LeftAndRightAreDecorrelated)
{
    Reverb rv;
    rv.prepare (48000.0, {});
    const auto out = impulse (rv, 48000.0, 1.0);
    double lr = 0, ll = 0, rr = 0;
    for (size_t i = 4800; i < out.l.size(); ++i)
    {
        lr += (double) out.l[i] * out.r[i];
        ll += (double) out.l[i] * out.l[i];
        rr += (double) out.r[i] * out.r[i];
    }
    EXPECT_LT (std::abs (lr / std::sqrt (ll * rr)), 0.3);
}
