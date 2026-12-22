#include "DetectorScope.h"
#include "Theme.h"

#include <algorithm>
#include <cmath>

namespace vrq::ui
{

namespace
{
    // Slopes span a huge range (a few dB/s for a phrase, hundreds for an
    // attack), so the note lane uses a signed log-like scale.
    float squash (float dbPerSecond)
    {
        const auto a = std::abs (dbPerSecond);
        return std::copysign (std::log10 (1.0f + a / 10.0f), dbPerSecond);   // 0 at 0, 1.6 at 400
    }
    constexpr float noteMax = 1.65f;   // squash (~436 dB/s)
    constexpr float phraseMax = 30.0f; // dB/s

    const juce::Colour levelColour { 0xffc9cdd4 };
    const juce::Colour phraseColour { 0xff9fe3ff };
    const juce::Colour distanceColour { 0xff8fb8ff };
    const juce::Colour bloomColour { 0xffe5a06a };
    const juce::Colour tailColour { 0xff7fd08f };
    const juce::Colour strikeColour { 0xff4fa9ff };
    const juce::Colour hardColour { 0xffff4a3d };
    const juce::Colour softColour { 0xffffb648 };
}

DetectorScope::DetectorScope()
{
    history.resize ((size_t) historyLength);
    setOpaque (false);
}

void DetectorScope::push (const Point* points, int count)
{
    if (count <= 0)
        return;
    const auto keep = (size_t) std::min (count, historyLength);
    std::move (history.begin() + (std::ptrdiff_t) keep, history.end(), history.begin());
    std::copy (points + (count - (int) keep), points + count, history.end() - (std::ptrdiff_t) keep);
}

float DetectorScope::xFor (const Lane& lane, size_t index) const
{
    return lane.area.getX() + lane.area.getWidth() * (float) index / (float) (historyLength - 1);
}

float DetectorScope::yFor (const Lane& lane, float v)
{
    const auto t = std::clamp ((v - lane.lo) / (lane.hi - lane.lo), 0.0f, 1.0f);
    return lane.area.getBottom() - t * lane.area.getHeight();
}

void DetectorScope::paintLane (juce::Graphics& g, const Lane& lane) const
{
    g.setColour (colours::screen);
    g.fillRoundedRectangle (lane.area.expanded (0.0f, 2.0f), 3.0f);
    g.setColour (colours::groove);
    g.drawRoundedRectangle (lane.area.expanded (0.5f, 2.5f), 3.0f, 1.0f);
    // One-second grid
    g.setColour (juce::Colour (0xff12161d));
    for (int s = 1; s < historyLength / 100; ++s)
    {
        const auto x = xFor (lane, (size_t) (historyLength - 1 - s * 100));
        g.drawVerticalLine (juce::roundToInt (x), lane.area.getY(), lane.area.getBottom());
    }
    g.setColour (colours::inkDim);
    g.setFont (fonts::legendBold (10.0f));
    drawSpaced (g, lane.title, { lane.area.getX() + 6.0f, lane.area.getY() + 2.0f, 160.0f, 13.0f },
                juce::Justification::centredLeft, 0.16f);
}

void DetectorScope::paintTrace (juce::Graphics& g, const Lane& lane, float (*get) (const Point&),
                                juce::Colour colour, float thickness) const
{
    juce::Path p;
    for (size_t i = 0; i < history.size(); ++i)
    {
        const auto x = xFor (lane, i), y = yFor (lane, get (history[i]));
        if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
    }
    g.setColour (colour);
    g.strokePath (p, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void DetectorScope::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float gap = 10.0f;
    const float h = b.getHeight() - 3.0f * gap;
    Lane level { "LEVEL", b.withHeight (h * 0.36f), -70.0f, 0.0f };
    Lane note { "NOTE SLOPE", level.area.withY (level.area.getBottom() + gap).withHeight (h * 0.18f), -noteMax, noteMax };
    Lane phrase { "PHRASE SLOPE", note.area.withY (note.area.getBottom() + gap).withHeight (h * 0.18f), -phraseMax, phraseMax };
    Lane decide { "DECISIONS", phrase.area.withY (phrase.area.getBottom() + gap).withHeight (h * 0.28f), 0.0f, 1.0f };

    for (const auto* lane : { &level, &note, &phrase, &decide })
        paintLane (g, *lane);

    // LEVEL: playing shaded, threshold line, level, phrase level, markers.
    {
        const auto& a = level.area;
        g.setColour (juce::Colour (0x1a4fa9ff));
        const float w = a.getWidth() / (float) (historyLength - 1);
        for (size_t i = 0; i < history.size(); ++i)
            if (history[i].active)
                g.fillRect (xFor (level, i), a.getY(), w + 0.5f, a.getHeight());

        g.setColour (colours::inkFaint);
        const float thrY = yFor (level, (float) det.thresholdDb);
        const float dashes[] = { 4.0f, 4.0f };
        g.drawDashedLine ({ a.getX(), thrY, a.getRight(), thrY }, dashes, 2, 1.0f);

        paintTrace (g, level, [] (const Point& p) { return p.phraseDb; }, phraseColour.withAlpha (0.55f), 1.2f);
        paintTrace (g, level, [] (const Point& p) { return p.levelDb; }, levelColour, 1.4f);

        for (size_t i = 0; i < history.size(); ++i)
        {
            const auto x = xFor (level, i);
            if (history[i].strike)
            {
                g.setColour (strikeColour);
                g.fillRect (x - 1.0f, a.getY(), 2.0f, 9.0f);
            }
            if (history[i].ending != 0)
            {
                g.setColour (history[i].ending == 2 ? hardColour : softColour);
                g.fillRect (x - 1.0f, a.getY(), 2.0f, a.getHeight());
            }
        }
        g.setColour (colours::inkFaint);
        g.setFont (fonts::mono (9.0f));
        for (float db : { -60.0f, -40.0f, -20.0f })
            g.drawText (juce::String ((int) db), juce::Rectangle<float> (a.getRight() - 30.0f, yFor (level, db) - 6.0f, 26.0f, 12.0f),
                        juce::Justification::centredRight, false);
    }

    // NOTE SLOPE: zero, strike and cutoff lines.
    {
        const auto& a = note.area;
        g.setColour (colours::inkFaint);
        g.drawHorizontalLine (juce::roundToInt (yFor (note, 0.0f)), a.getX(), a.getRight());
        const float dashes[] = { 3.0f, 3.0f };
        g.setColour (strikeColour.withAlpha (0.6f));
        const auto sy = yFor (note, squash ((float) det.strikeDbPerSecond));
        g.drawDashedLine ({ a.getX(), sy, a.getRight(), sy }, dashes, 2, 1.0f);
        g.setColour (hardColour.withAlpha (0.6f));
        const auto cy = yFor (note, squash (-(float) det.cutoffDbPerSecond));
        g.drawDashedLine ({ a.getX(), cy, a.getRight(), cy }, dashes, 2, 1.0f);
        paintTrace (g, note, [] (const Point& p) { return squash (p.shortSlope); }, levelColour, 1.1f);
    }

    // PHRASE SLOPE: zero and the full-bloom line.
    {
        const auto& a = phrase.area;
        g.setColour (colours::inkFaint);
        g.drawHorizontalLine (juce::roundToInt (yFor (phrase, 0.0f)), a.getX(), a.getRight());
        const float dashes[] = { 3.0f, 3.0f };
        g.setColour (bloomColour.withAlpha (0.6f));
        const auto by = yFor (phrase, -(float) beh.bloomSlope);
        g.drawDashedLine ({ a.getX(), by, a.getRight(), by }, dashes, 2, 1.0f);
        paintTrace (g, phrase, [] (const Point& p) { return p.mediumSlope; }, phraseColour, 1.6f);
    }

    // DECISIONS
    paintTrace (g, decide, [] (const Point& p) { return p.strikeFlow; }, strikeColour.withAlpha (0.7f), 1.2f);
    paintTrace (g, decide, [] (const Point& p) { return p.tail; }, tailColour, 1.4f);
    paintTrace (g, decide, [] (const Point& p) { return p.distance; }, distanceColour, 1.8f);
    paintTrace (g, decide, [] (const Point& p) { return p.bloom; }, bloomColour, 1.8f);

    // Legend under the decisions title
    {
        struct Key { const char* name; juce::Colour c; };
        const Key keys[] { { "DISTANCE", distanceColour }, { "BLOOM", bloomColour }, { "TAIL", tailColour }, { "STRIKE / FLOW", strikeColour } };
        float x = decide.area.getX() + 110.0f;
        g.setFont (fonts::legend (10.0f));
        for (const auto& k : keys)
        {
            g.setColour (k.c);
            g.fillRect (x, decide.area.getY() + 7.0f, 10.0f, 3.0f);
            g.setColour (colours::inkDim);
            drawSpaced (g, k.name, { x + 14.0f, decide.area.getY() + 2.0f, 100.0f, 13.0f }, juce::Justification::centredLeft, 0.12f);
            x += 30.0f + juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), k.name) * 1.15f;
        }
    }
}

} // namespace vrq::ui
