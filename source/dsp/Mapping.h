#pragma once

#include "Behavior.h"
#include "Reverb.h"

#include <algorithm>
#include <cmath>

namespace vrq::dsp
{

/** How far the performance may move the room (the user's amounts). */
struct MotionAmounts
{
    double distance = 0.6;   // 0..1
    double bloom = 0.6;      // 0..1
    double size = 0.0;       // 0..1: 1 = half to double the Size knob
    double mixDb = -14.0;    // wet level at the middle distance with no bloom
};

/** Decisions -> what the reverb engine does. Only controls that change no
    delay length (pre-delay moves in crossfaded steps).

    Distance (0 near .. 1 far, 0.5 = where the singer usually is):
      wet level  +/- 8 dB x amount
      far: darker into the room (down to 3 kHz), fewer early reflections,
           shorter pre-delay (the room answers sooner)
    Bloom (0..1):
      decay up to 2.5x, wet up to +4 dB (x amount)
    Tail: straight through (Cutoff Decay toward vanish). */
inline RoomMotion motionFor (const Decisions& d, const MotionAmounts& a) noexcept
{
    const double dist = std::clamp (a.distance, 0.0, 1.0);
    const double bl = std::clamp (a.bloom, 0.0, 1.0);
    const double towardFar = std::clamp ((d.distance - 0.5) * 2.0, -1.0, 1.0);   // -1 near .. +1 far
    const double far = std::max (0.0, towardFar);

    RoomMotion m;
    const double wetDb = a.mixDb + dist * towardFar * 8.0 + bl * d.bloom * 4.0;
    m.wetGain = std::pow (10.0, wetDb / 20.0);
    m.toneHz = 18000.0 * std::pow (3000.0 / 18000.0, dist * far);
    m.earlyGain = 0.6 * (1.0 - 0.5 * dist * far);
    m.preDelayScale = 1.0 - 0.6 * dist * far;
    m.decayScale = 1.0 + 1.5 * bl * d.bloom;
    m.tail = d.tail;
    return m;
}

/** The room size new notes ask for, against the Size knob: a far (quiet) line
    up to 2x, a near (loud) one down to 0.5x. */
inline double sizeMultipleFor (const Decisions& d, const MotionAmounts& a) noexcept
{
    return std::pow (2.0, std::clamp (a.size, 0.0, 1.0) * std::clamp (d.noteFar, -1.0, 1.0));
}

} // namespace vrq::dsp
