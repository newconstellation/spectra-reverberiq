#pragma once

#include "Parameters.h"
#include "dsp/Behavior.h"
#include "dsp/Detectors.h"
#include "dsp/Mapping.h"
#include "dsp/RoomPool.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

namespace vrq
{

/** SPECTRA | VERBERIQ: a reverb the performance moves.

    The ears (level, note and phrase slopes, brightness, activity, strikes,
    endings) listen to the input, the brain turns that into decisions
    (distance, bloom, tail, strike/flow), and one algorithmic room carries
    them out through controls that change no delay length: wet level,
    tone into the room, early reflections, decay and the tail. The editor
    draws what the ears read and the brain decides. */
class VerberiqProcessor final : public juce::AudioProcessor
{
public:
    VerberiqProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    juce::AudioProcessorValueTreeState apvts;

    /** One point of the detector history, every 10 ms. */
    struct HistoryPoint
    {
        float levelDb = -120.0f, phraseDb = -120.0f;
        float shortSlope = 0.0f, mediumSlope = 0.0f;   // dB/s: largest magnitude (short), mean (medium)
        float brightness = 0.0f;
        float distance = 0.5f, bloom = 0.0f, tail = 1.0f, strikeFlow = 0.0f;
        float roomSize = 1.0f;   // against the Size knob
        bool active = false, strike = false;
        std::uint8_t ending = 0;   // 0 none, 1 soft, 2 hard
    };
    static constexpr double historyStepSeconds = 0.01;
    /** Copies up to `max` new points, oldest first; returns how many. */
    int readHistory (HistoryPoint* dest, int max) noexcept;

    /** The detector settings now (the editor draws the thresholds). */
    dsp::DetectorSettings detectorSettings() const noexcept;
    dsp::RoomSettings roomSettings() const noexcept;
    dsp::MotionAmounts motionAmounts() const noexcept;
    dsp::BehaviorSettings behaviorSettings() const noexcept;

private:
    void updateSettings() noexcept;

    juce::AudioParameterBool* bypassParam = nullptr;
    dsp::Detectors detectors;
    dsp::Behavior behavior;
    dsp::RoomPool reverb;
    juce::SmoothedValue<float> dryGain, wetEnable;
    static constexpr int controlInterval = 32;   // samples between room updates
    int controlCountdown = 0;
    double currentSampleRate = 48000.0;

    static constexpr int historyCapacity = 1024;
    std::array<HistoryPoint, historyCapacity> historyBuffer {};
    juce::AbstractFifo historyFifo { historyCapacity };
    HistoryPoint accumulator;
    double mediumSum = 0.0;
    int stepSamples = 480, stepCount = 0;
    void resetAccumulator() noexcept;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VerberiqProcessor)
};

} // namespace vrq
