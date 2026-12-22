#pragma once

#include <array>
#include <cstddef>

namespace vrq::dsp
{

/** What makes one kind of room sound like itself: the engine is the same,
    these numbers differ. Times in ms at Size 1. */
struct Voice
{
    const char* name;
    int lines;                          // delay lines in the network, 8 or 16
    std::array<double, 16> lineMs;
    std::array<double, 4> diffuserMs;   // the all-passes that smear the attack
    double diffuserGain;
    std::array<double, 8> earlyMs;
    std::array<double, 8> earlyLevel;   // 0 = no early reflections
    double brightness;                  // multiplies the damping cutoff
    double lowCutHz;                    // into the room, 6 dB/oct; 0 = none
    double movement;                    // multiplies Modulation
    double level;                       // makes the modes about equally loud
    double drainSeconds;                // time to flush every delay at the largest size
    bool distanceMovesPreDelay;         // a plate has no distance to shorten

    // What gives a mode its own character beyond timing. The defaults do nothing.
    double bassDecay = 1.0;             // decay under ~300 Hz against the Decay knob
    double tailLevel = 1.0;             // the tail against the early reflections
    double buildMs = 0.0;               // the tail fills this much later
    double dispersionMs = 0.0;          // highs first, lows trailing (steel)
    double shelfDb = 0.0;               // above ~2.2 kHz on the wet sound
    double topHz = 0.0;                 // 12 dB/oct low-pass on the wet sound; 0 = none
    double spread = 1.0;                // stereo width against the Width knob
    double movementRate = 1.0;          // speed of the movement
};

/** The modes, in menu order. New ones go at the end: saved sessions refer to
    the position. */
inline constexpr std::array<Voice, 5> voices { {
    // The first sound of Verberiq (v0.1.0). Do not retune.
    { "Signature", 8,
      { 37.1, 41.3, 47.9, 53.3, 59.9, 67.1, 73.7, 79.3 },
      { 4.77, 3.59, 12.73, 9.31 }, 0.62,
      { 7.3, 11.9, 17.1, 23.3, 29.9, 37.7, 46.1, 55.9 },
      { 0.62, 0.55, 0.48, 0.42, 0.36, 0.30, 0.25, 0.20 },
      1.0, 0.0, 1.0, 1.0, 0.45, true },

    // Close walls you can hear: the reflections are the sound, the tail is a
    // short, boxy, fairly narrow afterthought.
    { "Room", 16,
      { 9.7, 11.9, 13.7, 16.1, 18.3, 20.9, 22.7, 25.1, 27.7, 30.7, 33.1, 36.1, 39.1, 42.1, 45.7, 49.3 },
      { 1.31, 2.17, 3.67, 5.23 }, 0.55,
      { 2.9, 5.3, 8.1, 11.3, 14.9, 19.3, 24.1, 29.7 },
      { 1.25, 1.15, 1.05, 0.92, 0.80, 0.66, 0.54, 0.42 },
      0.75, 110.0, 0.9, 1.08, 0.70, true,
      0.75, 0.62, 0.0, 0.0, 0.0, 7000.0, 0.75, 1.0 },

    // A tiled echo chamber: dense at once, forward in the upper mids, tight
    // lows, close to the centre so it sits behind the voice.
    { "Chamber", 16,
      { 19.3, 22.3, 25.7, 28.9, 32.3, 35.9, 39.7, 43.3, 47.1, 51.1, 55.3, 59.9, 64.3, 69.1, 74.3, 79.9 },
      { 3.13, 5.71, 8.93, 13.37 }, 0.70,
      { 5.1, 8.3, 12.7, 16.9, 21.7, 27.1, 33.7, 40.9 },
      { 0.28, 0.26, 0.24, 0.21, 0.18, 0.15, 0.12, 0.10 },
      1.6, 180.0, 0.4, 1.14, 0.85, true,
      0.7, 1.0, 0.0, 0.0, 3.0, 9000.0, 0.7, 0.7 },

    // A steel plate: thick from the first instant, bright and wide, the lows
    // gone early, no reflections. Highs arrive first (dispersion).
    { "Plate", 16,
      { 12.1, 14.3, 17.1, 20.3, 23.9, 27.7, 32.3, 37.1, 42.7, 48.1, 54.1, 60.7, 67.9, 75.1, 83.3, 91.9 },
      { 1.97, 3.41, 5.83, 9.71 }, 0.62,
      { 1, 1, 1, 1, 1, 1, 1, 1 }, { 0, 0, 0, 0, 0, 0, 0, 0 },
      5.0, 220.0, 0.8, 0.97, 0.90, false,
      0.55, 1.0, 0.0, 4.0, 4.0, 0.0, 1.1, 1.3 },

    // A concert hall: it fills slowly, the lows bloom and outlast everything,
    // the top is soft, and the whole tail drifts.
    { "Hall", 16,
      { 49.3, 55.7, 61.1, 66.7, 71.9, 77.3, 82.7, 87.1, 91.9, 96.7, 101.3, 106.1, 110.3, 114.7, 118.1, 122.9 },
      { 7.91, 13.73, 21.17, 29.33 }, 0.68,
      { 12.7, 19.9, 28.3, 37.9, 48.1, 59.3, 71.9, 86.3 },
      { 0.34, 0.32, 0.30, 0.27, 0.24, 0.21, 0.18, 0.15 },
      0.45, 0.0, 3.0, 1.09, 1.1, true,
      1.6, 1.0, 45.0, 0.0, -1.5, 9500.0, 1.1, 1.6 },
} };

inline constexpr int numModes = static_cast<int> (voices.size());

} // namespace vrq::dsp
