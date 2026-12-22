#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vrq::dsp
{

/** One-pole low-pass smoother. Time constant in seconds (0 = no smoothing). */
class OnePole
{
public:
    void setTime (double seconds, double sampleRate) noexcept
    {
        a = seconds > 0.0 ? std::exp (-1.0 / (seconds * sampleRate)) : 0.0;
    }
    /** Separate times for rising and falling input. */
    void setTimes (double riseSeconds, double fallSeconds, double sampleRate) noexcept
    {
        aRise = riseSeconds > 0.0 ? std::exp (-1.0 / (riseSeconds * sampleRate)) : 0.0;
        aFall = fallSeconds > 0.0 ? std::exp (-1.0 / (fallSeconds * sampleRate)) : 0.0;
        asymmetric = true;
    }
    double process (double x) noexcept
    {
        const auto k = asymmetric ? (x > y ? aRise : aFall) : a;
        y = x + k * (y - x);
        return y;
    }
    void reset (double value = 0.0) noexcept { y = value; }
    double value() const noexcept { return y; }

private:
    double a = 0.0, aRise = 0.0, aFall = 0.0, y = 0.0;
    bool asymmetric = false;
};

/** Slope of a curve (here: level in dB), in units per second.

    Two exponential averages of the same curve, one fast and one slow. On a
    straight ramp each average lags the curve by its time constant, so their
    difference divided by the difference of the time constants is the
    ramp's slope. Cheap, smooth, no buffer, and it rejects wiggles faster
    than the fast average. */
class SlopeEstimator
{
public:
    void prepare (double fastSeconds, double slowSeconds, double sampleRate) noexcept
    {
        fast.setTime (fastSeconds, sampleRate);
        slow.setTime (slowSeconds, sampleRate);
        span = std::max (1.0e-4, slowSeconds - fastSeconds);
    }
    void reset (double value) noexcept { fast.reset (value); slow.reset (value); }
    double process (double x) noexcept { return (fast.process (x) - slow.process (x)) / span; }

private:
    OnePole fast, slow;
    double span = 1.0;
};

/** Settings shared by the detectors. Defaults are tuned for a lead vocal. */
struct DetectorSettings
{
    double thresholdDb = -50.0;        // activity: playing vs not playing (RMS dBFS), the absolute floor
    double gapDepthDb = 24.0;          // ...or this far under the singer's own recent level (breaths, bleed)
    double strikeDbPerSecond = 80.0;   // short slope above this = a strike (a 4 dB re-attack reads ~100)
    double cutoffDbPerSecond = 150.0;  // short slope below minus this at the end = a hard cutoff
    double naturalDecay = 0.0;         // dB/s a note fades on its own (guitar ~20..40, voice 0)
    double phraseScale = 1.0;          // stretches the medium (phrase) slope's times, 0.5..2
};

/** What the detectors read at one moment. */
struct Readings
{
    double levelDb = -120.0;     // RMS level (two 4 ms poles)
    double playedDb = -120.0;    // how hard it is being played: the level with each note's normal fade ignored
    double shortSlope = 0.0;     // dB/s, note scale (5 / 25 ms), after natural decay
    double mediumSlope = 0.0;    // dB/s, phrase scale (120 / 480 ms x phraseScale), after natural decay
    double brightness = 0.0;     // 0..1, share of energy above ~2.5 kHz
    double strikeRate = 0.0;     // strikes per second, averaged over ~1.5 s
    bool active = false;         // playing (gate with hysteresis and hold)
    bool strike = false;         // a strike started on this sample
    bool cutting = false;        // falling faster than the cutoff line right now (the last 100 ms)
    enum class Ending { none, soft, hard };
    Ending ending = Ending::none;   // the phrase ended on this sample, and how
};

/** The ears: level, two slopes, brightness, activity, strikes and endings.

    Plain C++, no allocation, sample by sample (block size independent).
    Not thread safe: run on the audio thread. */
class Detectors
{
public:
    void prepare (double sampleRate, const DetectorSettings& s) noexcept
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        settings = s;

        // Two 4 ms poles: smooth enough that a low note's own ripple does not
        // read as a slope, fast enough for attacks.
        envelope.setTime (0.004, fs);
        envelope2.setTime (0.004, fs);
        shortSlope.prepare (0.005, 0.025, fs);
        const auto k = std::clamp (s.phraseScale, 0.25, 4.0);
        mediumSlope.prepare (0.12 * k, 0.48 * k, fs);

        // Two one-pole high-passes at 2.5 kHz (12 dB/oct) for brightness.
        lowAlpha = 1.0 - std::exp (-2.0 * std::numbers::pi * 2500.0 / fs);
        highEnergy.setTime (0.03, fs);
        fullEnergy.setTime (0.03, fs);

        strikeRate.setTime (1.5, fs);
        holdSamples = static_cast<int> (0.12 * fs);
        hardWindowSamples = static_cast<int> (0.10 * fs);
        refractorySamples = static_cast<int> (0.10 * fs);   // ~10 syllables a second at most
        singer.setTimes (0.3, 4.0, fs);
        ringSamples = static_cast<int> (0.8 * fs);
        attackSamples = static_cast<int> (0.06 * fs);
        carryFall = 4.0 / fs;
        peakFall = 100.0 / fs;   // the recent-peak follower falls 100 dB/s
        reset();
    }

    /** Changes the thresholds without clearing the state (no glitch). */
    void setSettings (const DetectorSettings& s) noexcept
    {
        const bool phraseChanged = std::abs (s.phraseScale - settings.phraseScale) > 1.0e-6;
        settings = s;
        if (phraseChanged)
        {
            const auto k = std::clamp (s.phraseScale, 0.25, 4.0);
            mediumSlope.prepare (0.12 * k, 0.48 * k, fs);
        }
    }

    void reset() noexcept
    {
        const auto floor = floorDb();
        envelope.reset (0.0);
        envelope2.reset (0.0);
        shortSlope.reset (floor);
        mediumSlope.reset (floor);
        low = low2 = 0.0;
        highEnergy.reset (0.0);
        fullEnergy.reset (0.0);
        strikeRate.reset (0.0);
        current = {};
        silentCount = 0;
        hardCountdown = 0;
        strikeArmed = true;
        sinceStrike = 1 << 30;
        notePeakDb = floorDb();
        noteAge = 0;
        noteLift = carry = 0.0;
        recentPeakDb = floorDb();
        singer.reset (settings.thresholdDb);
    }

    /** The gate's threshold now: the absolute floor, or the gap depth under
        the singer's recent level, whichever is higher. */
    double gateDb() const noexcept
    {
        return std::max (settings.thresholdDb, singer.value() - settings.gapDepthDb);
    }

    /** One stereo sample (pass right = left for mono). */
    const Readings& process (float left, float right) noexcept
    {
        const double l = left, r = right;
        const double meanSquare = envelope2.process (envelope.process (0.5 * (l * l + r * r)));
        const double db = 10.0 * std::log10 (meanSquare + 1.0e-12);
        current.levelDb = db;

        // Slopes read a curve that never drops below the floor, so the noise
        // floor and true silence cannot produce endless falls.
        const double curve = std::max (db, floorDb());
        const double rawShort = shortSlope.process (curve);
        const double relief = current.active ? settings.naturalDecay : 0.0;
        current.shortSlope = rawShort < 0.0 ? std::min (0.0, rawShort + relief) : rawShort;

        // The played level: a struck note is worth its peak for as long as it
        // fades no faster than Natural decay. A faster fall (damping) shows at
        // once; a note left ringing past the ring time is the phrase ending,
        // so from there its fade counts. Softer notes among accents are not the
        // player backing off: after a softer strike the old level is carried
        // over and let go at 4 dB/s. With Natural decay 0 this is the level.
        if (! current.active)
        {
            notePeakDb = curve;
            noteAge = 0;
            noteLift = carry = 0.0;
        }
        else
        {
            notePeakDb = std::max (notePeakDb, curve);
            if (noteAge < ringSamples)
            {
                ++noteAge;
                noteLift = relief * static_cast<double> (noteAge) / fs;
            }
            noteLift = std::min (noteLift, notePeakDb - curve);
            carry = std::max (0.0, carry - carryFall);
            if (noteAge < attackSamples)   // the new note is still finding its peak
                carry = std::min (carry, std::max (0.0, carryFromDb - notePeakDb));
        }
        current.playedDb = curve + noteLift + carry;
        current.mediumSlope = mediumSlope.process (current.playedDb);

        // Brightness: energy above ~2.5 kHz over all energy.
        const double mono = 0.5 * (l + r);
        low += lowAlpha * (mono - low);
        const double high1 = mono - low;
        low2 += lowAlpha * (high1 - low2);
        const double high = high1 - low2;
        const double eh = highEnergy.process (high * high);
        const double ef = fullEnergy.process (mono * mono);
        const double ratioDb = 10.0 * std::log10 ((eh + 1.0e-14) / (ef + 1.0e-12));
        current.brightness = ef > 1.0e-10 ? std::clamp ((ratioDb + 30.0) / 24.0, 0.0, 1.0) : 0.0;

        // Activity, with hysteresis and a hold so short gaps between words stay "playing".
        current.strike = false;
        current.ending = Readings::Ending::none;
        // A hard cutoff falls steeply from a real level: a fade that has
        // already reached the threshold and then stops is a soft ending.
        recentPeakDb = std::max (db, recentPeakDb - peakFall);
        const double gate = gateDb();
        if (current.shortSlope < -settings.cutoffDbPerSecond && recentPeakDb > gate + 10.0)
            hardCountdown = hardWindowSamples;
        else if (hardCountdown > 0)
            --hardCountdown;
        current.cutting = hardCountdown > 0;

        // Opens 3 dB over the gate and closes 3 dB under it, so noise and
        // bleed hovering at the gate cannot flicker it open and shut.
        if (db > gate + (current.active ? -3.0 : 3.0))
        {
            silentCount = 0;
            if (! current.active)
            {
                current.active = true;
                current.strike = true;   // starting to play is always a strike
                strikeArmed = false;
                sinceStrike = 0;
            }
        }
        else if (current.active)
        {
            // A steep fall straight through the threshold ends the phrase now.
            if (hardCountdown > 0 && db < gate)
            {
                current.active = false;
                current.ending = Readings::Ending::hard;
                hardCountdown = 0;
            }
            else if (db < gate - 3.0 && ++silentCount >= holdSamples)
            {
                current.active = false;
                current.ending = Readings::Ending::soft;
            }
        }

        if (current.active)
            singer.process (db);

        // Strikes while playing: the short slope crosses the strike line.
        // One attack is one strike: no new one for 100 ms, and only after the
        // slope has come back down.
        if (sinceStrike < (1 << 30))
            ++sinceStrike;
        if (current.active && ! current.strike)
        {
            if (strikeArmed && current.shortSlope > settings.strikeDbPerSecond)
            {
                current.strike = true;
                strikeArmed = false;
                sinceStrike = 0;
            }
            else if (current.shortSlope < 0.3 * settings.strikeDbPerSecond && sinceStrike > refractorySamples)
                strikeArmed = true;
        }
        if (current.strike)
        {
            carryFromDb = current.playedDb;
            notePeakDb = curve;   // a new note: judge it by its own peak
            noteAge = 0;
            noteLift = 0.0;
            carry = std::max (0.0, carryFromDb - curve) * std::min (1.0, settings.naturalDecay / 10.0);
        }
        current.strikeRate = strikeRate.process (current.strike ? fs : 0.0);
        return current;
    }

    const Readings& readings() const noexcept { return current; }
    double floorDb() const noexcept { return settings.thresholdDb - 12.0; }

private:
    double fs = 48000.0;
    DetectorSettings settings;
    OnePole envelope, envelope2;
    SlopeEstimator shortSlope, mediumSlope;
    double lowAlpha = 0.0, low = 0.0, low2 = 0.0;
    OnePole highEnergy, fullEnergy, strikeRate;
    Readings current;
    int holdSamples = 0, silentCount = 0, hardWindowSamples = 0, hardCountdown = 0;
    int refractorySamples = 0, sinceStrike = 1 << 30;
    double recentPeakDb = -120.0, peakFall = 0.0;
    double notePeakDb = -120.0;
    double noteLift = 0.0, carry = 0.0, carryFromDb = -120.0, carryFall = 0.0;
    int noteAge = 0, ringSamples = 0, attackSamples = 0;
    OnePole singer;   // the singer's recent level (loud parts in 0.3 s, lets go over 4 s)
    bool strikeArmed = true;
};

} // namespace vrq::dsp
