#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestSignals.h"

#include <gtest/gtest.h>
#include <juce_audio_utils/juce_audio_utils.h>

using vrq::VerberiqProcessor;
namespace ids = vrq::ids;

namespace
{
    class ProcessorTest : public ::testing::Test
    {
    protected:
        juce::ScopedJuceInitialiser_GUI gui;
    };

    /** A sung-like test phrase: a swell, held notes with strikes, a phrase
        that relaxes, a hard cutoff, then a long fade. */
    std::vector<float> testPhrase()
    {
        auto shape = [] (double s)
        {
            if (s < 0.3) return vrq::test::silence;
            if (s < 1.3) return -40.0 + 22.0 * (s - 0.3);                       // swell in
            if (s < 3.0) return -18.0 + (std::fmod (s, 0.4) < 0.03 ? 4.0 : 0.0); // notes with attacks
            if (s < 4.2) return -18.0 - 30.0 * (s - 3.0);                       // phrase relaxes away
            if (s < 4.6) return vrq::test::silence;
            if (s < 5.6) return -16.0;                                          // new phrase
            if (s < 6.0) return vrq::test::silence;                             // hard cutoff
            if (s < 6.2) return -20.0;
            if (s < 7.7) return -20.0 - 30.0 * (s - 6.2);                       // long fade
            return vrq::test::silence;
        };
        return vrq::test::shapedTone (8.0, shape);
    }

    /** Plays a mono signal through the processor in odd block sizes; the
        output (left) is appended to `out` if given. */
    template <typename Each>
    void play (VerberiqProcessor& p, const std::vector<float>& x, Each&& each, std::vector<float>* out = nullptr)
    {
        p.prepareToPlay (48000.0, 512);
        juce::MidiBuffer midi;
        const int sizes[] { 512, 1, 37, 256, 0, 129 };
        size_t pos = 0, k = 0;
        while (pos < x.size())
        {
            const int n = (int) std::min<size_t> ((size_t) sizes[k++ % 6], x.size() - pos);
            juce::AudioBuffer<float> b (2, juce::jmax (1, n));
            b.clear();
            for (int i = 0; i < n; ++i)
                b.setSample (0, i, x[pos + (size_t) i]), b.setSample (1, i, x[pos + (size_t) i]);
            b.setSize (2, n, true, false, true);
            p.processBlock (b, midi);
            for (int i = 0; i < n; ++i)
            {
                ASSERT_TRUE (std::isfinite (b.getSample (0, i)));
                if (out != nullptr) out->push_back (b.getSample (0, i));
            }
            pos += (size_t) n;
            each();
        }
    }
}

TEST_F (ProcessorTest, AudioPassesThroughAndHistoryFills)
{
    VerberiqProcessor p;
    const auto x = testPhrase();
    std::vector<VerberiqProcessor::HistoryPoint> points;
    std::array<VerberiqProcessor::HistoryPoint, 64> buf;
    play (p, x, [&]
    {
        const auto got = p.readHistory (buf.data(), (int) buf.size());
        points.insert (points.end(), buf.begin(), buf.begin() + got);
    });
    EXPECT_NEAR ((double) points.size(), 800.0, 2.0);   // 8 s at 10 ms
    int hard = 0, soft = 0, strikes = 0;
    for (const auto& pt : points)
    {
        hard += pt.ending == 2;
        soft += pt.ending == 1;
        strikes += pt.strike;
    }
    EXPECT_EQ (hard, 1);
    EXPECT_EQ (soft, 2);
    EXPECT_GE (strikes, 6);
}

TEST_F (ProcessorTest, BypassIsDryAndDryOffIsWetOnly)
{
    const auto x = testPhrase();
    std::vector<float> bypassed, wetOnly, normal;
    {
        VerberiqProcessor p;
        p.apvts.getParameter (ids::bypass)->setValueNotifyingHost (1.0f);
        play (p, x, [] {}, &bypassed);
    }
    for (size_t i = 0; i < x.size(); ++i)
        ASSERT_NEAR (bypassed[i], x[i], 1.0e-6f);
    {
        VerberiqProcessor p;
        p.apvts.getParameter (ids::dryOn)->setValueNotifyingHost (0.0f);
        play (p, x, [] {}, &wetOnly);
    }
    {
        VerberiqProcessor p;
        play (p, x, [] {}, &normal);
    }
    // Dry + wet = normal (after the 10 ms dry fade at the start).
    double err = 0.0, wet = 0.0;
    for (size_t i = 4800; i < x.size(); ++i)
    {
        err = std::max (err, (double) std::abs (normal[i] - (x[i] + wetOnly[i])));
        wet = std::max (wet, (double) std::abs (wetOnly[i]));
    }
    EXPECT_LT (err, 1.0e-5);
    EXPECT_GT (wet, 0.01);   // there is a room
    // The room rings on after the last note (7.7 s) and the tail is reported.
    double after = 0.0;
    for (size_t i = (size_t) (7.75 * 48000); i < x.size(); ++i) after = std::max (after, (double) std::abs (wetOnly[i]));
    EXPECT_GT (after, 1.0e-4);
    VerberiqProcessor p;
    EXPECT_NEAR (p.getTailLengthSeconds(), 1.8 * 2.5 + 0.2, 1.0e-3);
}

TEST_F (ProcessorTest, WhenQuietSwitchReachesTheRoomAtEveryRange)
{
    // Loud 3 s, then 6 dB quieter: stepping back must be wetter than leaning in.
    const auto x = vrq::test::shapedTone (4.5, [] (double s) { return s < 3.0 ? -15.0 : -21.0; });
    auto wetDb = [&] (float range, float lean)
    {
        VerberiqProcessor p;
        auto* r = p.apvts.getParameter (ids::range);
        r->setValueNotifyingHost (r->convertTo0to1 (range));
        p.apvts.getParameter (ids::direction)->setValueNotifyingHost (lean);
        p.apvts.getParameter (ids::dryOn)->setValueNotifyingHost (0.0f);
        std::vector<float> out;
        play (p, x, [] {}, &out);
        double e = 0.0;
        for (size_t i = (size_t) (3.5 * 48000); i < (size_t) (4.2 * 48000); ++i) e += (double) out[i] * out[i];
        return 10.0 * std::log10 (e);
    };
    const double at4 = wetDb (4.0f, 0.0f) - wetDb (4.0f, 1.0f);
    const double at18 = wetDb (18.0f, 0.0f) - wetDb (18.0f, 1.0f);
    std::printf ("steps back minus leans in: %.1f dB at Range 4, %.1f dB at Range 18\n", at4, at18);
    EXPECT_GT (at4, 5.0);
    EXPECT_GT (at4, at18);
}

TEST_F (ProcessorTest, StateRoundTrips)
{
    VerberiqProcessor a, b;
    a.apvts.getParameter (ids::cutoffDecay)->setValueNotifyingHost (0.9f);
    a.apvts.getParameter (ids::direction)->setValueNotifyingHost (1.0f);
    juce::MemoryBlock state;
    a.getStateInformation (state);
    b.setStateInformation (state.getData(), (int) state.getSize());
    EXPECT_NEAR (b.apvts.getRawParameterValue (ids::cutoffDecay)->load(), 80.0f, 0.6f);
    EXPECT_EQ (b.apvts.getRawParameterValue (ids::direction)->load(), 1.0f);
}

TEST_F (ProcessorTest, MonoAndStereoLayouts)
{
    VerberiqProcessor p;
    juce::AudioProcessor::BusesLayout mono, stereo, mixed;
    mono.inputBuses.add (juce::AudioChannelSet::mono());
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    mixed.inputBuses.add (juce::AudioChannelSet::mono());
    mixed.outputBuses.add (juce::AudioChannelSet::stereo());
    EXPECT_TRUE (p.checkBusesLayoutSupported (mono));
    EXPECT_TRUE (p.checkBusesLayoutSupported (stereo));
    EXPECT_FALSE (p.checkBusesLayoutSupported (mixed));
}

TEST_F (ProcessorTest, EditorPaintsTheScope)
{
    VerberiqProcessor p;
    p.apvts.getParameter (ids::cutoffDecay)->setValueNotifyingHost (0.85f);   // bloom 70
    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto* ed = dynamic_cast<vrq::VerberiqEditor*> (editor.get());
    ASSERT_NE (ed, nullptr);
    EXPECT_EQ (ed->controls().size(), 23u);   // every parameter
    int calls = 0;
    play (p, testPhrase(), [&] { if (++calls % 4 == 0) ed->timerCallbackForTests(); });
    ed->timerCallbackForTests();
    auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
    EXPECT_EQ (image.getWidth(), vrq::VerberiqEditor::width);
    // Set SH_SNAPSHOT=/path/to/file.png to look at the result.
    if (auto path = juce::SystemStats::getEnvironmentVariable ("SH_SNAPSHOT", {}); path.isNotEmpty())
    {
        juce::File file (path);
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (image, out);
    }
}
