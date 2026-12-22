#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace vrq
{

/** Parameter IDs are permanent once a build is out: saved sessions and
    automation refer to them. Add new ones; never rename or reuse. */
namespace ids
{
    // Ears (detectors)
    inline constexpr auto threshold    = "act_thr";     // playing vs not playing, dBFS RMS
    inline constexpr auto strike       = "strike";      // dB/s rise that counts as a strike
    inline constexpr auto cutoffSens   = "cut_sens";    // dB/s fall that counts as a hard cutoff
    inline constexpr auto naturalDecay = "nat_decay";   // dB/s a note fades on its own
    inline constexpr auto phraseTime   = "phrase";      // stretches the phrase slope, x
    inline constexpr auto gapDepth     = "gap_depth";   // dB under the singer's level that counts as not playing

    // Brain (behaviour)
    inline constexpr auto range        = "range";       // dB from the phrase level to full near / far
    inline constexpr auto direction    = "direction";   // quiet steps back / leans in
    inline constexpr auto bloomSlope   = "bloom_fall";  // phrase fall, dB/s, for full bloom
    inline constexpr auto cutoffDecay  = "cut_decay";   // -100 vanish .. +100 bloom, %

    // Room (the reverb engine)
    inline constexpr auto mode         = "mode";        // dsp/Voices.h, in order
    inline constexpr auto size         = "size";        // x, 0.5..2
    inline constexpr auto decay        = "decay";       // s, RT60
    inline constexpr auto damping      = "damping";     // %
    inline constexpr auto preDelay     = "predelay";    // ms
    inline constexpr auto modulation   = "mod";         // %
    inline constexpr auto width        = "width";       // %
    inline constexpr auto mix          = "mix";         // wet level, dB
    inline constexpr auto dryOn        = "dry_on";      // off for a 100 % wet aux

    // How much the performance moves the room
    inline constexpr auto distanceAmount = "dist_amt";  // %
    inline constexpr auto sizeAmount     = "size_amt";  // %, 0 = the room size stays put
    inline constexpr auto bloomAmount    = "bloom_amt"; // %

    inline constexpr auto bypass       = "bypass";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace vrq
