#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace vrq
{

VerberiqProcessor::VerberiqProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createParameterLayout())
{
    bypassParam = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter (ids::bypass));
    jassert (bypassParam != nullptr);
}

dsp::DetectorSettings VerberiqProcessor::detectorSettings() const noexcept
{
    const auto v = [this] (const char* id) { return (double) apvts.getRawParameterValue (id)->load(); };
    dsp::DetectorSettings s;
    s.thresholdDb = v (ids::threshold);
    s.gapDepthDb = v (ids::gapDepth);
    s.strikeDbPerSecond = v (ids::strike);
    s.cutoffDbPerSecond = v (ids::cutoffSens);
    s.naturalDecay = v (ids::naturalDecay);
    s.phraseScale = v (ids::phraseTime);
    return s;
}

dsp::BehaviorSettings VerberiqProcessor::behaviorSettings() const noexcept
{
    const auto v = [this] (const char* id) { return (double) apvts.getRawParameterValue (id)->load(); };
    dsp::BehaviorSettings s;
    s.rangeDb = v (ids::range);
    s.quietLeansIn = v (ids::direction) > 0.5;
    s.bloomSlope = v (ids::bloomSlope);
    s.cutoffDecay = v (ids::cutoffDecay) / 100.0;
    return s;
}

dsp::RoomSettings VerberiqProcessor::roomSettings() const noexcept
{
    const auto v = [this] (const char* id) { return (double) apvts.getRawParameterValue (id)->load(); };
    dsp::RoomSettings s;
    s.mode = juce::roundToInt (v (ids::mode));
    s.size = v (ids::size);
    s.decaySeconds = v (ids::decay);
    s.damping = v (ids::damping) / 100.0;
    s.preDelayMs = v (ids::preDelay);
    s.modulation = v (ids::modulation) / 100.0;
    s.width = v (ids::width) / 100.0;
    return s;
}

dsp::MotionAmounts VerberiqProcessor::motionAmounts() const noexcept
{
    const auto v = [this] (const char* id) { return (double) apvts.getRawParameterValue (id)->load(); };
    dsp::MotionAmounts a;
    a.distance = v (ids::distanceAmount) / 100.0;
    a.bloom = v (ids::bloomAmount) / 100.0;
    a.size = v (ids::sizeAmount) / 100.0;
    a.mixDb = v (ids::mix);
    return a;
}

double VerberiqProcessor::getTailLengthSeconds() const
{
    // Longest the tail can ring: the decay at full bloom (2.5x) in the
    // largest room the performance may ask for, plus pre-delay.
    const auto grow = std::sqrt (std::pow (2.0, apvts.getRawParameterValue (ids::sizeAmount)->load() / 100.0));
    return apvts.getRawParameterValue (ids::decay)->load() * 2.5 * grow + 0.2;
}

void VerberiqProcessor::prepareToPlay (double sampleRate, int)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    detectors.prepare (currentSampleRate, detectorSettings());
    behavior.prepare (currentSampleRate, behaviorSettings());
    reverb.prepare (currentSampleRate, roomSettings());
    dryGain.reset (currentSampleRate, 0.01);
    wetEnable.reset (currentSampleRate, 0.01);
    dryGain.setCurrentAndTargetValue (1.0f);
    wetEnable.setCurrentAndTargetValue (bypassParam->get() ? 0.0f : 1.0f);
    controlCountdown = 0;
    stepSamples = juce::jmax (1, juce::roundToInt (historyStepSeconds * currentSampleRate));
    resetAccumulator();
    setLatencySamples (0);
}

void VerberiqProcessor::reset()
{
    detectors.reset();
    behavior.reset();
    reverb.reset();
    resetAccumulator();
}

bool VerberiqProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void VerberiqProcessor::updateSettings() noexcept
{
    detectors.setSettings (detectorSettings());
    behavior.setSettings (behaviorSettings());
    reverb.setRoom (roomSettings());
    const bool bypassed = bypassParam->get();
    dryGain.setTargetValue (bypassed || apvts.getRawParameterValue (ids::dryOn)->load() > 0.5f ? 1.0f : 0.0f);
    wetEnable.setTargetValue (bypassed ? 0.0f : 1.0f);
}

void VerberiqProcessor::resetAccumulator() noexcept
{
    accumulator = {};
    accumulator.levelDb = -120.0f;
    mediumSum = 0.0;
    stepCount = 0;
}

void VerberiqProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numIn = getTotalNumInputChannels();
    for (auto c = numIn; c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, buffer.getNumSamples());

    updateSettings();

    const int n = buffer.getNumSamples();
    if (numIn == 0 || n == 0)
        return;
    float* left = buffer.getWritePointer (0);
    float* right = numIn > 1 ? buffer.getWritePointer (1) : nullptr;
    const auto amounts = motionAmounts();

    for (int i = 0; i < n; ++i)
    {
        const float inL = left[i], inR = right != nullptr ? right[i] : inL;
        const auto& r = detectors.process (inL, inR);
        const auto& d = behavior.process (r);

        if (--controlCountdown <= 0)
        {
            reverb.setMotion (dsp::motionFor (d, amounts), dsp::sizeMultipleFor (d, amounts), amounts.size <= 0.0);
            controlCountdown = controlInterval;
        }
        float wetL, wetR;
        reverb.process (inL, inR, r.strike, wetL, wetR);
        const float dg = dryGain.getNextValue(), we = wetEnable.getNextValue();
        if (right != nullptr)
        {
            left[i] = inL * dg + wetL * we;
            right[i] = inR * dg + wetR * we;
        }
        else
            left[i] = inL * dg + 0.5f * (wetL + wetR) * we;

        auto& a = accumulator;
        a.levelDb = juce::jmax (a.levelDb, (float) r.levelDb);
        if (std::abs (r.shortSlope) > std::abs (a.shortSlope))
            a.shortSlope = (float) r.shortSlope;
        mediumSum += r.mediumSlope;
        a.active = a.active || r.active;
        a.strike = a.strike || r.strike;
        if (r.ending != dsp::Readings::Ending::none)
            a.ending = (std::uint8_t) juce::jmax ((int) a.ending, r.ending == dsp::Readings::Ending::hard ? 2 : 1);

        if (++stepCount >= stepSamples)
        {
            a.mediumSlope = (float) (mediumSum / stepCount);
            a.brightness = (float) r.brightness;
            a.phraseDb = (float) d.phraseDb;
            a.distance = (float) d.distance;
            a.bloom = (float) d.bloom;
            a.tail = (float) d.tail;
            a.strikeFlow = (float) d.strikeFlow;
            a.roomSize = (float) reverb.activeMultiple();
            if (historyFifo.getFreeSpace() > 0)
            {
                const auto w = historyFifo.write (1);
                historyBuffer[(size_t) (w.blockSize1 > 0 ? w.startIndex1 : w.startIndex2)] = a;
            }
            resetAccumulator();
        }
    }
}

int VerberiqProcessor::readHistory (HistoryPoint* dest, int max) noexcept
{
    const auto r = historyFifo.read (juce::jmin (max, historyFifo.getNumReady()));
    int k = 0;
    for (int i = 0; i < r.blockSize1; ++i) dest[k++] = historyBuffer[(size_t) (r.startIndex1 + i)];
    for (int i = 0; i < r.blockSize2; ++i) dest[k++] = historyBuffer[(size_t) (r.startIndex2 + i)];
    return k;
}

void VerberiqProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", 1, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void VerberiqProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* VerberiqProcessor::createEditor() { return new VerberiqEditor (*this); }

} // namespace vrq

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new vrq::VerberiqProcessor(); }
