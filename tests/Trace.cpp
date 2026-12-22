// Offline detector trace (not run by ctest).
//   vrq_trace in.wav [out.csv] [id=value ...]
// Reads a 16/24-bit PCM or 32-bit float WAV (mono or stereo, any rate),
// runs the ears and the brain on it, and writes one CSV row every 10 ms:
// time, level, phrase level, note and phrase slope, brightness, playing,
// strike, ending, distance, bloom, tail, strike/flow. Settings by name:
// threshold gap strike cutoff natural phrase range lean bloom cutdecay
// (lean=1 for "quiet leans in", cutdecay in -100..100).
#include "dsp/Behavior.h"
#include "dsp/Detectors.h"
#include "WavIO.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using vrq::test::Audio;
using vrq::test::readWav;

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf (stderr, "usage: vrq_trace in.wav [out.csv] [name=value ...]\n");
        return 1;
    }
    Audio a;
    if (! readWav (argv[1], a) || a.channels < 1 || a.channels > 2)
    {
        std::fprintf (stderr, "could not read %s (16/24-bit PCM or 32-bit float, mono or stereo)\n", argv[1]);
        return 1;
    }

    vrq::dsp::DetectorSettings ds;
    vrq::dsp::BehaviorSettings bs;
    const char* outPath = nullptr;
    for (int i = 2; i < argc; ++i)
    {
        const std::string s = argv[i];
        const auto eq = s.find ('=');
        if (eq == std::string::npos) { outPath = argv[i]; continue; }
        const auto name = s.substr (0, eq);
        const double v = std::stod (s.substr (eq + 1));
        if (name == "threshold") ds.thresholdDb = v;
        else if (name == "gap") ds.gapDepthDb = v;
        else if (name == "strike") ds.strikeDbPerSecond = v;
        else if (name == "cutoff") ds.cutoffDbPerSecond = v;
        else if (name == "natural") ds.naturalDecay = v;
        else if (name == "phrase") ds.phraseScale = v;
        else if (name == "range") bs.rangeDb = v;
        else if (name == "lean") bs.quietLeansIn = v > 0.5;
        else if (name == "bloom") bs.bloomSlope = v;
        else if (name == "cutdecay") bs.cutoffDecay = v / 100.0;
        else { std::fprintf (stderr, "unknown setting %s\n", name.c_str()); return 1; }
    }

    FILE* out = outPath ? std::fopen (outPath, "w") : stdout;
    if (! out) return 1;
    std::fprintf (out, "time,level_db,phrase_db,note_slope,phrase_slope,brightness,playing,strike,ending,distance,bloom,tail,strike_flow\n");

    vrq::dsp::Detectors det;
    vrq::dsp::Behavior beh;
    det.prepare (a.rate, ds);
    beh.prepare (a.rate, bs);
    const size_t frames = a.samples.size() / (size_t) a.channels;
    const auto step = (size_t) (0.01 * a.rate);
    double level = -120, noteSlope = 0, phraseSum = 0;
    bool playing = false, strike = false;
    int ending = 0, strikes = 0, hard = 0, soft = 0;
    for (size_t i = 0; i < frames; ++i)
    {
        const float l = a.samples[i * (size_t) a.channels];
        const float r = a.channels > 1 ? a.samples[i * 2 + 1] : l;
        const auto& rd = det.process (l, r);
        const auto& dc = beh.process (rd);
        level = std::max (level, rd.levelDb);
        if (std::abs (rd.shortSlope) > std::abs (noteSlope)) noteSlope = rd.shortSlope;
        phraseSum += rd.mediumSlope;
        playing = playing || rd.active;
        strike = strike || rd.strike;
        strikes += rd.strike;
        if (rd.ending == vrq::dsp::Readings::Ending::hard) { ending = 2; ++hard; }
        else if (rd.ending == vrq::dsp::Readings::Ending::soft) { ending = std::max (ending, 1); ++soft; }
        if ((i + 1) % step == 0)
        {
            std::fprintf (out, "%.2f,%.1f,%.1f,%.0f,%.1f,%.2f,%d,%d,%d,%.3f,%.3f,%.3f,%.3f\n",
                          (double) (i + 1) / a.rate, level, dc.phraseDb, noteSlope, phraseSum / (double) step, rd.brightness,
                          playing, strike, ending, dc.distance, dc.bloom, dc.tail, dc.strikeFlow);
            level = -120; noteSlope = 0; phraseSum = 0; playing = strike = false; ending = 0;
        }
    }
    if (out != stdout) std::fclose (out);
    std::fprintf (stderr, "%.1f s: %d strikes, %d soft endings, %d hard cutoffs\n", (double) frames / a.rate, strikes, soft, hard);
    return 0;
}
