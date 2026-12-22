#include "dsp/RoomPool.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <vector>

using namespace vrq::dsp;

namespace
{
    constexpr int fs = 48000;

    struct Response { std::vector<float> l, r; };

    Response impulse (const RoomSettings& s, double seconds)
    {
        Reverb rv;
        rv.prepare (fs, s);
        Response o;
        o.l.resize ((size_t) (seconds * fs));
        o.r.resize (o.l.size());
        for (size_t i = 0; i < o.l.size(); ++i)
            rv.process (i == 0 ? 1.0f : 0.0f, i == 0 ? 1.0f : 0.0f, o.l[i], o.r[i]);
        return o;
    }

    double energy (const Response& x, double from, double to)
    {
        double e = 1e-30;
        for (size_t i = (size_t) (from * fs); i < (size_t) (to * fs) && i < x.l.size(); ++i)
            e += (double) x.l[i] * x.l[i] + (double) x.r[i] * x.r[i];
        return e;
    }

    /** One octave or so around `hz` (one-pole high- and low-pass, twice). */
    Response around (Response x, double hz)
    {
        const double a = 1.0 - std::exp (-2.0 * std::numbers::pi * hz * 1.4 / fs), b = 1.0 - std::exp (-2.0 * std::numbers::pi * hz / 1.4 / fs);
        for (auto* c : { &x.l, &x.r })
            for (int pass = 0; pass < 3; ++pass)
            {
                double lo = 0, hi = 0;
                for (auto& v : *c)
                {
                    lo += a * (v - lo);
                    hi += b * (lo - hi);
                    v = (float) (lo - hi);
                }
            }
        return x;
    }

    /** Decay time from the energy in two stretches of the tail. */
    double decayOf (const Response& x, double rt)
    {
        const double a = 0.3 * rt, b = 0.8 * rt, w = 0.1 * rt;
        return 0.5 * rt * 60.0 / (10.0 * std::log10 (energy (x, a, a + w) / energy (x, b, b + w)));
    }

    /** Pink-ish programme level through a mode (dB), after it has settled. */
    double programme (int mode)
    {
        Reverb rv;
        RoomSettings s;
        s.mode = mode;
        rv.prepare (fs, s);
        unsigned seed = 9;
        double lp = 0.0, e = 0.0;
        for (int i = 0; i < fs * 6; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const double white = (double) (int) seed / 2147483648.0;
            lp += 0.08 * (white - lp);
            float l, r;
            rv.process ((float) lp, (float) lp, l, r);
            if (i > fs * 3) e += l * l + r * r;
        }
        return 10.0 * std::log10 (e);
    }
}

TEST (Voices, EveryModeDecaysAsSet)
{
    for (int mode = 0; mode < numModes; ++mode)
        for (double rt : { 1.0, 3.0 })
        {
            RoomSettings s;
            s.mode = mode;
            s.decaySeconds = rt;
            s.damping = 0.0;
            // Decay is the time in the mids; each mode bends lows and highs around it.
            EXPECT_NEAR (decayOf (around (impulse (s, rt * 1.2), 1000.0), rt) / rt, 1.0, 0.15) << voices[(size_t) mode].name << " " << rt;
        }
}

TEST (Voices, ModesAreAboutEquallyLoud)
{
    // Loudness is matched on real vocals and guitar with K weighting; plain
    // noise only has to be in the neighbourhood.
    const double reference = programme (0);
    for (int mode = 1; mode < numModes; ++mode)
    {
        const double d = programme (mode) - reference;
        std::printf ("%s: %+.2f dB against Signature\n", voices[(size_t) mode].name, d);
        EXPECT_NEAR (d, 0.0, 3.0) << voices[(size_t) mode].name;
    }
}

TEST (Voices, EachSoundsLikeItsName)
{
    auto of = [] (int mode)
    {
        RoomSettings s;
        s.mode = mode;
        s.preDelayMs = 0.0;
        return impulse (s, 3.0);
    };
    auto centre = [] (const Response& x)   // when half the energy has arrived, ms
    {
        const double all = energy (x, 0, 3);
        double e = 0;
        size_t i = 0;
        while (e < all / 2) { e += (double) x.l[i] * x.l[i] + (double) x.r[i] * x.r[i]; ++i; }
        return 1000.0 * (double) i / fs;
    };
    const auto room = of (1), chamber = of (2), plate = of (3), hall = of (4);
    std::printf ("half the energy by: room %.0f, chamber %.0f, plate %.0f, hall %.0f ms\n",
                 centre (room), centre (chamber), centre (plate), centre (hall));
    EXPECT_LT (centre (room), centre (chamber));
    EXPECT_LT (centre (chamber), centre (hall));
}

TEST (Voices, LowsLingerInAHallAndLeaveAPlateEarly)
{
    auto lows = [] (int mode)
    {
        RoomSettings s;
        s.mode = mode;
        s.decaySeconds = 2.0;
        return decayOf (around (impulse (s, 3.0), 110.0), 2.0);
    };
    std::printf ("lows decay in: signature %.1f, plate %.1f, hall %.1f s\n", lows (0), lows (3), lows (4));
    EXPECT_GT (lows (4), 1.2 * lows (0));
    EXPECT_LT (lows (3), 0.75 * lows (0));
}

TEST (Voices, LongestSettingsStayBounded)
{
    for (int mode = 0; mode < numModes; ++mode)
    {
        Reverb rv;
        RoomSettings s;
        s.mode = mode;
        s.decaySeconds = 20.0;
        s.damping = 0.0;
        s.modulation = 1.0;
        s.size = 2.6;
        rv.prepare (fs, s);
        RoomMotion m;
        m.decayScale = 4.0;
        rv.setMotion (m);
        unsigned seed = 3;
        float peak = 0.0f;
        for (int i = 0; i < fs * 30; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const float x = 0.5f * (float) (int) seed / 2147483648.0f;
            float l, r;
            rv.process (x, x, l, r);
            ASSERT_TRUE (std::isfinite (l) && std::isfinite (r));
            peak = std::max (peak, std::abs (l));
        }
        EXPECT_LT (peak, 12.0f) << voices[(size_t) mode].name;
    }
}

TEST (Voices, SwitchingModeMovesOverWithoutANoteAndWithoutAClick)
{
    RoomPool pool;
    RoomSettings s;
    pool.prepare (fs, s);
    float prev = 0.0f, step = 0.0f, peak = 0.0f, r = 0.0f;
    for (int i = 0; i < fs * 10; ++i)
    {
        if (i % 32 == 0)
        {
            s.mode = (i / fs) % numModes;
            pool.setRoom (s);
            pool.setMotion ({}, 1.0, true);
        }
        const float x = 0.3f * (float) std::sin (2.0 * std::numbers::pi * 200.0 * i / fs);
        float l;
        pool.process (x, x, false, l, r);
        ASSERT_TRUE (std::isfinite (l));
        step = std::max (step, std::abs (l - prev));
        peak = std::max (peak, std::abs (l));
        prev = l;
    }
    EXPECT_LT (step, 0.06f * peak);   // a 200 Hz sine's own slope is 0.026 of its peak
}
