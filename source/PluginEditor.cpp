#include "PluginEditor.h"
#include "ui/Theme.h"

#include <array>
#include <cmath>

namespace vrq
{

using namespace ui;

namespace
{
    juce::String valueText (juce::RangedAudioParameter& p, float v)
    {
        auto text = p.getText (p.convertTo0to1 (v), 0);
        const auto label = p.getLabel();
        // "Bloom 70" (Cutoff Decay) already says what it is; "40" needs its "%".
        const bool wordy = text.containsAnyOf ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz");
        return label.isEmpty() || (label == "%" && wordy) ? text : text + (label == "%" ? "" : " ") + label;
    }

    juce::String slopeText (float v)
    {
        return (v > 0.5f ? "+" : "") + juce::String (juce::roundToInt (v)) + " dB/s";
    }
}

VerberiqEditor::VerberiqEditor (VerberiqProcessor& p)
    : AudioProcessorEditor (p), processor (p)
{
    using R = Knob::Ring;

    scope.setBounds (14, 56, 836, 360);
    addAndMakeVisible (scope);

    addSwitch (ids::bypass, { "Bypass" }, 70, { width - 84, 13 }, true, Switch::Style::bypass);

    int top = 428;
    // Ears: what counts as playing, a strike, a cutoff; how notes fade; how long a phrase is.
    groups.push_back ({ "Ears", "what the detectors listen for", { 14, top, 540, 186 } });
    addKnob (ids::threshold, "Threshold", 52, { 22, top + 30 }, R::unipolar);
    addKnob (ids::gapDepth, "Gap depth", 52, { 109, top + 30 }, R::unipolar);
    addKnob (ids::strike, "Strike", 52, { 196, top + 30 }, R::unipolar);
    addKnob (ids::cutoffSens, "Cutoff", 52, { 283, top + 30 }, R::unipolar);
    addKnob (ids::naturalDecay, "Natural decay", 52, { 370, top + 30 }, R::unipolar);
    addKnob (ids::phraseTime, "Phrase time", 52, { 457, top + 30 }, R::bipolar);

    // Brain: how the readings become decisions.
    groups.push_back ({ "Brain", "how readings become decisions", { 562, top, 544, 186 }, true });
    addKnob (ids::range, "Range", 52, { 574, top + 30 }, R::copper);
    addKnob (ids::bloomSlope, "Bloom fall", 52, { 672, top + 30 }, R::copper);
    addKnob (ids::cutoffDecay, "Cutoff Decay", 64, { 770, top + 24 }, R::copperBi);
    addSwitch (ids::direction, { "Farther", "Closer" }, 92, { 900, top + 52 }, false, Switch::Style::copper);

    // Room: the reverb engine, and how far the performance may move it.
    top = 624;
    groups.push_back ({ "Room", "the reverb, and how far the performance moves it", { 14, top, 1092, 186 } });
    addKnob (ids::size, "Size", 52, { 22, top + 30 }, R::unipolar);
    addKnob (ids::decay, "Decay", 52, { 109, top + 30 }, R::unipolar);
    addKnob (ids::damping, "Damping", 52, { 196, top + 30 }, R::unipolar);
    addKnob (ids::preDelay, "Pre-delay", 52, { 283, top + 30 }, R::unipolar);
    addKnob (ids::modulation, "Modulation", 52, { 370, top + 30 }, R::unipolar);
    addKnob (ids::width, "Width", 52, { 457, top + 30 }, R::unipolar);
    addKnob (ids::mix, "Mix", 64, { 560, top + 24 }, R::unipolar);
    addSwitch (ids::mode, { "Signature", "Room", "Chamber", "Plate", "Hall" }, 86, { 64, top + 150 }, false);
    addSwitch (ids::dryOn, { "Dry" }, 56, { 584, top + 150 }, true);
    addKnob (ids::distanceAmount, "Distance amt", 52, { 700, top + 30 }, R::unipolar);
    addKnob (ids::bloomAmount, "Bloom amt", 52, { 800, top + 30 }, R::unipolar);
    addKnob (ids::sizeAmount, "Size amt", 52, { 900, top + 30 }, R::unipolar);

    setSize (width, height);
    startTimerHz (30);
}

VerberiqEditor::~VerberiqEditor() { stopTimer(); }

Knob& VerberiqEditor::addKnob (const char* id, const juce::String& label, int size, juce::Point<int> topLeft, Knob::Ring ring)
{
    auto* param = processor.apvts.getParameter (id);
    jassert (param != nullptr);
    Knob::Style style;
    style.label = label;
    style.ring = ring;
    style.onCopper = ring == Knob::Ring::copper || ring == Knob::Ring::copperBi;
    style.format = [param] (float v) { return valueText (*param, v); };
    const int w = juce::jmax (size + 30, 92);
    auto knob = std::make_unique<Knob> (*param, style, juce::Rectangle<float> ((float) (w - size) / 2.0f, 15.0f, (float) size, (float) size));
    knob->setBounds (topLeft.x, topLeft.y, w, size + 32);
    addAndMakeVisible (*knob);
    auto& ref = *knob;
    placed.push_back ({ knob.get(), id });
    owned.push_back (std::move (knob));
    return ref;
}

Switch& VerberiqEditor::addSwitch (const char* id, juce::StringArray labels, int buttonWidth, juce::Point<int> topLeft,
                                   bool toggle, Switch::Style style)
{
    auto* param = processor.apvts.getParameter (id);
    jassert (param != nullptr);
    std::vector<float> widths ((size_t) labels.size(), (float) buttonWidth);
    auto sw = std::make_unique<Switch> (labels, widths, style);
    if (toggle)
        sw->bindToggle (*param);
    else
        sw->bindChoice (*param);
    sw->setTooltip (param->getName (64));
    sw->setBounds (topLeft.x, topLeft.y, labels.size() * (buttonWidth - 1) + 1, 22);
    addAndMakeVisible (*sw);
    auto& ref = *sw;
    placed.push_back ({ sw.get(), id });
    owned.push_back (std::move (sw));
    return ref;
}

void VerberiqEditor::timerCallback()
{
    std::array<VerberiqProcessor::HistoryPoint, 256> fresh;
    const auto got = processor.readHistory (fresh.data(), (int) fresh.size());
    for (int i = 0; i < got; ++i)
        if (fresh[(size_t) i].ending != 0)
        {
            lastEnding = fresh[(size_t) i].ending;
            framesSinceEnding = 0;
        }
    ++framesSinceEnding;
    scope.push (fresh.data(), got);
    scope.setSettings (processor.detectorSettings(), processor.behaviorSettings());
    shownBrightness += 0.25f * (scope.latest().brightness - shownBrightness);
    scope.repaint();
    repaint (readoutArea);
}

void VerberiqEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (colours::chassisHi, (float) width * 0.5f, 0.0f, colours::chassisLo, (float) width * 0.5f, (float) height, false));
    g.fillAll();

    // Header
    g.setColour (juce::Colour (0xffe7eaee));
    g.setFont (fonts::display (15.0f));
    drawSpaced (g, "SPECTRA", { 22.0f, 12.0f, 120.0f, 24.0f }, juce::Justification::centredLeft, 0.16f);
    g.setColour (colours::copperHi);
    drawSpaced (g, "|", { 146.0f, 12.0f, 14.0f, 24.0f }, juce::Justification::centred, 0.0f);
    g.setColour (juce::Colour (0xffe7eaee));
    drawSpaced (g, "VERBERIQ", { 166.0f, 12.0f, 150.0f, 24.0f }, juce::Justification::centredLeft, 0.16f);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legend (11.0f));
    drawSpaced (g, juce::String (juce::CharPointer_UTF8 ("Performance-driven reverb  \xc2\xb7  test prototype v")) + JucePlugin_VersionString,
                { 330.0f, 12.0f, 640.0f, 24.0f }, juce::Justification::centredLeft, 0.14f);
    g.setColour (colours::groove);
    g.fillRect (0, 46, width, 1);

    for (const auto& grp : groups)
    {
        const auto r = grp.area.toFloat();
        if (grp.copper)
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff8a5330), r.getX(), r.getY(), juce::Colour (0xff5a321b), r.getX(), r.getBottom(), false));
            g.fillRoundedRectangle (r, 6.0f);
        }
        else
        {
            g.setColour (juce::Colour (0x40000000));
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (colours::groove);
            g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
        }
        g.setColour (grp.copper ? juce::Colour (0xfffff1e2) : colours::title);
        g.setFont (fonts::legendBold (12.0f));
        drawSpaced (g, grp.title.toUpperCase(), r.reduced (10.0f, 6.0f).withHeight (18.0f), juce::Justification::centredLeft, 0.16f);
        g.setColour (grp.copper ? juce::Colour (0xc0f3e2d0) : colours::inkDim);
        g.setFont (fonts::legend (11.0f));
        drawSpaced (g, grp.note, r.reduced (10.0f, 6.0f).withHeight (18.0f).withTrimmedLeft (70.0f), juce::Justification::centredLeft, 0.06f);
    }

    g.setColour (juce::Colour (0xfffff1e2));
    g.setFont (fonts::legendBold (10.5f));
    drawSpaced (g, "WHEN QUIET, SINGER MOVES", { 896.0f, 428.0f + 32.0f, 206.0f, 14.0f }, juce::Justification::centredLeft, 0.08f);
    g.setColour (juce::Colour (0xd0f3e2d0));
    g.setFont (fonts::legend (11.0f));
    g.drawText ("Farther: more room, darker", juce::Rectangle<int> (900, 428 + 80, 196, 14), juce::Justification::centredLeft, false);
    g.drawText ("Closer: less room", juce::Rectangle<int> (900, 428 + 94, 196, 14), juce::Justification::centredLeft, false);
    g.setColour (colours::groove);
    g.fillRect (680, 624 + 30, 1, 120);
    g.setColour (colours::inkDim);
    g.setFont (fonts::legendBold (10.0f));
    drawSpaced (g, "MODE", { 24.0f, 624.0f + 154.0f, 40.0f, 14.0f }, juce::Justification::centredLeft, 0.14f);
    drawSpaced (g, "PERFORMANCE MOVES IT", { 700.0f, 624.0f + 8.0f, 220.0f, 14.0f }, juce::Justification::centredLeft, 0.14f);

    // Hints under the controls
    g.setFont (fonts::legend (11.0f));
    g.setColour (colours::inkDim);
    const float hintY = 428.0f + 122.0f;
    g.drawFittedText ("Threshold / Gap depth: not playing is under the threshold, or this far under the singer's own level "
                      "(breaths, bleed). Strike / Cutoff: how steep a rise or fall must be. Natural decay: how fast a note "
                      "fades on its own: 0 for voice, about 30 for guitar, so the room follows the picking, not the ringing.",
                      juce::Rectangle<int> (26, (int) hintY, 516, 58), juce::Justification::topLeft, 4);
    g.setColour (juce::Colour (0xd0f3e2d0));
    g.drawFittedText ("Range: dB from the phrase level to fully far or near. Bloom fall: phrase fall for a fully open room. "
                      "Cutoff Decay: on a hard stop, the room vanishes with the singer (left) or blooms into the silence (right).",
                      juce::Rectangle<int> (574, (int) hintY, 520, 58), juce::Justification::topLeft, 4);
    g.setColour (colours::inkDim);
    g.drawFittedText ("Distance amt: far is wetter, darker, sooner; near is drier and brighter. "
                      "Bloom amt: an opening phrase lengthens the decay up to 2.5x and lifts the room. "
                      "Size amt: new notes go to a bigger room when far, a smaller one when near; old notes ring out in theirs.",
                      juce::Rectangle<int> (700, 624 + 122, 396, 58), juce::Justification::topLeft, 4);

    paintReadouts (g);
}

void VerberiqEditor::paintReadouts (juce::Graphics& g)
{
    const auto r = readoutArea.toFloat();
    g.setColour (colours::screen);
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (colours::groove);
    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

    const auto& p = scope.latest();
    float y = r.getY() + 12.0f;
    const auto heading = [&] (const juce::String& text)
    {
        g.setColour (colours::inkDim);
        g.setFont (fonts::legendBold (10.0f));
        drawSpaced (g, text, { r.getX() + 14.0f, y, r.getWidth() - 28.0f, 14.0f }, juce::Justification::centredLeft, 0.16f);
        y += 20.0f;
    };
    const auto row = [&] (const juce::String& name, const juce::String& value, juce::Colour c)
    {
        g.setColour (colours::inkDim);
        g.setFont (fonts::legend (12.0f));
        g.drawText (name, juce::Rectangle<float> (r.getX() + 14.0f, y, 110.0f, 18.0f), juce::Justification::centredLeft, false);
        g.setColour (c);
        g.setFont (fonts::mono (13.0f));
        g.drawText (value, juce::Rectangle<float> (r.getX() + 110.0f, y, r.getWidth() - 124.0f, 18.0f), juce::Justification::centredRight, false);
        y += 21.0f;
    };
    const auto bar = [&] (const juce::String& name, float v, juce::Colour c, const juce::String& lo, const juce::String& hi)
    {
        g.setColour (colours::inkDim);
        g.setFont (fonts::legend (12.0f));
        g.drawText (name, juce::Rectangle<float> (r.getX() + 14.0f, y, 110.0f, 16.0f), juce::Justification::centredLeft, false);
        g.setFont (fonts::legend (9.5f));
        g.setColour (colours::inkFaint);
        g.drawText (lo, juce::Rectangle<float> (r.getX() + 110.0f, y, 60.0f, 16.0f), juce::Justification::centredLeft, false);
        g.drawText (hi, juce::Rectangle<float> (r.getRight() - 74.0f, y, 60.0f, 16.0f), juce::Justification::centredRight, false);
        const juce::Rectangle<float> track (r.getX() + 14.0f, y + 18.0f, r.getWidth() - 28.0f, 5.0f);
        g.setColour (colours::ledOff);
        g.fillRoundedRectangle (track, 2.5f);
        g.setColour (c);
        g.fillRoundedRectangle (track.withWidth (juce::jmax (3.0f, track.getWidth() * juce::jlimit (0.0f, 1.0f, v))), 2.5f);
        y += 32.0f;
    };

    heading ("EARS");
    g.setColour (p.active ? colours::lift : colours::inkFaint);
    g.setFont (fonts::legendBold (12.0f));
    juce::String state = p.active ? "PLAYING" : "NOT PLAYING";
    if (framesSinceEnding < 60)
        state = lastEnding == 2 ? "HARD CUTOFF" : "SOFT ENDING";
    g.setColour (framesSinceEnding < 60 ? (lastEnding == 2 ? colours::cut : colours::amber) : (p.active ? colours::lift : colours::inkFaint));
    drawSpaced (g, state, { r.getX() + 14.0f, y - 20.0f, r.getWidth() - 28.0f, 14.0f }, juce::Justification::centredRight, 0.14f);

    row ("Level", p.levelDb < -100.0f ? juce::String ("-") : formatDb (p.levelDb) + " dB", colours::ink);
    row ("Phrase level", p.phraseDb < -100.0f ? juce::String ("-") : formatDb (p.phraseDb) + " dB", colours::mid);
    row ("Note slope", slopeText (p.shortSlope), colours::ink);
    row ("Phrase slope", slopeText (p.mediumSlope), colours::mid);
    bar ("Brightness", shownBrightness, colours::ink, "dark", "bright");

    y += 6.0f;
    heading ("BRAIN");
    bar ("Distance", p.distance, colours::stage1, "near", "far");
    bar ("Bloom", p.bloom, colours::copperHi, "tight", "open");
    bar ("Tail", p.tail, colours::lift, "cut", "full");
    bar ("Strike / flow", p.strikeFlow, colours::boost, "flow", "strike");
    bar ("Room size", 0.5f + 0.5f * std::log2 (p.roomSize), colours::stage1, "small", "big");
}

} // namespace vrq
