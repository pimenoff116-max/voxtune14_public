# VoxTune 1.4 — studio vocal: pitch correction + vocal chain + LEARN (sidechain or mp3/wav file) + timing quantize

VoxTune is a JUCE audio plugin (VST3 / AU) for monophonic vocal tracks:

* **Minus from a file** — instead of routing the sidechain you can load the minus
  directly as **mp3, wav, flac, aiff or ogg** ("LOAD MINUS..." on the PITCH page
  or drag & drop the file onto the plugin window): the lead melody and the key
  are extracted from the file, TARGET switches to Learned.
* **Timing quantize (onset nudge)** — pulls the vocal's note onsets onto the
  host's beat grid (1/4, 1/8, 1/16 from the playhead's PPQ + BPM) by warping the
  short silence before each onset; the onset itself is never touched. Fixed
  latency of the stage is reported to the host (~49 ms at 48 kHz).
* **Pitch correction** — YIN detector (65 Hz … 1.2 kHz), target notes from
  **key/scale**, from **live MIDI input**, from a **MIDI file** (drag & drop
  or "LOAD MIDI"), or from **LEARN** — the plugin listens to the minus on its
  sidechain input, extracts the melody and the key automatically, and then
  pulls the vocal onto that melody.
* **Formant-preserving shifter (TD-PSOLA)** — big shifts keep the natural
  vocal timbre; a classic granular shifter is still available (FORMANT off).
* **Studio vocal chain** — high-pass, gate, de-esser, 4-band EQ, compressor,
  saturation, doubler, reverb, tempo-synced delay, output gain, look-ahead
  limiter.
* **Presets** (also exposed as host programs): Init, Natural Polish, Pop Vocal,
  Trap Tune, Rock Vocal, Ballad, Voice-over (no tuning).
* Custom dark GUI with three pages (**PITCH / TONE / FX**): tuner arc, note
  name + frequency, live piano strip with the target scale and the sung /
  targeted notes, meters (compressor GR, de-esser, output).

## Layout

```
Source/
  dsp/PitchEngine.h / .cpp   – YIN + PSOLA/granular shifter, scale quantizer, external target
  dsp/VocalChain.h / .cpp    – pre chain (HPF, gate) and post chain (de-esser … limiter)
  dsp/MelodyMap.h            – monophonic melody timeline (from MIDI notes)
  dsp/AudioToMelody.h / .cpp – LEARN: melody extraction (STFT salience + Viterbi) and key detection (used for the sidechain and for minus files)
  dsp/TimingNudge.h / .cpp    – timing quantize: fractional delay line, onset-to-grid nudging
  PluginProcessor.h / .cpp   – AudioProcessor, parameters (APVTS), presets, MIDI file loader, sidechain LEARN
  PluginEditor.h / .cpp      – custom-painted editor (3 pages)
Tests/
  engine_test.cpp            – standalone DSP tests (pitch engine, chain, melody map)
CMakeLists.txt
.github/workflows/windows.yml  – Windows VST3 build on GitHub Actions
```

## Build

Local (Windows / macOS / Linux):

```bash
git clone --depth 1 --branch 9.0.7 https://github.com/juce-framework/JUCE.git JUCE
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target VoxTune_VST3
# Windows: build\VoxTune_artefacts\Release\VST3\VoxTune.vst3
# Linux:   build/VoxTune_artefacts/Release/VST3/VoxTune.vst3
```

Without a local `JUCE/` folder CMake fetches JUCE 9.0.7 itself (needs git).
On Linux the usual JUCE dev packages are required: `libasound2-dev libxrandr-dev
libxcursor-dev libxinerama-dev libxcomposite-dev libxext-dev libxrender-dev
libxi-dev libxfixes-dev libfreetype6-dev libfontconfig1-dev`.

GitHub Actions: push the repository (project root = repo root) with
`.github/workflows/windows.yml` — the workflow builds `VoxTune.vst3` and uploads
it as an artifact.

DSP tests (no JUCE needed):

```bash
g++ -O2 -std=c++17 Tests/engine_test.cpp Source/dsp/PitchEngine.cpp Source/dsp/VocalChain.cpp Source/dsp/AudioToMelody.cpp Source/dsp/TimingNudge.cpp -o engine_test
./engine_test
```

## Using the pitch target modes

* **Scale** — classic auto-tune: vocal is quantized to key + scale (+ transpose).
* **Learned** — the melody extracted by LEARN from the sidechain input (see below).
* **MIDI Input** — route a MIDI track with the melody (or draw notes) into
  VoxTune's MIDI input. The last held note is the target; with OCTAVE MATCH on
  the target is moved to the octave the singer is actually in.
* **MIDI File** — drop a `.mid` file onto the plugin window (or LOAD MIDI);
  the melody is taken from the file, synchronized to the host playhead
  (`MIDI OFFSET` shifts it in ms). Select a track or "All tracks" — where notes
  overlap the highest pitch wins.

If no target note is active (no MIDI note held / no MIDI file note at this
time) the vocal passes through uncorrected.

## LEARN from the minus (sidechain)

1. Route the backing track (minus) to VoxTune's **sidechain input** (in most DAWs
   this is the second input pair, e.g. "Sidechain L/R" or inputs 3/4 of the plugin).
2. On the **PITCH** page press **LEARN FROM SIDECHAIN** (the button turns into
   **STOP + ANALYZE**) and play the song from the start of the section you want
   to learn. The plugin captures the sidechain while the transport is running
   (up to 3 minutes, the counter shows the captured length).
3. Press **STOP + ANALYZE** when the section is over. The plugin:
   * extracts the lead melody (STFT harmonic salience 65–1000 Hz + Viterbi note
     tracking, notes shorter than 80 ms are dropped),
   * detects the key (chroma + Krumhansl-Kessler profiles) and sets **KEY** and
     **SCALE** if the match is confident,
   * switches **TARGET** to **Learned** and shows a summary such as
     `37 notes - 48.2 s - A minor`.
4. Play from the same start position: the vocal now follows the learned melody.
   `MIDI OFFSET` shifts the learned map in ms if the timing needs a nudge.

The learned melody is stored in the plugin state (notes + capture start), so it
survives save/reload. It is not tied to a file — if you want a portable target,
use MIDI Input or MIDI File instead.

Tips: the melody extraction works best when the lead line is clearly audible in
the minus (lead synth, piano, guitar, a cappella stem). For dense mixes use the
MIDI path or the vocal-melody stem.

## Minus from a file (mp3 / wav / flac / aiff / ogg)

Press **LOAD MINUS...** on the PITCH page (or drop an audio file onto the plugin
window). VoxTune decodes the file (mono mixdown), runs the same analysis as LEARN
— melody extraction and key detection — and then:

* switches **TARGET** to **Learned** and shows e.g.
  `Minus: song - 210 notes - 214.5 s - A minor`;
* sets **KEY** / **SCALE** if the key match is confident;
* stores the learned notes + the file name in the plugin state (the melody is
  restored on reload without re-reading the file; press LOAD MINUS... again to
  re-analyse).

The file timeline starts at 0:00, so the learned melody is aligned with the
host timeline from the song start (like the MIDI-file target). If the song
region starts later in the DAW timeline, either start it at 0:00 or nudge with
**MIDI OFFSET**. Files longer than 15 minutes are analysed up to 15 minutes.

The file is used for analysis only — playback stays in the DAW (the plugin is an
insert effect). For dense mixes the MIDI path stays the most accurate; the audio
path works best when the lead line is clearly audible in the minus.

## Timing quantize

Enable **TIMING** on the PITCH page. The stage works from the host transport:

* **TIMING GRID** — 1/4, 1/8, 1/16 (beats per step 1.0 / 0.5 / 0.25) from the
  playhead's PPQ position, so it follows the song's own bar phase and tempo.
* **TIMING** knob — strength 0–100 %: how much of the error to the nearest grid
  line is corrected.
* **TIMING RANGE** — maximum shift in ms (5–35 ms).

How it works: when a voiced sound starts after at least 18 ms of quiet (a note
onset), the module looks at the nearest grid line and changes the delay of a
ring buffer so that this onset is played on the grid. The delay change is done
by reading the *gap before the onset* slightly faster or slower (up to 5x in
silence, only 1.05x if the gap contains audible sound, 120 ms max), with a 3 ms
guard so the onset and the note itself are never time-warped. Every onset is
planned in absolute terms, so successive notes do not drift. Only onsets after
a pause are shifted — legato transitions are left alone.

Because the stage is a look-ahead delay line, turning TIMING on or off does not
change the reported latency (≈ 49 ms at 48 kHz is always included in the plugin
latency). Without a transport (PPQ) or when stopped, the stage passes audio
through unchanged. Presets do not touch the timing settings.

## Parameters (main)

| Page | ID | Range | Default |
|------|----|-------|---------|
| Pitch | `target` | Scale / MIDI Input / MIDI File / Learned | Scale |
| Timing | `timOn` | on / off | off |
| Timing | `timGrid` | 1/4 / 1/8 / 1/16 | 1/8 |
| Timing | `timStrength` | 0 … 100 % | 75 |
| Timing | `timMax` | 5 … 35 ms | 30 |
| Pitch | `key`, `scale` | 12 keys, 13 scales | C, Major |
| Pitch | `retune` | 0 … 400 ms | 25 |
| Pitch | `amount` | 0 … 100 % | 100 |
| Pitch | `tolerance` | 0 … 50 ct | 0 |
| Pitch | `mix` | 0 … 100 % | 100 |
| Pitch | `transpose` | -12 … +12 st | 0 |
| Pitch | `formant` | on/off | on |
| Pitch | `octave` | on/off | on |
| Pitch | `midiTrack`, `midiOffset` | track choice, -500 … +500 ms | All, 0 |
| Tone | `hpf` | 20 … 300 Hz | 80 |
| Tone | `gate` | -80 … -20 dB (Off at -80) | Off |
| Tone | `deess` | 0 … 100 % | 0 |
| Tone | `eqLow`, `eqMud`, `eqPres`, `eqAir` | -12 … +12 dB | 0 |
| Tone | `compThresh` | -40 … 0 dB | -18 |
| Tone | `compRatio` | 1 … 10 :1 (Off at 1) | Off |
| Tone | `compAttack`, `compRelease`, `compMakeup` | 0.5…50 ms, 20…500 ms, 0…18 dB | 10, 100, 0 |
| Tone | `sat` | 0 … 100 % | 0 |
| FX | `double` | 0 … 100 % | 0 |
| FX | `revMix`, `revDecay`, `revPre`, `revTone` | %, %, 0…100 ms, % | 0, 50, 20, 50 |
| FX | `dlyMix`, `dlyTime`, `dlyFb` | %, 1/16 … 1/2 (tempo-synced), % | 0, 1/8, 30 |
| FX | `gain` | -12 … +12 dB | 0 |
| — | `bypass` | on/off | off |

Latency: pitch engine ≈ 33 ms @ 48 kHz + limiter look-ahead (≈ 1.5 ms), reported to the host.
