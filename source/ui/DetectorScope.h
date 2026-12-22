#pragma once

#include "../PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace vrq::ui
{

/** Scrolling picture of the last 8 s of what the ears read and the brain
    decides, newest on the right:

    LEVEL         level, the phrase level it is measured against, the
                  threshold, playing (shaded), strikes (blue ticks) and
                  endings (amber soft, red hard)
    NOTE SLOPE    short slope, dB/s, with the strike and cutoff lines
    PHRASE SLOPE  medium slope, dB/s, with the full-bloom line
    DECISIONS     distance, bloom, tail and strike/flow, 0..1
*/
class DetectorScope final : public juce::Component
{
public:
    static constexpr int historyLength = 800;   // 8 s at 10 ms a point
    using Point = VerberiqProcessor::HistoryPoint;

    DetectorScope();
    /** Adds new points (oldest first). */
    void push (const Point* points, int count);
    void setSettings (const dsp::DetectorSettings& d, const dsp::BehaviorSettings& b) { det = d; beh = b; }
    const Point& latest() const { return history.back(); }

    void paint (juce::Graphics&) override;

private:
    struct Lane { juce::String title; juce::Rectangle<float> area; float lo, hi; };
    void paintLane (juce::Graphics&, const Lane&) const;
    void paintTrace (juce::Graphics&, const Lane&, float (*get) (const Point&), juce::Colour, float thickness) const;
    float xFor (const Lane&, size_t index) const;
    static float yFor (const Lane&, float v);

    std::vector<Point> history;
    dsp::DetectorSettings det;
    dsp::BehaviorSettings beh;
};

} // namespace vrq::ui
