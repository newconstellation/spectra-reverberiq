#include "Parameters.h"
#include "dsp/Voices.h"

namespace vrq
{

namespace
{
    using namespace juce;

    constexpr int version = 1;

    ParameterID pid (const String& id) { return ParameterID { id, version }; }

    NormalisableRange<float> skewed (float min, float max, float centre, float interval = 0.0f)
    {
        NormalisableRange<float> range (min, max, interval);
        range.setSkewForCentre (centre);
        return range;
    }

    AudioParameterFloatAttributes withText (const String& label, std::function<String (float)> text)
    {
        return AudioParameterFloatAttributes().withLabel (label)
            .withStringFromValueFunction ([text] (float v, int) { return text (v); });
    }

    std::unique_ptr<RangedAudioParameter> fl (const char* id, const String& name, NormalisableRange<float> r, float def,
                                              AudioParameterFloatAttributes a)
    {
        return std::make_unique<AudioParameterFloat> (pid (id), name, r, def, a);
    }
}

AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    AudioProcessorValueTreeState::ParameterLayout layout;
    const auto dbps = [] { return withText ("dB/s", [] (float v) { return String (roundToInt (v)); }); };

    layout.add (fl (ids::threshold, "Threshold", { -70.0f, -20.0f, 0.5f }, -50.0f,
                    withText ("dB", [] (float v) { return String (v, 1); })));
    layout.add (fl (ids::gapDepth, "Gap depth", { 6.0f, 40.0f, 0.5f }, 24.0f,
                    withText ("dB", [] (float v) { return String (v, 1); })));
    layout.add (fl (ids::strike, "Strike", skewed (30.0f, 600.0f, 120.0f, 1.0f), 80.0f, dbps()));
    layout.add (fl (ids::cutoffSens, "Cutoff", skewed (30.0f, 600.0f, 150.0f, 1.0f), 150.0f, dbps()));
    layout.add (fl (ids::naturalDecay, "Natural decay", { 0.0f, 60.0f, 0.5f }, 0.0f, dbps()));
    layout.add (fl (ids::phraseTime, "Phrase time", skewed (0.5f, 2.0f, 1.0f, 0.01f), 1.0f,
                    withText ("x", [] (float v) { return String (v, 2); })));

    layout.add (fl (ids::range, "Range", { 3.0f, 24.0f, 0.5f }, 12.0f,
                    withText ("dB", [] (float v) { return String (v, 1); })));
    layout.add (std::make_unique<AudioParameterChoice> (pid (ids::direction), "When quiet",
                                                        StringArray { "Farther", "Closer" }, 0));
    layout.add (fl (ids::bloomSlope, "Bloom fall", skewed (3.0f, 40.0f, 12.0f, 0.5f), 12.0f, dbps()));
    layout.add (fl (ids::cutoffDecay, "Cutoff Decay", { -100.0f, 100.0f, 1.0f }, 0.0f,
                    withText ("%", [] (float v)
                    {
                        if (v < -0.5f) return "Vanish " + String (roundToInt (-v));
                        if (v > 0.5f) return "Bloom " + String (roundToInt (v));
                        return String ("Natural");
                    })));

    const auto pct = [] { return withText ("%", [] (float v) { return String (roundToInt (v)); }); };
    StringArray modes;
    for (const auto& voice : dsp::voices)
        modes.add (voice.name);
    layout.add (std::make_unique<AudioParameterChoice> (pid (ids::mode), "Mode", modes, 0));
    layout.add (fl (ids::size, "Size", skewed (0.5f, 2.0f, 1.0f, 0.01f), 1.0f,
                    withText ("x", [] (float v) { return String (v, 2); })));
    layout.add (fl (ids::decay, "Decay", skewed (0.2f, 10.0f, 2.0f, 0.01f), 1.8f,
                    withText ("s", [] (float v) { return String (v, v < 10.0f ? 2 : 1); })));
    layout.add (fl (ids::damping, "Damping", { 0.0f, 100.0f, 1.0f }, 40.0f, pct()));
    layout.add (fl (ids::preDelay, "Pre-delay", { 0.0f, 150.0f, 1.0f }, 20.0f,
                    withText ("ms", [] (float v) { return String (roundToInt (v)); })));
    layout.add (fl (ids::modulation, "Modulation", { 0.0f, 100.0f, 1.0f }, 30.0f, pct()));
    layout.add (fl (ids::width, "Width", { 0.0f, 150.0f, 1.0f }, 100.0f, pct()));
    layout.add (fl (ids::mix, "Mix", { -40.0f, 0.0f, 0.1f }, -14.0f,
                    withText ("dB", [] (float v) { return String (v, 1); })));
    layout.add (std::make_unique<AudioParameterBool> (pid (ids::dryOn), "Dry", true));
    layout.add (fl (ids::distanceAmount, "Distance amount", { 0.0f, 100.0f, 1.0f }, 60.0f, pct()));
    layout.add (fl (ids::bloomAmount, "Bloom amount", { 0.0f, 100.0f, 1.0f }, 60.0f, pct()));
    layout.add (fl (ids::sizeAmount, "Size amount", { 0.0f, 100.0f, 1.0f }, 0.0f, pct()));

    layout.add (std::make_unique<AudioParameterBool> (pid (ids::bypass), "Bypass", false));
    return layout;
}

} // namespace vrq
