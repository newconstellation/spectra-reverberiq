#pragma once

#include "Reverb.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace vrq::dsp
{

/** Several rooms side by side, so the performance can change the room's size.

    A room's size is a set of delay lengths; moving them while it rings bends
    pitch. So a ringing room is never resized: when a new note wants another
    size, a silent room is set to it and the *input* moves over in 20 ms. The
    old room gets nothing new and rings out as it was: each phrase keeps the
    room it was sung in, at the level it had.

    The size is judged 80 ms after a strike, once the note has shown how loud
    it is, and only at strikes: a held note never changes room. If no room is
    free (several changes within a second) the note stays where it is.

    While the size never moves only one room runs. No allocation after
    prepare(); not thread safe: run on the audio thread. */
class RoomPool
{
public:
    static constexpr int numRooms = 4;

    void prepare (double sampleRate, const RoomSettings& settings)
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        user = settings;
        user.mode = std::clamp (settings.mode, 0, numModes - 1);
        for (auto& r : rooms)
        {
            r = {};
            r.reverb.prepare (fs, user);
        }
        inputStep = 1.0 / (0.02 * fs);
        releaseK = std::exp (-1.0 / (0.06 * fs));
        peakK = std::exp (-1.0 / (0.05 * fs));
        judgeSamples = static_cast<int> (0.08 * fs);
        restart();
    }

    void reset() noexcept
    {
        for (auto& r : rooms)
            r.reverb.reset();
        restart();
    }

    void setRoom (const RoomSettings& s) noexcept
    {
        user = s;
        user.mode = std::clamp (s.mode, 0, numModes - 1);
        for (auto& r : rooms)
            if (r.state != State::ready)
                r.reverb.setRoom (settingsFor (r.multiple));   // (a ringing room keeps its own mode)
    }

    /** What the performance asks for now. sizeMultiple: 1 = the Size knob;
        `exact` lets even a tiny change count (used when Size amt is 0, to come home). */
    void setMotion (const RoomMotion& m, double sizeMultiple, bool exact) noexcept
    {
        motion = m;
        wanted = std::clamp (sizeMultiple, 0.5, 2.0);
        threshold = exact ? 0.01 : 0.2;   // octaves
        // Another mode was picked: move over now, without waiting for a note
        // (or as soon as a room is free).
        if (rooms[static_cast<size_t> (active)].mode != user.mode)
            moveTo (rooms[static_cast<size_t> (active)].multiple);
        for (int i = 0; i < numRooms; ++i)
        {
            auto& r = rooms[static_cast<size_t> (i)];
            if (r.state == State::ready)
                continue;
            r.reverb.setMotion (motionFor (r, i == active));
        }
    }

    void process (float inL, float inR, bool strike, float& outL, float& outR) noexcept
    {
        if (strike)
            judgeIn = judgeSamples;
        else if (judgeIn > 0 && --judgeIn == 0)
            judge();

        double l = 0.0, rr = 0.0;
        for (int i = 0; i < numRooms; ++i)
        {
            auto& r = rooms[static_cast<size_t> (i)];
            if (r.state == State::ready)
                continue;
            r.input = std::clamp (r.input + (i == active ? inputStep : -inputStep), 0.0, 1.0);
            const auto g = static_cast<float> (r.input);
            float wl, wr;
            r.reverb.process (inL * g, inR * g, wl, wr);
            if (r.state == State::releasing)
                r.output *= releaseK;
            l += wl * r.output * r.level;
            rr += wr * r.output * r.level;
            if (i != active)
                retire (r, std::max (std::abs (wl), std::abs (wr)));
        }
        outL = static_cast<float> (l);
        outR = static_cast<float> (rr);
    }

    /** The size multiple new notes go to now (1 = the Size knob). */
    double activeMultiple() const noexcept { return rooms[static_cast<size_t> (active)].multiple; }
    int roomsRunning() const noexcept
    {
        int n = 0;
        for (const auto& r : rooms)
            n += r.state != State::ready ? 1 : 0;
        return n;
    }

private:
    enum class State { ready, running, releasing, draining };

    struct Room
    {
        Reverb reverb;
        State state = State::ready;
        int mode = 0;
        int drainSamples = 0;      // to flush its longest delays
        double multiple = 1.0;     // size against the Size knob
        double level = 1.0;        // makes up for a big room being thinner
        double input = 0.0;        // how much of the input it gets
        double output = 1.0;       // fades when the room is wanted back
        double keptWet = 0.25;     // wet level when the input left it
        double keptPreDelay = 1.0;
        float peak = 0.0f;
        int quietFor = 0, age = 0;
    };

    /** A bigger room rings a little longer too (square root of the size). */
    RoomSettings settingsFor (double multiple) const noexcept
    {
        auto s = user;
        s.size = user.size * multiple;
        s.decaySeconds = user.decaySeconds * std::sqrt (multiple);
        return s;
    }

    RoomMotion motionFor (const Room& r, bool isActive) const noexcept
    {
        auto m = motion;
        if (! isActive)
        {
            m.wetGain = r.keptWet;
            m.preDelayScale = r.keptPreDelay;
            if (r.state == State::draining)
                m.tail = 0.0;
        }
        if (! voices[static_cast<size_t> (r.mode)].distanceMovesPreDelay)
            m.preDelayScale = 1.0;
        return m;
    }

    void restart() noexcept
    {
        for (auto& r : rooms)
        {
            r.state = State::ready;
            r.multiple = r.level = r.output = 1.0;
            r.input = 0.0;
            r.peak = 0.0f;
            r.quietFor = r.age = 0;
        }
        active = 0;
        rooms[0].state = State::running;
        setMode (rooms[0]);
        rooms[0].reverb.setRoom (settingsFor (1.0));
        rooms[0].reverb.snap();
        rooms[0].input = 1.0;
        wanted = 1.0;
        judgeIn = 0;
    }

    void judge() noexcept
    {
        auto& now = rooms[static_cast<size_t> (active)];
        if (std::abs (std::log2 (wanted / now.multiple)) < threshold)
            return;
        moveTo (wanted);
    }

    void setMode (Room& r) noexcept
    {
        r.mode = user.mode;
        r.drainSamples = static_cast<int> (voices[static_cast<size_t> (r.mode)].drainSeconds * fs);
        r.reverb.setVoice (r.mode);
    }

    /** Sends new input to a silent room of the chosen mode and this size. */
    void moveTo (double multiple) noexcept
    {
        auto& now = rooms[static_cast<size_t> (active)];
        int next = -1;
        for (int i = 0; i < numRooms; ++i)
            if (rooms[static_cast<size_t> (i)].state == State::ready)
                next = i;
        if (next < 0)
            return;   // all still ringing: this note stays in the current room

        now.keptWet = motion.wetGain;
        now.keptPreDelay = motion.preDelayScale;
        now.age = 0;
        now.quietFor = 0;

        auto& r = rooms[static_cast<size_t> (next)];
        r.multiple = multiple;
        r.level = std::pow (multiple, 0.25);
        r.input = 0.0;
        r.output = 1.0;
        r.peak = 0.0f;
        r.state = State::running;
        r.age = 0;
        r.quietFor = 0;
        setMode (r);
        r.reverb.setRoom (settingsFor (multiple));
        r.reverb.setMotion (motionFor (r, true));
        r.reverb.snap();   // it is silent: no glide needed
        active = next;

        // Keep one room free for the next change: let the oldest go.
        int oldest = -1, oldestAge = -1;
        for (int i = 0; i < numRooms; ++i)
        {
            const auto& o = rooms[static_cast<size_t> (i)];
            if (o.state == State::ready || o.state == State::releasing || o.state == State::draining)
            {
                oldest = -1;
                break;
            }
            if (i != active && o.age > oldestAge)
            {
                oldest = i;
                oldestAge = o.age;
            }
        }
        if (oldest >= 0)
            rooms[static_cast<size_t> (oldest)].state = State::releasing;
    }

    /** An old room rings out, or is faded; then it is flushed and is ready again. */
    void retire (Room& r, float wet) noexcept
    {
        r.age = std::min (r.age + 1, 1 << 30);
        r.peak = std::max (wet, static_cast<float> (r.peak * peakK));
        if (r.state == State::running)
        {
            // Rung out by itself (-100 dB), after everything in the pre-delay has come out.
            if (r.age > r.drainSamples && r.peak < 1.0e-5f)
                r.state = State::draining;
        }
        else if (r.state == State::releasing)
        {
            if (r.output < 1.0e-4)
                r.state = State::draining;
        }
        if (r.state == State::draining)
        {
            r.output = 0.0;
            if (++r.quietFor > r.drainSamples)
                r.state = State::ready;
        }
    }

    double fs = 48000.0;
    RoomSettings user;
    RoomMotion motion;
    std::array<Room, numRooms> rooms;
    int active = 0, judgeIn = 0, judgeSamples = 0;
    double wanted = 1.0, threshold = 0.2;
    double inputStep = 0.001, releaseK = 0.0, peakK = 0.0;
};

} // namespace vrq::dsp
