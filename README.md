# SPECTRA | VERBERIQ

A performance-driven reverb: the playing itself moves the room. Detectors
listen to the input (level, how fast it is rising or falling over a note
and over a phrase, brightness, playing or not, strikes, endings), a
behaviour layer turns those readings into decisions (distance, bloom,
tail, strike/flow), and a reverb engine carries them out.

Part of the SPECTRA plugin family (HARMONIQ, TRANSMORPHIQ, DYNAMIQ, APEXIQ).

## Status: test prototype (v0.3.1)

The ears, the brain and one reverb engine, with the panel showing what the
ears read and the brain decides. Steps:

1. **Detectors** (v0.0.1-0.0.2): readings checked on a real vocal
   (Vocal_1_tk2): one ending per line end, one strike per entry.
2. **One reverb engine plus the behaviour layer (this build):** the
   performance moves only controls that change no delay length (wet level,
   tone into the room, early reflections, decay, tail), so nothing bends
   pitch; pre-delay moves in crossfaded 4 ms steps.
3. **An engine pool** (two or three tails, input handed between them) for
   room-size changes and "each note keeps the room it was born in".

Decided after the first vocal: Cutoff Decay defaults to Natural; short gaps
between words get a short bloom (the next word's strike shuts it). That
take was recorded through a compressor, so distance (which follows level)
barely moves on it; a raw take moves it more. An effort/brightness cue for
pre-compressed vocals is a candidate for later.

v0.1.1, after the first listen (driven beats static; Bloom amt 100 % is the
most anyone would want, so its scale stays): Vanish is squared, because past
30-40 % it sounded extreme. Old 36 % is now 60 %.

v0.1.2 relabels the When quiet switch: Farther / Closer (was Steps back /
Leans in). Same sound.

v0.1.3, after two acoustic guitars and an uncompressed vocal: Natural decay
now works per note. Before, it was a constant added to the slopes, which
stopped bloom altogether on strummed or picked parts. Vocals (Natural
decay 0) are unchanged.

v0.2.0 adds the engine pool (step 3) and **Size amt**, 0 by default: at 0 one
room runs and the sound is v0.1.3's (to -144 dBFS). Cutoff Decay acts on
every hard stop, gaps between words included, at once (user's choice).

v0.3.0 adds modes: **Signature** (the sound so far, the default, unchanged),
**Room**, **Chamber**, **Plate** and **Hall**. Size amt 100 % was judged the most
that still sounds natural, so its scale stays. Next: a Non-linear mode (its
own engine).

v0.3.1: the modes sounded like longer and shorter versions of one reverb, so
each now has its own decay shape, tone and width, and Plate has a new core (a
flutter was heard on it in v0.3.0). Signature is unchanged.

![Editor](docs/editor-v0.3.1.png)

### Architecture

    Input -> Ears (Detectors) -> Brain (Behavior) -> Mapping -> Room (Reverb)
          \------------------------------- dry (Dry switch) ----------> + -> out

Three layers that know nothing about each other's insides: the ears only
measure, the brain only decides, the engine only makes reverb. Each can be
tested and changed on its own. `source/dsp/` is plain C++ (no JUCE).

### The ears (`source/dsp/Detectors.h`)

- **Level:** RMS, two 4 ms poles (smooth enough that a low note's own
  ripple does not read as a slope).
- **Note slope** (dB/s): the difference of a 5 ms and a 25 ms average of
  the level curve, divided by 20 ms. On a straight ramp each average lags
  by its time constant, so this reads the ramp's slope with no buffer.
- **Phrase slope** (dB/s): the same with 120 / 480 ms, times **Phrase time**.
- Both slopes read a curve that never drops below threshold - 12 dB, so the
  noise floor and silence cannot produce endless falls.
- **Natural decay** (dB/s; 0 voice, about 30 guitar) turns the level into a
  **played level**, which the phrase slope and distance follow. A struck note
  counts at its peak while it fades no faster than this; a faster fall
  (damping) shows at once; after 0.8 s with no new strike its fade counts, so
  a last chord ringing out opens the room. After a softer strike the old
  level is let go at 4 dB/s, so soft notes among accents do not pump it.
- **Brightness:** energy above 2.5 kHz (12 dB/oct) over all energy, mapped
  -30..-6 dB to 0..1.
- **Playing:** the gate is **Threshold** (absolute) or **Gap depth** dB under
  the singer's recent level (loud parts in 0.3 s, lets go over 4 s),
  whichever is higher. Opens 3 dB over it, stops 3 dB under it after a
  120 ms hold (short gaps between words stay "playing").
- **Strike:** the note slope crosses **Strike** (default 80 dB/s; a 4 dB
  re-attack reads about 100, 1.5 dB of vibrato stays well under). Starting
  to play is always a strike. One attack = one strike (40 ms refractory,
  re-armed when the slope comes back down; at most one per 100 ms).
- **Endings:** **hard** when the note slope falls past **Cutoff** from a
  real level (recent peak more than 10 dB over the gate), reported as
  the level crosses the threshold (about 35 ms after a dead stop); otherwise
  **soft** when the gate closes. A fade that reaches the threshold and then
  stops is soft.

### The brain (`source/dsp/Behavior.h`)

- **Phrase level:** the singer's own recent level (follows loud parts in
  0.3 s, lets go over 4 s), seeded from the first 60 ms of the first note,
  then carried across phrases.
- **Distance:** the level against the phrase level; **Range** dB under it is
  fully far, over it fully near. Dips far under the phrase level (gaps
  between words) hold the distance where it was. **When quiet, singer moves: Farther / Closer** flips it
  (the whisper case).
- **Bloom:** the phrase slope falling opens the room (**Bloom fall** dB/s is
  fully open); a rising phrase closes it (0.4 s), a strike snaps it tight
  (50 ms). A hard fall in progress is not read as a phrase relaxing.
- **Endings:** a soft ending holds the bloom where the phrase left it. A
  hard cutoff follows **Cutoff Decay**: left (Vanish) cuts the tail in about
  60 ms, centre (Natural) leaves the tail alone, right (Bloom) opens the
  room into the silence.
- **Strike / flow:** strikes per second over 1.5 s, 3 a second = all strike.

### The room (`source/dsp/Reverb.h`)

Pre-delay (0..150 ms) -> eight early-reflection taps (7..56 ms x Size) and
four input all-passes -> an 8-line feedback delay network (37..79 ms x Size,
fast Hadamard mix, a one-pole low-pass in every loop for **Damping**, a slow
quadrature LFO on every line up to 0.4 ms for **Modulation**). Each line
loses 60 dB over **Decay**: g = 10^(-3 len / RT60). **Width** on the wet
signal (M/S). Size glides over 250 ms (the modulation hides the small pitch
change); it is a setting, not something the performance moves.

### The modes (`source/dsp/Voices.h`)

One engine, five characters. Decay is the time in the mids in every mode;
lows and highs bend around it.

| | Lows' decay | Tone | Width | Also |
|---|---|---|---|---|
| Signature | same | neutral | 1 | the v0.1.0 sound, 8 lines |
| Room | 0.75x | boxy, top rolled off | 0.75 | reflections carry the sound |
| Chamber | 0.7x | upper mids forward | 0.7 | dense at once, tight lows |
| Plate | 0.55x | bright, lean | 1.1 | no reflections, dispersion (highs first), distance leaves its pre-delay alone |
| Hall | 1.6x | warm, soft top | 1.1 | fills late (45 ms), deep slow movement |

Levels are matched with K weighting on two vocals and a guitar (average within
0.1 dB; about +/- 2 dB on any one source). Picking a mode sends new sound to a
silent room of that kind; the old one rings out. Do not retune Signature, and
add new modes at the end of the list.

### The room pool (`source/dsp/RoomPool.h`)

Four rooms. 80 ms after a strike the note is judged against the phrase level
and, if it wants a room 0.2 octaves or more from the current one, a silent
room is set to that size and the input moves over in 20 ms. The first 80 ms
of the note stay in the old room. The old room rings out untouched, at the
wet level it had (Bloom and Cutoff Decay still act on it). One room is kept
free: when all are in use the oldest fades (60 ms) and is flushed; if none is
free the note stays where it is. A held note never changes room. Up to 2x
when far, 0.5x when near, times Size amt; bigger rooms ring longer (square
root of the size) and are levelled to match. Up to about 3x the CPU of one room.

### The mapping (`source/dsp/Mapping.h`)

- **Distance** (x **Distance amt**): wet level +/- 8 dB; far is darker into
  the room (down to 3 kHz), has fewer early reflections and a shorter
  pre-delay.
- **Bloom** (x **Bloom amt**): decay up to 2.5x, wet up to +4 dB.
- **Tail:** Cutoff Decay toward Vanish cuts the wet signal and drains the
  network, so the old tail does not come back on the next phrase.
- **Mix** is the wet level at the usual distance with no bloom; **Dry** off
  for a 100 % wet aux (the detectors then hear the send).

### The panel

The scope shows the last 8 s, newest on the right: LEVEL (level, the faint
phrase level, the dashed threshold, playing shaded, blue strike ticks, amber
soft endings, red hard cutoffs), NOTE SLOPE (log scale, dashed strike and
cutoff lines), PHRASE SLOPE (+/-30 dB/s, dashed full-bloom line) and
DECISIONS. The column on the right reads the same values live.

### What to check by ear and eye

Put it on a lead vocal (and later a guitar and a string part) and watch:

- Does every syllable you hear as an attack get a blue tick, and nothing else?
- Do the line endings you hear as cut off show red, and the ones that trail
  away amber?
- Does the bloom line rise where you would want the room to open, before the
  line ends?
- Does distance move the way you would move the singer, with either setting
  of When quiet?

## Build

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSH_COPY_PLUGIN=ON
    cmake --build build
    ctest --test-dir build

On this Mac CMake lives in the app: use `/Applications/CMake.app/Contents/bin/cmake`
and `-G "Unix Makefiles"` (no Ninja).

**AAX (Pro Tools Developer).** On a Mac the build also makes an unsigned AAX
(JUCE carries the AAX SDK; `-DSH_BUILD_AAX=OFF` to skip it). Unsigned AAX
loads only in Pro Tools Developer (installer in `App Dev/AAX Builds`), not
in regular Pro Tools, until it is PACE-signed. Install it with:

    sudo cp -R "build/SpectraVerberiq_artefacts/Release/AAX/SPECTRA VERBERIQ.aaxplugin" "/Library/Application Support/Avid/Audio/Plug-Ins/"

For the universal (Apple Silicon + Intel) build the CI uses, add
`-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"`.

**Test installer.** `packaging/build_installer.sh` builds a universal Release
and `dist/SPECTRA-VERBERIQ-<version>-macOS.pkg` with the AU, VST3 and AAX.
GitHub makes one on every push to main (Actions > the run > Artifacts) and
installs it on a clean Mac as a check. It is unsigned: macOS blocks it once,
then System Settings > Privacy & Security > Open Anyway. The script's header
lists the variables for signing and notarizing.

`vrq_render in.wav out.wav [name=value ...]` runs the plugin's whole chain
offline and writes 32-bit float stereo; `distamt=0 bloomamt=0` gives the
same room standing still, for comparison.

`vrq_trace in.wav [out.csv] [name=value ...]` runs the ears and the brain on
a WAV (16/24-bit or 32-bit float, mono or stereo) and writes one CSV row per
10 ms. Settings: threshold gap strike cutoff natural phrase range lean bloom
cutdecay. `SH_SNAPSHOT=file.png` on `vrq_plugin_tests` writes a picture of
the panel.

### Checked (Linux container, x86)

41 unit tests pass (detectors, behaviour, room, processor, editor); pluginval
at strictness 8 passes on the VST3.

Identity: plugin code `Vrq1`, manufacturer `Sptr`, bundle
`com.spectra.verberiq`.
