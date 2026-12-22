#pragma once

#include "Voices.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

namespace vrq::dsp
{

/** Circular delay line with fractional (linear) reads. Sized in prepare();
    no allocation afterwards. */
class DelayLine
{
public:
    void prepare (int maxDelaySamples)
    {
        int size = 1;
        while (size < maxDelaySamples + 4)
            size <<= 1;
        buffer.assign (static_cast<size_t> (size), 0.0f);
        mask = size - 1;
        writeIndex = 0;
    }
    void reset() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); writeIndex = 0; }
    void push (float x) noexcept
    {
        buffer[static_cast<size_t> (writeIndex)] = x;
        writeIndex = (writeIndex + 1) & mask;
    }
    /** The sample pushed `delay` samples ago (delay >= 1). */
    float read (double delay) const noexcept
    {
        const double pos = static_cast<double> (writeIndex) - delay;
        const double fl = std::floor (pos);
        const float frac = static_cast<float> (pos - fl);
        const int i0 = static_cast<int> (fl) & mask;
        const int i1 = (i0 + 1) & mask;
        return buffer[static_cast<size_t> (i0)] + frac * (buffer[static_cast<size_t> (i1)] - buffer[static_cast<size_t> (i0)]);
    }
    int capacity() const noexcept { return mask + 1; }

private:
    std::vector<float> buffer;
    int mask = 0, writeIndex = 0;
};

/** The room the user sets (knobs). Size and Pre-delay change delay lengths:
    the engine glides or crossfades them, but they are meant to be set, not
    driven by the performance. */
struct RoomSettings
{
    int mode = 0;               // which of Voices.h; a room takes it only while silent
    double size = 1.0;          // 0.5 small room .. 2.0 big hall (scales every delay)
    double decaySeconds = 1.8;  // RT60 at mid frequencies
    double damping = 0.4;       // 0 bright .. 1 dark (high frequencies die faster)
    double preDelayMs = 20.0;   // 0..150
    double width = 1.0;         // 0 mono .. 1.5 extra wide
    double modulation = 0.3;    // 0..1, slow movement of the tail's delays (against metallic ringing)
};

/** What the performance moves, every few samples. None of these changes a
    delay length, so nothing bends pitch (pre-delay steps are crossfaded). */
struct RoomMotion
{
    double decayScale = 1.0;    // multiplies the decay time (bloom)
    double wetGain = 0.25;      // linear wet level (distance, bloom)
    double tail = 1.0;          // 1 normal .. 0 cut: kills the tail's energy (Cutoff Decay: vanish)
    double toneHz = 18000.0;    // low-pass on what enters the room (distance: far is darker)
    double earlyGain = 0.6;     // early reflections level (distance: far has less)
    double preDelayScale = 1.0; // shortens the pre-delay as a source moves away
};

/** One algorithmic room: pre-delay, early reflections, input diffusion and
    an 8-line feedback delay network with in-loop damping and gentle
    modulation. Plain C++; prepare() allocates, process() does not.
    Not thread safe: run on the audio thread. */
class Reverb
{
public:
    static constexpr int numLines = 16;   // the most a voice may use
    static constexpr double minSize = 0.35, maxSize = 2.6;   // the knob is 0.5..2; the performance may go a little past

    void prepare (double sampleRate, const RoomSettings& settings)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        const int maxPre = static_cast<int> (std::ceil (0.45 * fs));
        preLine.prepare (maxPre);
        buildLine.prepare (static_cast<int> (std::ceil (0.06 * maxSize * fs)));
        for (size_t i = 0; i < numLines; ++i)
            lines[i].prepare (static_cast<int> (std::ceil (longest ([i] (const Voice& v) { return v.lineMs[i]; }) * 0.001 * maxSize * fs * 1.02 + 0.002 * fs)));
        for (size_t i = 0; i < diffusers.size(); ++i)
            diffusers[i].line.prepare (static_cast<int> (std::ceil (longest ([i] (const Voice& v) { return v.diffuserMs[i]; }) * 0.001 * maxSize * fs)) + 4);

        smoothK = 1.0 - std::exp (-1.0 / (0.02 * fs));        // 20 ms parameter glide
        sizeGlideK = 1.0 - std::exp (-1.0 / (0.25 * fs));    // size glides over ~250 ms
        crossfadeStep = 1.0 / (0.03 * fs);                   // pre-delay crossfade 30 ms
        room = settings;
        motion = {};
        setVoice (settings.mode);
        reset();
        setRoom (settings);
        currentSize = targetSize;
        for (size_t i = 0; i < numLines; ++i)
            gain[i] = gainTarget[i];
        wetNow = motion.wetGain;
        earlyNow = motion.earlyGain;
    }

    /** Changes the kind of room. Only for a silent one; call setRoom() and
        snap() after it. */
    void setVoice (int mode) noexcept
    {
        const auto* wantedVoice = &voices[static_cast<size_t> (std::clamp (mode, 0, numModes - 1))];
        const bool changed = wantedVoice != voice;
        voice = wantedVoice;
        count = static_cast<size_t> (voice->lines);
        mixNorm = 1.0 / std::sqrt (static_cast<double> (count));
        // The same energy in and out whatever the number of lines.
        lineGain = 0.5 * std::pow (8.0 / static_cast<double> (count), 0.25);
        lowCutAlpha = voice->lowCutHz > 0.0 ? 1.0 - std::exp (-2.0 * std::numbers::pi * voice->lowCutHz / fs) : 0.0;
        bassAlpha = 1.0 - std::exp (-2.0 * std::numbers::pi * 300.0 / fs);
        // The same dispersion time at any sample rate.
        disperseCount = static_cast<size_t> (std::clamp (std::lround (voice->dispersionMs * 0.001 * fs / disperseDelay),
                                                         0L, static_cast<long> (disperse.size())));
        shelfAlpha = 1.0 - std::exp (-2.0 * std::numbers::pi * 2200.0 / fs);
        shelfGain = std::pow (10.0, voice->shelfDb / 20.0) - 1.0;
        topAlpha = voice->topHz > 0.0 ? 1.0 - std::exp (-2.0 * std::numbers::pi * std::min (voice->topHz, 0.45 * fs) / fs) : 0.0;
        ownBass = std::abs (voice->bassDecay - 1.0) > 1.0e-9;
        coloured = std::abs (voice->shelfDb) > 1.0e-9 || topAlpha > 0.0;
        if (changed)
            startLfos();   // (the same voice drifts on, so no two notes meet the same room)
    }

    /** Jumps to the current settings with no glide. Only for a silent room. */
    void snap() noexcept
    {
        currentSize = targetSize;
        gain = gainTarget;
        wetNow = motion.wetGain * motion.tail;
        earlyNow = motion.earlyGain;
        preNow = preNext = std::max (1.0, std::round (room.preDelayMs * motion.preDelayScale / 4.0) * 4.0 * 0.001 * fs);
        crossfade = 1.0;
    }

    void reset() noexcept
    {
        preLine.reset();
        for (auto& l : lines) l.reset();
        for (auto& d : diffusers) d.line.reset();
        damp.fill (0.0f);
        bass.fill (0.0);
        disperse.fill (0.0);
        disperseIn = 0.0;
        colour = {};
        buildLine.reset();
        tone1 = tone2 = 0.0;
        lowCut = 0.0;
        startLfos();
        preNow = preNext = room.preDelayMs * 0.001 * fs;
        crossfade = 1.0;
    }

    void setRoom (const RoomSettings& s) noexcept
    {
        room = s;
        room.size = std::clamp (s.size, minSize, maxSize);
        room.decaySeconds = std::clamp (s.decaySeconds, 0.1, 20.0);
        room.damping = std::clamp (s.damping, 0.0, 1.0);
        room.preDelayMs = std::clamp (s.preDelayMs, 0.0, 150.0);
        room.width = std::clamp (s.width, 0.0, 1.5);
        room.modulation = std::clamp (s.modulation, 0.0, 1.0);
        targetSize = room.size;
        // In-loop damping: one-pole low-pass, cutoff from 18 kHz (bright) to 1.5 kHz (dark).
        const double cutoff = 18000.0 * std::pow (1500.0 / 18000.0, room.damping) * voice->brightness;
        dampAlpha = static_cast<float> (1.0 - std::exp (-2.0 * std::numbers::pi * std::min (cutoff, 0.45 * fs) / fs));
        for (size_t i = 0; i < numLines; ++i)
        {
            const double rate = lfoHz[i] * voice->movementRate * (0.5 + room.modulation);
            lfoStepCos[i] = std::cos (2.0 * std::numbers::pi * rate / fs);
            lfoStepSin[i] = std::sin (2.0 * std::numbers::pi * rate / fs);
        }
        modDepth = room.modulation * voice->movement * 0.0004 * fs;   // about 0.4 ms at most
        updateGains();
    }

    void setMotion (const RoomMotion& m) noexcept
    {
        motion = m;
        motion.decayScale = std::clamp (m.decayScale, 0.25, 4.0);
        motion.tail = std::clamp (m.tail, 0.0, 1.0);
        motion.preDelayScale = std::clamp (m.preDelayScale, 0.1, 1.0);
        const double hz = std::clamp (m.toneHz, 500.0, 0.45 * fs);
        toneAlpha = 1.0 - std::exp (-2.0 * std::numbers::pi * hz / fs);
        updateGains();

        // Pre-delay moves in 4 ms steps, each a 30 ms crossfade (a sliding
        // read would bend pitch).
        const double wanted = std::round (room.preDelayMs * motion.preDelayScale / 4.0) * 4.0 * 0.001 * fs;
        if (crossfade >= 1.0 && std::abs (wanted - preNow) > 0.5)
        {
            preNext = std::max (1.0, wanted);
            crossfade = 0.0;
        }
    }

    /** One stereo sample in, the wet signal out (no dry). */
    void process (float inL, float inR, float& outL, float& outR) noexcept
    {
        // Room size glides; the modulation hides the small pitch change.
        currentSize += sizeGlideK * (targetSize - currentSize);

        // Into the room: mono, darkened by distance (12 dB/oct).
        double mono = 0.5 * (static_cast<double> (inL) + inR);
        if (lowCutAlpha > 0.0)
        {
            lowCut += lowCutAlpha * (mono - lowCut);
            mono -= lowCut;
        }
        tone1 += toneAlpha * (mono - tone1);
        tone2 += toneAlpha * (tone1 - tone2);
        preLine.push (static_cast<float> (tone2));

        // Pre-delay (crossfaded between two taps when it steps).
        if (crossfade < 1.0)
        {
            crossfade = std::min (1.0, crossfade + crossfadeStep);
            if (crossfade >= 1.0)
                preNow = preNext;
        }
        const double xf = crossfade >= 1.0 ? 1.0 : 0.5 - 0.5 * std::cos (std::numbers::pi * crossfade);
        const double preA = std::max (1.0, preNow), preB = std::max (1.0, preNext);
        auto tap = [&] (double extra)
        {
            if (crossfade >= 1.0)
                return static_cast<double> (preLine.read (preA + extra));
            return (1.0 - xf) * preLine.read (preA + extra) + xf * preLine.read (preB + extra);
        };

        // Early reflections: eight taps after the pre-delay, scaled by size.
        double erL = 0.0, erR = 0.0;
        for (size_t k = 0; k < voice->earlyMs.size() && voice->earlyLevel[0] > 0.0; ++k)
        {
            const double v = tap (voice->earlyMs[k] * 0.001 * fs * currentSize) * voice->earlyLevel[k];
            if (k % 2 == 0) erL += v; else erR += v;
        }

        // Input diffusion: four series all-passes smear the attack into a wash.
        double x = tap (0.0);
        if (disperseCount > 0)
        {
            // Bending waves in steel: highs arrive first, lows trail behind.
            // A chain of first-order all-passes; the state is shared, y[n] = -a x[n] + x[n-1] + a y[n-1].
            double before = disperseIn;
            disperseIn = x;
            for (size_t k = 0; k < disperseCount; ++k)
            {
                const double y1 = disperse[k];
                x = -disperseA * x + before + disperseA * y1;
                before = y1;
                disperse[k] = x;
            }
        }
        for (size_t k = 0; k < diffusers.size(); ++k)
        {
            auto& d = diffusers[k];
            const double delayed = d.line.read (voice->diffuserMs[k] * 0.001 * fs * currentSize);
            const double v = x + voice->diffuserGain * delayed;
            d.line.push (static_cast<float> (v));
            x = delayed - voice->diffuserGain * v;
        }

        // Part of the sound reaches the tail later: a big space takes time to fill.
        if (voice->buildMs > 0.0)
        {
            buildLine.push (static_cast<float> (x));
            x = 0.45 * x + 0.9 * buildLine.read (std::max (1.0, voice->buildMs * 0.001 * fs * currentSize));
        }

        // Feedback delay network.
        std::array<double, numLines> y {}, loop {};
        for (size_t i = 0; i < count; ++i)
        {
            // Quadrature LFO by rotation (no sin per sample).
            const double c = lfoCos[i] * lfoStepCos[i] - lfoSin[i] * lfoStepSin[i];
            const double s = lfoSin[i] * lfoStepCos[i] + lfoCos[i] * lfoStepSin[i];
            lfoCos[i] = c;
            lfoSin[i] = s;
            const double len = voice->lineMs[i] * 0.001 * fs * currentSize + modDepth * (1.0 + s);
            float v = lines[i].read (len);
            damp[i] += dampAlpha * (v - damp[i]);
            y[i] = damp[i];
            if (ownBass)
            {
                // Lows (under ~300 Hz) with a decay time of their own.
                bass[i] += bassAlpha * (y[i] - bass[i]);
                loop[i] = y[i] + bassLift[i] * bass[i];
            }
            else
                loop[i] = y[i];
        }
        // Normalised fast Hadamard transform: energy preserving mix.
        std::array<double, numLines> z = loop;
        for (size_t h = 1; h < count; h <<= 1)
            for (size_t i = 0; i < count; i += h << 1)
                for (size_t j = i; j < i + h; ++j)
                {
                    const double a = z[j], b = z[j + h];
                    z[j] = a + b;
                    z[j + h] = a - b;
                }
        for (size_t i = 0; i < count; ++i)
        {
            gain[i] += smoothK * (gainTarget[i] - gain[i]);
            lines[i].push (static_cast<float> (x * inputSign[i] * lineGain + gain[i] * z[i] * mixNorm));
        }

        double tailL = 0.0, tailR = 0.0;
        for (size_t i = 0; i < count; ++i)
        {
            tailL += y[i] * outSignL[i];
            tailR += y[i] * outSignR[i];
        }

        wetNow += smoothK * (motion.wetGain * motion.tail - wetNow);
        earlyNow += smoothK * (motion.earlyGain - earlyNow);
        double l = (tailL * lineGain * voice->tailLevel + erL * earlyNow) * wetNow * voice->level;
        double r = (tailR * lineGain * voice->tailLevel + erR * earlyNow) * wetNow * voice->level;

        if (coloured)
        {
            l = colourise (colour[0], l);
            r = colourise (colour[1], r);
        }

        // Width on the wet signal.
        const double mid = 0.5 * (l + r), side = 0.5 * (l - r) * room.width * voice->spread;
        outL = static_cast<float> (mid + side);
        outR = static_cast<float> (mid - side);
    }

    /** The decay time now (room x bloom), for the host's tail length. */
    double decayNow() const noexcept { return room.decaySeconds * motion.decayScale; }
    double currentSizeForTests() const noexcept { return currentSize; }

private:
    void startLfos() noexcept
    {
        for (size_t i = 0; i < count; ++i)
        {
            const double phase = 2.0 * std::numbers::pi * static_cast<double> (i) / static_cast<double> (count);
            lfoCos[i] = std::cos (phase);
            lfoSin[i] = std::sin (phase);
        }
    }

    struct Colour { double shelf = 0.0, top1 = 0.0, top2 = 0.0; };
    double colourise (Colour& c, double x) const noexcept
    {
        c.shelf += shelfAlpha * (x - c.shelf);
        x += shelfGain * (x - c.shelf);
        if (topAlpha > 0.0)
        {
            c.top1 += topAlpha * (x - c.top1);
            c.top2 += topAlpha * (c.top1 - c.top2);
            x = c.top2;
        }
        return x;
    }

    template <typename Get>
    static double longest (Get get) noexcept
    {
        double m = 0.0;
        for (const auto& v : voices)
            m = std::max (m, get (v));
        return m;
    }

    void updateGains() noexcept
    {
        // Each line loses 60 dB over the decay time: g = 10^(-3 len / (RT fs)).
        // The tail control also drains the network, so a cut tail does not
        // come back when it opens again.
        const double rt = std::max (0.05, room.decaySeconds * motion.decayScale);
        const double drain = motion.tail * motion.tail;
        for (size_t i = 0; i < count; ++i)
        {
            const double lenSeconds = voice->lineMs[i] * 0.001 * targetSize;
            gainTarget[i] = std::pow (10.0, -3.0 * lenSeconds / rt) * drain;
            // The lows' own loss over the mids': 0 when they decay alike.
            const double lows = std::max (0.05, rt * voice->bassDecay);
            bassLift[i] = std::pow (10.0, -3.0 * lenSeconds / lows + 3.0 * lenSeconds / rt) - 1.0;
        }
    }

    struct Diffuser { DelayLine line; };

    static constexpr std::array<double, numLines> lfoHz { 0.13, 0.21, 0.29, 0.37, 0.47, 0.59, 0.71, 0.89,
                                                          0.17, 0.25, 0.33, 0.41, 0.53, 0.65, 0.79, 0.97 };
    static constexpr std::array<double, numLines> inputSign { 1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, -1, -1, 1 };
    static constexpr std::array<double, numLines> outSignL { 1, 1, -1, -1, 1, -1, 1, -1, 1, -1, -1, 1, -1, 1, 1, -1 };
    static constexpr std::array<double, numLines> outSignR { 1, -1, 1, -1, -1, -1, 1, 1, -1, -1, 1, 1, 1, 1, -1, -1 };

    const Voice* voice = &voices[0];
    size_t count = 8;
    double mixNorm = 0.35355339059327373, lineGain = 0.5;
    double lowCut = 0.0, lowCutAlpha = 0.0;
    std::array<double, numLines> bass {}, bassLift {};
    double bassAlpha = 0.0;
    bool ownBass = false, coloured = false;
    static constexpr double disperseA = 0.6, disperseDelay = 4.0;   // samples per stage at low frequencies: (1 + a) / (1 - a)
    std::array<double, 256> disperse {};
    size_t disperseCount = 0;
    double disperseIn = 0.0;
    DelayLine buildLine;
    std::array<Colour, 2> colour {};
    double shelfAlpha = 0.0, shelfGain = 0.0, topAlpha = 0.0;
    double fs = 48000.0;
    RoomSettings room;
    RoomMotion motion;
    DelayLine preLine;
    std::array<DelayLine, numLines> lines;
    std::array<Diffuser, 4> diffusers;
    std::array<float, numLines> damp {};
    std::array<double, numLines> gain {}, gainTarget {};
    std::array<double, numLines> lfoCos {}, lfoSin {}, lfoStepCos {}, lfoStepSin {};
    double modDepth = 0.0;
    float dampAlpha = 0.5f;
    double toneAlpha = 1.0, tone1 = 0.0, tone2 = 0.0;
    double smoothK = 0.001, sizeGlideK = 0.0001, currentSize = 1.0, targetSize = 1.0;
    double wetNow = 0.0, earlyNow = 0.0;
    double preNow = 0.0, preNext = 0.0, crossfade = 1.0, crossfadeStep = 0.001;
};

} // namespace vrq::dsp
