#pragma once

#include "PluginProcessor.h"
#include "ui/Controls.h"
#include "ui/DetectorScope.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace vrq
{

/** Test-prototype panel: the scope of what the ears read and the brain
    decides, a column of live readouts, and the Ears, Brain and Room
    controls in the SPECTRA knob style. */
class VerberiqEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    static constexpr int width = 1120, height = 822;

    explicit VerberiqEditor (VerberiqProcessor&);
    ~VerberiqEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override {}

    /** For tests. */
    struct Placed { juce::Component* component; juce::String paramId; };
    const std::vector<Placed>& controls() const noexcept { return placed; }
    void timerCallbackForTests() { timerCallback(); }

private:
    void timerCallback() override;
    ui::Knob& addKnob (const char* id, const juce::String& label, int size, juce::Point<int> topLeft, ui::Knob::Ring ring);
    ui::Switch& addSwitch (const char* id, juce::StringArray labels, int buttonWidth, juce::Point<int> topLeft,
                           bool toggle, ui::Switch::Style style = ui::Switch::Style::normal);
    void paintReadouts (juce::Graphics&);

    struct Group { juce::String title; juce::String note; juce::Rectangle<int> area; bool copper = false; };

    VerberiqProcessor& processor;
    ui::DetectorScope scope;
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<Placed> placed;
    std::vector<Group> groups;
    juce::Rectangle<int> readoutArea { 862, 56, 244, 360 };

    int lastEnding = 0, framesSinceEnding = 1000;
    float shownBrightness = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VerberiqEditor)
};

} // namespace vrq
