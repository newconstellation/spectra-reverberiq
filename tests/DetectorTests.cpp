#include "TestSignals.h"
#include "dsp/Behavior.h"
#include "dsp/Detectors.h"

#include <gtest/gtest.h>

#include <vector>

using namespace vrq;
using vrq::dsp::Readings;

namespace
{
    constexpr double fs = 48000.0;

    struct Trace
    {
        std::vector<Readings> r;
        std::vector<dsp::Decisions> d;
        int strikes = 0, softEnds = 0, hardEnds = 0;
        const Readings& at (double t) const { return r[static_cast<size_t> (t * fs)]; }
        const dsp::Decisions& decisionAt (double t) const { return d[static_cast<size_t> (t * fs)]; }
    };

    Trace run (const std::vector<float>& x, dsp::DetectorSettings ds = {}, dsp::BehaviorSettings bs = {},
               double sampleRate = fs)
    {
        dsp::Detectors det;
        dsp::Behavior beh;
        det.prepare (sampleRate, ds);
        beh.prepare (sampleRate, bs);
        Trace t;
        t.r.reserve (x.size());
        t.d.reserve (x.size());
        for (auto v : x)
        {
            const auto& r = det.process (v, v);
            t.r.push_back (r);
            t.d.push_back (beh.process (r));
            t.strikes += r.strike ? 1 : 0;
            t.softEnds += r.ending == Readings::Ending::soft ? 1 : 0;
            t.hardEnds += r.ending == Readings::Ending::hard ? 1 : 0;
        }
        return t;
    }
}

TEST (Detectors, SteadyToneHasNoSlope)
{
    const auto t = run (test::shapedTone (4.0, [] (double) { return -20.0; }));
    EXPECT_NEAR (t.at (3.9).levelDb, -20.0, 0.5);
    EXPECT_NEAR (t.at (3.9).shortSlope, 0.0, 3.0);
    EXPECT_NEAR (t.at (3.9).mediumSlope, 0.0, 1.0);
    EXPECT_TRUE (t.at (3.9).active);
    for (double s = 1.0; s < 3.9; s += 0.01)   // the tone's own ripple is not a slope
        ASSERT_LT (std::abs (t.at (s).shortSlope), 10.0) << s;
    EXPECT_EQ (t.strikes, 1);   // starting to play
}

TEST (Detectors, MediumSlopeReadsAPhraseRamp)
{
    // Hold -30, then rise at 10 dB/s for 2 s, then fall at 8 dB/s.
    auto shape = [] (double s)
    {
        if (s < 1.0) return -30.0;
        if (s < 3.0) return -30.0 + 10.0 * (s - 1.0);
        return -10.0 - 8.0 * (s - 3.0);
    };
    const auto t = run (test::shapedTone (5.0, shape));
    EXPECT_NEAR (t.at (2.8).mediumSlope, 10.0, 1.5);
    EXPECT_NEAR (t.at (4.8).mediumSlope, -8.0, 1.5);
    EXPECT_NEAR (t.at (2.8).shortSlope, 10.0, 3.0);
}

TEST (Detectors, HardCutoffAndSoftEndingAreTold)
{
    // Phrase 1 stops dead; phrase 2 fades over 1.5 s.
    auto shape = [] (double s)
    {
        if (s < 1.0) return -20.0;
        if (s < 2.0) return test::silence;
        if (s < 3.0) return -20.0;
        if (s < 4.5) return -20.0 - 40.0 * (s - 3.0) / 1.5;
        return test::silence;
    };
    const auto t = run (test::shapedTone (5.5, shape));
    EXPECT_EQ (t.hardEnds, 1);
    EXPECT_EQ (t.softEnds, 1);
    EXPECT_FALSE (t.at (1.1).active);
    // The hard cut is reported within 40 ms of the stop (the level needs
    // that long to fall through the threshold).
    int hardAt = -1;
    for (size_t i = 0; i < t.r.size(); ++i)
        if (t.r[i].ending == Readings::Ending::hard) { hardAt = (int) i; break; }
    EXPECT_LT (hardAt, (int) (1.04 * fs));
}

TEST (Detectors, PluckedNotesStrikeOncePerNoteAndNaturalDecayFlattensTheRing)
{
    // Four plucks, each falls 30 dB/s from -12 dB.
    auto shape = [] (double s)
    {
        const double inNote = std::fmod (s, 0.5);
        return -12.0 - 30.0 * inNote;
    };
    const auto x = test::shapedTone (2.0, shape);
    const auto plain = run (x);
    EXPECT_EQ (plain.strikes, 4);
    EXPECT_LT (plain.at (1.9).shortSlope, -20.0);   // reads the ring as a fall

    dsp::DetectorSettings guitar;
    guitar.naturalDecay = 30.0;
    const auto tuned = run (x, guitar);
    EXPECT_EQ (tuned.strikes, 4);
    EXPECT_NEAR (tuned.at (1.9).shortSlope, 0.0, 6.0);   // the normal fade no longer counts
}

TEST (Detectors, VibratoAndSmallReAttacks)
{
    // 1.5 dB of 6 Hz vibrato is not a strike; a 4 dB re-attack is.
    auto vib = [] (double s) { return -18.0 + 1.5 * std::sin (2.0 * std::numbers::pi * 6.0 * s); };
    EXPECT_EQ (run (test::shapedTone (3.0, vib)).strikes, 1);
    auto notes = [] (double s) { return -18.0 + (std::fmod (s, 0.4) < 0.03 ? 4.0 : 0.0); };
    EXPECT_EQ (run (test::shapedTone (2.0, notes)).strikes, 5);
}

TEST (Detectors, AFadeThatStopsAtTheThresholdEndsSoftly)
{
    // Fades 30 dB/s to -54 (under the -50 threshold), then stops.
    auto shape = [] (double s) { return s < 1.0 ? -18.0 : (s < 2.2 ? -18.0 - 30.0 * (s - 1.0) : test::silence); };
    const auto t = run (test::shapedTone (3.0, shape));
    EXPECT_EQ (t.hardEnds, 0);
    EXPECT_EQ (t.softEnds, 1);
}

TEST (Detectors, SilenceIsCalmAndFinite)
{
    std::vector<float> x (static_cast<size_t> (fs), 0.0f);
    const auto t = run (x);
    for (const auto& r : t.r)
    {
        ASSERT_TRUE (std::isfinite (r.shortSlope));
        ASSERT_TRUE (std::isfinite (r.mediumSlope));
        ASSERT_FALSE (r.active);
    }
    EXPECT_EQ (t.strikes, 0);
}

TEST (Detectors, BrightnessFollowsTheTopEnd)
{
    const auto dark = run (test::shapedTone (0.5, [] (double) { return -20.0; }, fs, 0.0));
    const auto bright = run (test::shapedTone (0.5, [] (double) { return -20.0; }, fs, 1.0));
    EXPECT_LT (dark.at (0.45).brightness, 0.2);
    EXPECT_GT (bright.at (0.45).brightness, 0.8);
}

TEST (Detectors, SampleRateDoesNotChangeTheReadings)
{
    auto shape = [] (double s) { return s < 1.0 ? -30.0 : -30.0 + 10.0 * (s - 1.0); };
    const auto a = run (test::shapedTone (2.0, shape, 44100.0), {}, {}, 44100.0);
    const auto b = run (test::shapedTone (2.0, shape, 96000.0), {}, {}, 96000.0);
    const auto& ra = a.r[static_cast<size_t> (1.9 * 44100.0)];
    const auto& rb = b.r[static_cast<size_t> (1.9 * 96000.0)];
    EXPECT_NEAR (ra.mediumSlope, rb.mediumSlope, 0.3);
    EXPECT_NEAR (ra.levelDb, rb.levelDb, 0.3);
}

TEST (Behavior, FallingPhraseBloomsAndStrikeTightens)
{
    auto shape = [] (double s)
    {
        if (s < 1.0) return -15.0;
        if (s < 2.5) return -15.0 - 12.0 * (s - 1.0);   // falls 12 dB/s
        if (s < 2.6) return test::silence;
        return -15.0;                                   // new phrase, strike
    };
    const auto t = run (test::shapedTone (3.5, shape));
    EXPECT_LT (t.decisionAt (0.9).bloom, 0.1);
    EXPECT_GT (t.decisionAt (2.4).bloom, 0.6);
    EXPECT_LT (t.decisionAt (2.85).bloom, 0.15);   // within 250 ms of the strike
}

TEST (Behavior, QuietIsFarUnlessItLeansIn)
{
    auto shape = [] (double s) { return s < 4.0 ? -15.0 : -27.0; };   // drops 12 dB
    const auto back = run (test::shapedTone (4.6, shape));
    EXPECT_NEAR (back.decisionAt (3.9).distance, 0.5, 0.05);
    EXPECT_GT (back.decisionAt (4.5).distance, 0.85);

    dsp::BehaviorSettings lean;
    lean.quietLeansIn = true;
    const auto in = run (test::shapedTone (4.6, shape), {}, lean);
    EXPECT_LT (in.decisionAt (4.5).distance, 0.15);
}

TEST (Behavior, CutoffDecayChoosesVanishOrBloom)
{
    auto shape = [] (double s) { return s < 1.5 ? -15.0 : test::silence; };
    const auto x = test::shapedTone (2.2, shape);

    dsp::BehaviorSettings vanish;
    vanish.cutoffDecay = -1.0;
    const auto v = run (x, {}, vanish);
    EXPECT_LT (v.decisionAt (2.0).tail, 0.05);
    EXPECT_LT (v.decisionAt (2.0).bloom, 0.05);

    dsp::BehaviorSettings half;   // half way is gentle: tail 0.75, not 0.5
    half.cutoffDecay = -0.5;
    EXPECT_NEAR (run (x, {}, half).decisionAt (2.1).tail, 0.75, 0.01);

    dsp::BehaviorSettings explode;
    explode.cutoffDecay = 1.0;
    const auto e = run (x, {}, explode);
    EXPECT_NEAR (e.decisionAt (2.0).tail, 1.0, 1.0e-6);
    EXPECT_GT (e.decisionAt (2.15).bloom, 0.75);

    const auto natural = run (x);   // 0: neither
    EXPECT_NEAR (natural.decisionAt (2.0).tail, 1.0, 1.0e-6);
    EXPECT_LT (natural.decisionAt (2.0).bloom, 0.05);
}

TEST (Behavior, StrummingDoesNotPumpTheRoomButTheLastChordOpensIt)
{
    // Even strums every 0.4 s, each fading 20 dB/s; the last one rings out.
    auto shape = [] (double s)
    {
        const double inNote = s < 6.0 ? std::fmod (s, 0.4) : s - 6.0;
        return -14.0 - 20.0 * inNote;
    };
    const auto x = test::shapedTone (8.5, shape);
    auto swing = [] (const Trace& t)
    {
        double lo = 1.0, hi = 0.0, bloom = 0.0;
        for (double s = 3.0; s < 5.9; s += 0.01)
        {
            lo = std::min (lo, t.decisionAt (s).distance);
            hi = std::max (hi, t.decisionAt (s).distance);
            bloom = std::max (bloom, t.decisionAt (s).bloom);
        }
        return std::pair { hi - lo, bloom };
    };
    const auto voice = swing (run (x));
    dsp::DetectorSettings guitar;
    guitar.naturalDecay = 30.0;
    const auto t = run (x, guitar);
    const auto tuned = swing (t);
    EXPECT_GT (voice.first, 0.1);
    EXPECT_LT (tuned.first, 0.05);
    EXPECT_LT (tuned.second, 0.05);
    EXPECT_GT (t.decisionAt (7.8).bloom, 0.6);
}

TEST (Behavior, PlayingSofterStillReadsWithNaturalDecayOn)
{
    // Strums at -14 dB, then at -22 dB: 8 dB softer is farther.
    auto shape = [] (double s) { return (s < 4.0 ? -14.0 : -22.0) - 20.0 * std::fmod (s, 0.4); };
    dsp::DetectorSettings guitar;
    guitar.naturalDecay = 30.0;
    const auto t = run (test::shapedTone (6.5, shape), guitar);
    EXPECT_GT (t.decisionAt (6.0).distance, t.decisionAt (3.8).distance + 0.1);
}

TEST (Behavior, AccentsAmongSofterNotesDoNotPumpTheRoom)
{
    // Every fourth note is 8 dB louder.
    auto shape = [] (double s)
    { return (std::fmod (s, 1.2) < 0.3 ? -12.0 : -20.0) - 20.0 * std::fmod (s, 0.3); };
    const auto x = test::shapedTone (8.0, shape);
    dsp::DetectorSettings guitar;
    guitar.naturalDecay = 30.0;
    const auto t = run (x, guitar);
    double bloom = 0.0;
    for (double s = 4.0; s < 7.9; s += 0.01)
        bloom = std::max (bloom, t.decisionAt (s).bloom);
    EXPECT_LT (bloom, 0.25);
}
