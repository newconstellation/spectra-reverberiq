#include "TestSignals.h"
#include "dsp/RoomPool.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace vrq;
using namespace vrq::dsp;

namespace
{
    constexpr int fs = 48000;

    float noise (unsigned& s) { s = s * 1664525u + 1013904223u; return (float) (int) s / 2147483648.0f; }
}

TEST (RoomPool, StillSizeIsTheSingleRoomSampleForSample)
{
    RoomPool pool;
    Reverb one;
    pool.prepare (fs, {});
    one.prepare (fs, {});
    unsigned seed = 1;
    for (int i = 0; i < fs * 2; ++i)
    {
        RoomMotion m;
        m.decayScale = i < fs ? 1.0 : 2.0;
        if (i % 32 == 0) { pool.setMotion (m, 1.0, true); one.setMotion (m); }
        const float x = i < fs ? 0.2f * noise (seed) : 0.0f;
        float a, b, c, d;
        pool.process (x, x, i % 9000 == 0, a, b);
        one.process (x, x, c, d);
        ASSERT_EQ (a, c);
        ASSERT_EQ (b, d);
        ASSERT_EQ (pool.roomsRunning(), 1);
    }
}

TEST (RoomPool, OnlyAStrikeChangesTheRoom)
{
    RoomPool pool;
    pool.prepare (fs, {});
    float l, r;
    for (int i = 0; i < fs; ++i)
    {
        if (i % 32 == 0) pool.setMotion ({}, 2.0, false);
        pool.process (0.1f, 0.1f, false, l, r);
    }
    EXPECT_EQ (pool.activeMultiple(), 1.0);
    for (int i = 0; i < fs / 10; ++i) pool.process (0.1f, 0.1f, i == 0, l, r);
    EXPECT_EQ (pool.activeMultiple(), 2.0);
}

TEST (RoomPool, TheOldTailRingsOutAsIfNothingHadHappened)
{
    // A note rings; then a strike (nothing new in yet) moves the input to a
    // room twice the size, with another wet level. The old tail must be the
    // very one an untouched room gives: no pitch bend, no level jump.
    RoomSettings s;
    s.decaySeconds = 3.0;
    RoomPool pool, still;
    pool.prepare (fs, s);
    still.prepare (fs, s);
    double energy = 0.0;
    for (int i = 0; i < fs * 3; ++i)
    {
        if (i % 32 == 0)
        {
            pool.setMotion ({}, i > fs ? 2.0 : 1.0, false);
            still.setMotion ({}, 1.0, false);
        }
        const float x = i < fs ? 0.3f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * i / fs) : 0.0f;
        float a, b, c, d;
        pool.process (x, x, i == fs + 4800, a, b);
        still.process (x, x, i == fs + 4800, c, d);
        ASSERT_FLOAT_EQ (a, c) << i;
        ASSERT_FLOAT_EQ (b, d) << i;
        if (i > fs * 3 / 2) energy += a * a;
    }
    EXPECT_EQ (pool.activeMultiple(), 2.0);
    EXPECT_EQ (still.activeMultiple(), 1.0);
    EXPECT_GT (energy, 1.0e-4);
}

TEST (RoomPool, FastChangesNeverClickAndRoomsComeBack)
{
    RoomPool pool;
    RoomSettings s;
    s.decaySeconds = 6.0;
    pool.prepare (fs, s);
    // Low tone in: any step in the output stands out against its slow slope.
    float prev = 0.0f, biggest = 0.0f, peak = 0.0f, r = 0.0f;
    int changes = 0;
    double last = 1.0;
    for (int i = 0; i < fs * 12; ++i)
    {
        const bool strike = i % 7200 == 0;   // every 150 ms
        if (i % 32 == 0) pool.setMotion ({}, (i / 7200) % 2 ? 2.0 : 0.5, false);
        const float x = 0.3f * (float) std::sin (2.0 * std::numbers::pi * 100.0 * i / fs);
        float l;
        pool.process (x, x, strike, l, r);
        ASSERT_TRUE (std::isfinite (l));
        biggest = std::max (biggest, std::abs (l - prev));
        peak = std::max (peak, std::abs (l));
        prev = l;
        changes += pool.activeMultiple() != last;
        last = pool.activeMultiple();
    }
    EXPECT_GE (changes, 8);                      // rooms keep being freed
    EXPECT_LT (biggest, 0.03f * peak);           // a 100 Hz sine's own slope is 0.013 of its peak
    // Leave it alone: everything rings out and one room is left.
    for (int i = 0; i < fs * 14; ++i) pool.process (0.0f, 0.0f, false, prev, r);
    EXPECT_EQ (pool.roomsRunning(), 1);
}

TEST (RoomPool, BigAndSmallRoomsAreAboutAsLoud)
{
    auto level = [] (double multiple)
    {
        RoomPool pool;
        pool.prepare (fs, {});
        unsigned seed = 7;
        double e = 0.0;
        for (int i = 0; i < fs * 5; ++i)
        {
            if (i % 32 == 0) pool.setMotion ({}, multiple, false);
            const float x = 0.2f * noise (seed);
            float l, r;
            pool.process (x, x, i == 0, l, r);
            if (i > fs * 3) e += l * l + r * r;
        }
        return 10.0 * std::log10 (e);
    };
    const double mid = level (1.0);
    EXPECT_NEAR (level (2.0), mid, 2.0);
    EXPECT_NEAR (level (0.5), mid, 2.0);
}
