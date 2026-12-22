#pragma once

#include "Detectors.h"

#include <algorithm>
#include <cmath>

namespace vrq::dsp
{

/** User settings for the behaviour layer. */
struct BehaviorSettings
{
    double rangeDb = 12.0;        // dB under / over the phrase level that reach full far / full near
    bool quietLeansIn = false;    // false: quiet steps back. true: quiet comes closer (whisper)
    double bloomSlope = 12.0;     // phrase fall in dB/s that gives full bloom
    double cutoffDecay = 0.0;     // -1 vanish with the singer, 0 natural tail, +1 bloom into the silence
};

/** What the behaviour layer would ask the reverb to do (0..1 each).
    In this build nothing is driven yet: these are shown, so the
    decisions can be checked against the phrasing by eye and ear. */
struct Decisions
{
    double distance = 0.5;   // 0 near, 1 far
    double noteFar = 0.0;    // -1 near .. +1 far, quicker than distance: how this note sits against the phrase
    double bloom = 0.0;      // 0 tight, 1 fully open
    double tail = 1.0;       // 1 normal tail, 0 cut (Cutoff Decay toward vanish)
    double strikeFlow = 0.0; // 0 flow (follow continuously), 1 strike (decide per note)
    double phraseDb = -120.0;// the running phrase level distance is measured against
};

/** The brain: turns detector readings into decisions.

    Distance: the level against the singer's own recent level (the phrase
    level, 3 s average while playing), so a quiet singer is not always far.
    Bloom: the phrase (medium) slope falling opens the room; a strike pulls
    it tight again. Endings: a soft ending holds the bloom; a hard cutoff
    follows Cutoff Decay. Plain C++, no allocation. */
class Behavior
{
public:
    void prepare (double sampleRate, const BehaviorSettings& s) noexcept
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        settings = s;
        // The phrase level follows the loud parts quickly and lets go slowly:
        // quiet is measured against what the singer has just been doing.
        phrase.setTimes (0.3, 4.0, fs);
        distance.setTime (0.08, fs);
        noteFar.setTime (0.03, fs);
        bloomRise = std::exp (-1.0 / (0.15 * fs));
        bloomFall = std::exp (-1.0 / (0.40 * fs));
        bloomSnap = std::exp (-1.0 / (0.05 * fs));   // a strike tightens fast
        snapLength = static_cast<int> (0.12 * fs);
        tail.setTimes (0.05, 0.06, fs);
        strikeFlow.setTime (0.5, fs);
        seedLength = static_cast<int> (0.06 * fs);
        reset();
    }
    void setSettings (const BehaviorSettings& s) noexcept { settings = s; }

    void reset() noexcept
    {
        phrase.reset (-30.0);
        distance.reset (0.5);
        noteFar.reset (0.0);
        bloomValue = 0.0;
        snapLeft = 0;
        tail.reset (1.0);
        strikeFlow.reset (0.0);
        bloomTarget = 0.0;
        tailTarget = 1.0;
        heardAnything = false;
        seedLeft = seedLength;
        current = {};
    }

    const Decisions& process (const Readings& r) noexcept
    {
        if (r.active)
        {
            // The very first 60 ms of playing seed the phrase level from the
            // note itself (not the rising edge, not a guess); after that it
            // carries across phrases, so the singer's own level is the reference.
            if (seedLeft > 0)
            {
                phrase.reset (r.playedDb);
                --seedLeft;
                heardAnything = true;
            }
            else
                phrase.process (r.playedDb);
            tailTarget = 1.0;

            // Distance: below the phrase level = far (or near, leaning in).
            // A dip far under the phrase (a gap between words) is not the
            // singer moving: hold.
            const auto range = std::max (1.0, settings.rangeDb);
            if (r.playedDb > phrase.value() - range - 6.0)
            {
                auto far = std::clamp (0.5 + (phrase.value() - r.playedDb) / (2.0 * range), 0.0, 1.0);
                if (settings.quietLeansIn)
                    far = 1.0 - far;
                distance.process (far);
                noteFar.process (2.0 * far - 1.0);
            }
            else
                distance.process (distance.value());

            // Bloom from the phrase slope; a strike or a rising phrase tightens.
            // A hard fall in progress is not a phrase relaxing: hold, and let
            // Cutoff Decay decide when the ending is told.
            if (r.strike)
            {
                bloomTarget = 0.0;
                snapLeft = snapLength;
            }
            else if (snapLeft > 0)
                bloomTarget = 0.0;   // the phrase slope still remembers the gap before the strike
            else if (! r.cutting)
                bloomTarget = std::clamp (-r.mediumSlope / std::max (1.0, settings.bloomSlope), 0.0, 1.0);
        }
        else
        {
            distance.process (distance.value());   // hold where it was
            if (r.ending == Readings::Ending::hard)
            {
                if (settings.cutoffDecay < 0.0)
                {
                    // Vanish. Squared: by ear the useful range was the first
                    // 30-40 % of a straight scale, so it now fills ~60 % of
                    // the knob. Full left still cuts the room dead.
                    tailTarget = 1.0 - settings.cutoffDecay * settings.cutoffDecay;
                    bloomTarget = 0.0;
                }
                else
                    bloomTarget = std::max (bloomTarget, settings.cutoffDecay);   // explode open
            }
            // A soft ending (or silence) holds the bloom where the phrase left it.
        }

        const auto k = bloomTarget > bloomValue ? bloomRise : (snapLeft > 0 ? bloomSnap : bloomFall);
        bloomValue = bloomTarget + k * (bloomValue - bloomTarget);
        if (snapLeft > 0)
            --snapLeft;
        tail.process (tailTarget);
        strikeFlow.process (std::clamp (r.strikeRate / 3.0, 0.0, 1.0));

        current.distance = distance.value();
        current.noteFar = noteFar.value();
        current.bloom = bloomValue;
        current.tail = tail.value();
        current.strikeFlow = strikeFlow.value();
        current.phraseDb = heardAnything ? phrase.value() : -120.0;
        return current;
    }

    const Decisions& decisions() const noexcept { return current; }

private:
    double fs = 48000.0;
    BehaviorSettings settings;
    OnePole phrase, distance, noteFar, tail, strikeFlow;
    double bloomValue = 0.0, bloomRise = 0.0, bloomFall = 0.0, bloomSnap = 0.0;
    int snapLength = 0, snapLeft = 0;
    double bloomTarget = 0.0, tailTarget = 1.0;
    bool heardAnything = false;
    int seedLength = 0, seedLeft = 0;
    Decisions current;
};

} // namespace vrq::dsp
