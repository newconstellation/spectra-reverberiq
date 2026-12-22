// Offline render (not run by ctest): the same chain as the plugin, in plain C++.
//   vrq_render in.wav out.wav [name=value ...]
// Writes 32-bit float stereo at the input's rate (no clipping). Settings by name (plugin units):
//   threshold gap strike cutoff natural phrase range lean bloomfall cutdecay
//   mode (0 Signature 1 Room 2 Chamber 3 Plate 4 Hall) size decay damping predelay mod width mix dry distamt bloomamt sizeamt
// distamt=0 bloomamt=0 cutdecay=0 gives a static room (nothing moves).
#include "WavIO.h"
#include "dsp/Mapping.h"
#include "dsp/RoomPool.h"

#include <cmath>
#include <cstdio>
#include <string>

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf (stderr, "usage: vrq_render in.wav out.wav [name=value ...]\n");
        return 1;
    }
    vrq::test::Audio a;
    if (! vrq::test::readWav (argv[1], a) || a.channels < 1 || a.channels > 2)
    {
        std::fprintf (stderr, "could not read %s\n", argv[1]);
        return 1;
    }
    vrq::dsp::DetectorSettings ds;
    vrq::dsp::BehaviorSettings bs;
    vrq::dsp::RoomSettings rs;
    vrq::dsp::MotionAmounts am;
    double dry = 1.0;
    for (int i = 3; i < argc; ++i)
    {
        const std::string s = argv[i];
        const auto eq = s.find ('=');
        if (eq == std::string::npos) continue;
        const auto n = s.substr (0, eq);
        const double v = std::stod (s.substr (eq + 1));
        if (n == "threshold") ds.thresholdDb = v;
        else if (n == "gap") ds.gapDepthDb = v;
        else if (n == "strike") ds.strikeDbPerSecond = v;
        else if (n == "cutoff") ds.cutoffDbPerSecond = v;
        else if (n == "natural") ds.naturalDecay = v;
        else if (n == "phrase") ds.phraseScale = v;
        else if (n == "range") bs.rangeDb = v;
        else if (n == "lean") bs.quietLeansIn = v > 0.5;
        else if (n == "bloomfall") bs.bloomSlope = v;
        else if (n == "cutdecay") bs.cutoffDecay = v / 100.0;
        else if (n == "mode") rs.mode = (int) v;
        else if (n == "size") rs.size = v;
        else if (n == "decay") rs.decaySeconds = v;
        else if (n == "damping") rs.damping = v / 100.0;
        else if (n == "predelay") rs.preDelayMs = v;
        else if (n == "mod") rs.modulation = v / 100.0;
        else if (n == "width") rs.width = v / 100.0;
        else if (n == "mix") am.mixDb = v;
        else if (n == "dry") dry = v;
        else if (n == "distamt") am.distance = v / 100.0;
        else if (n == "sizeamt") am.size = v / 100.0;
        else if (n == "bloomamt") am.bloom = v / 100.0;
        else { std::fprintf (stderr, "unknown setting %s\n", n.c_str()); return 1; }
    }

    vrq::dsp::Detectors det;
    vrq::dsp::Behavior beh;
    vrq::dsp::RoomPool rv;
    det.prepare (a.rate, ds);
    beh.prepare (a.rate, bs);
    rv.prepare (a.rate, rs);
    const size_t frames = a.samples.size() / (size_t) a.channels;
    const size_t tail = (size_t) ((rs.decaySeconds * 2.5 + 0.3) * a.rate);
    std::vector<float> out ((frames + tail) * 2);
    double dryE = 0, wetE = 0;
    int countdown = 0, moves = 0, most = 0;
    double lastSize = 1.0, lo = 1.0, hi = 1.0;
    for (size_t i = 0; i < frames + tail; ++i)
    {
        float l = 0, r = 0;
        if (i < frames)
        {
            l = a.samples[i * (size_t) a.channels];
            r = a.channels > 1 ? a.samples[i * 2 + 1] : l;
        }
        const auto& rd = det.process (l, r);
        const auto& dc = beh.process (rd);
        if (--countdown <= 0) { rv.setMotion (vrq::dsp::motionFor (dc, am), vrq::dsp::sizeMultipleFor (dc, am), am.size <= 0.0); countdown = 32; }
        float wl, wr;
        rv.process (l, r, rd.strike, wl, wr);
        if (rv.activeMultiple() != lastSize) { lastSize = rv.activeMultiple(); ++moves; lo = std::min (lo, lastSize); hi = std::max (hi, lastSize); }
        most = std::max (most, rv.roomsRunning());
        dryE += (double) l * l;
        wetE += 0.5 * ((double) wl * wl + (double) wr * wr);
        out[i * 2] = (float) (l * dry + wl);
        out[i * 2 + 1] = (float) (r * dry + wr);
    }
    if (! vrq::test::writeWavFloat (argv[2], out, 2, a.rate))
        return 1;
    float peak = 0.0f;
    for (auto v : out) peak = std::max (peak, std::abs (v));
    std::fprintf (stderr, "peak %.1f dBFS; ", 20.0 * std::log10 (peak + 1e-30));
    std::fprintf (stderr, "wet is %.1f dB under the dry (energy over the take)\n", 10.0 * std::log10 (dryE / (wetE + 1e-30)));
    std::fprintf (stderr, "%d room changes, %.2fx to %.2fx, up to %d rooms at once\n", moves, lo, hi, most);
    return 0;
}
