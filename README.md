# HitTrace (Red Media)

Drum audio to MIDI, using **your own samples**. You load the one-shots that are in a loop
(kick, snare, hats...), place each one on a drum kit graphic, and HitTrace finds those
exact sounds in the loop, even when they overlap, and writes the hits as MIDI with
velocities taken from how loud each hit was.

![HitTrace](screenshots/hittrace.png)

VST3 + Standalone, Windows (built by GitHub Actions). Made for Ableton Live.

## Use it

1. **Samples.** Click *Add samples* (or drop files on the left panel). HitTrace guesses the
   drum from the file name; drag a sample onto a drum on the kit to set or change it.
   Hi-hat, snare and ride ask which sound it is (closed / half / open / pedal, head / rimshot
   / side stick, bow / bell).
2. **Two or more samples on one drum.** Click the drum. Each sample gets a **velocity range**
   (HitTrace splits 1-127 between them, quietest sample lowest; drag to change). Hits that sound
   like the soft snare get velocities in its range, hits like the hard snare in its range.
3. **The loop.** Drop a drum loop or stem on the timeline (or drag a clip in from Ableton), or
   put HitTrace on the drum track, press **Capture from track** and play. Captured audio lines
   up with your bars.
4. **Tune it.** *Sensitivity* sets how quiet a hit can be and still count (each drum also has its
   own sensitivity on the right). *Dynamics* sets how many dB below a sample's loudest hit is the
   bottom of its velocity range. *Quantise* + *Strength* snap hits to the grid (or turn it off).
   *Tempo*: **From the loop** when the audio clip in Ableton is warped, **Ableton's tempo** when it
   isn't, or type it (½ and ×2 fix double/half-time guesses).
5. **Check and fix it.** *Play* or Space (while Ableton is stopped) plays the original, your samples
   at the detected hits, or both; click the waveform to jump. Pale hits are ones HitTrace is less
   sure of. On the timeline: double-click adds or removes a hit (snapped to the grid), drag a hit up
   or down for velocity (arrow keys too), right-click to move it to another drum. Ctrl+Z undoes.
   Fixes are kept when you change Sensitivity and are saved with the project.
6. **Out.** Drag **DRAG MIDI** onto a MIDI track, or *Save MIDI*. *MIDI for* picks the note map
   (General MIDI, Ableton Drum Rack, or import a map: GrooveVault `.gvmap`, Cubase `.drm`, or a
   text list like `36 Kick`). **DRAG AUDIO** gives your samples played at those hits, as one mix
   or one file per drum (click it to choose), lined up with the MIDI.

**Only part of the loop.** Drag across the waveform to pick a section: only that part becomes
MIDI (and plays, and drags out as audio). Double-click the waveform for the whole loop again.
A clip dragged in from Ableton brings its whole audio file, so either pick the section here or
consolidate the clip first (Ctrl+J) and drag that.

**Hearing it.** Play and the sample play buttons sound through the track HitTrace is on. If
Ableton isn't running the plugin (frozen or switched-off track, monitoring off), the status line
says so. While Play is on, HitTrace replaces what's coming in on the track.

**Lining up in Ableton.** The MIDI starts where the audio file starts (unless you turn on *Beat 1 at
first hit*), so drop it at the same bar as the audio clip. Captured audio tells you the bar.

**No one-shots?** Load the loop and press **Find sounds in loop**. HitTrace cuts each different
drum sound out of the recording (the cleanest example it can find, with the tail rebuilt when the
next hit cut it off), guesses which drum it is, puts it on the kit and saves the WAVs in
*Documents/HitTrace/Found sounds*. Check the guesses (drag to fix), then tune as usual.

Sounds in the loop that aren't drums (a bass note, a vocal) can be loaded and dropped on
**Not a drum (ignore)**: they help the fit and never become MIDI. For full mixes, turn on
**Loop has other instruments**. *Save kit* / *Load kit* keep a sample set for next time.

### Checking sounds by ear

- **Zoom:** Ctrl + mouse wheel over the waveform (or the - / + / Fit buttons). The plain wheel scrolls.
- **Pick a sound off the waveform:** click a sound to light it up, right-click it for *Hear it alone*, *Hear it in the loop*, or *This sound is a... (drum)*. That cuts it out and adds it as a sample on that drum.
- **Each sample on a drum** has ▶ (hear it alone, twice), *In loop* (hear it where it was played), ‹ n/N › (use another hit of the same sound from the loop as the sample, to find the cleanest one), a **Match** slider (stricter = fewer hits, looser = more) and **Check N**, which steps through every hit that sample got so you can keep it, remove it, or move it to the right drum.

## How it works

`src/engine/HitDetector.cpp`

- Every sound is turned into a 40-band log-frequency spectrogram (5.8 ms frames).
- Each one-shot becomes a **fingerprint**: its spectrum over time, as long as it rings (up to 2 s),
  plus a shorter and a longer copy (drums often ring differently in a loop).
- Candidate moments are found where something new starts (spectral flux).
- The loop is explained as a **sum of fingerprints** placed at those moments (non-negative matrix
  factor deconvolution with fixed fingerprints, KL divergence). Because it's a sum, overlapping hits
  are split apart: kick + hat, snare over a ringing crash.
- Each drum at each moment is scored by how much of the sound it owns there, whether what it
  predicts is really there once the other drums take their share, and whether it's new or just an
  earlier hit still ringing. *Sensitivity* moves those thresholds; that step re-runs instantly.
- Velocity: each hit's fitted loudness, relative to that sample's loudest hit, mapped into the
  sample's velocity range across *Dynamics* dB.
- Tempo, bars and quantise come from the earlier GrooveVault audio-to-MIDI work (`src/engine/Clip.cpp`).

## Accuracy (engine tests)

`tests/TestMain.cpp` renders 2-bar grooves (kick, snare, ghost notes, closed/open hat, toms,
crash, human timing, random velocities) from synthetic one-shots and scores the result
(F1, 30 ms window). Latest run:

| Case | Kick | Snare | Closed hat | Open hat | Tom | Crash |
|---|---|---|---|---|---|---|
| Same samples as the loop | 0.99 | 0.98 | 0.91 | 0.86 | 0.93 | 1.00 |
| Similar, not identical samples | 0.99 | 0.93 | 0.83 | 0.92 | 0.94 | 1.00 |
| Loop with bass + pad (other instruments on) | 0.95 | 0.88 | 0.87 | 0.48 | 0.64 | 1.00 |

With **no one-shots** (kit built by *Find sounds in loop* from 4-bar loops): kick 0.99, snare 0.98,
closed hat 0.78; toms come out as toms (told apart from the kick by pitch) in 6 of 6 loops.
Low floor tom (70-90 Hz) next to the kick, with one-shots: tom 0.82, kick 0.94.

Also checked: soft vs hard snare picked right 101/101, every velocity inside its range, timing
within 6 ms, 44.1/48 kHz mixing, silence, MIDI file output. About 0.25 s per 2-bar loop.

Known weak spots: hats hidden under a ringing crash or a loud snare can be missed; drums in the loop
that have no sample (e.g. toms you didn't load) may come out as the nearest-sounding drum you did load.
Use *Not a drum* or lower that drum's sensitivity.

## Build

Windows: run `build_windows.bat` (Visual Studio 2022+ with C++ and CMake), or let GitHub Actions
build it: Actions tab > latest run > artifact **HitTrace-Windows**.

Linux/macOS: `cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build`.
Tests: `build/HitTraceTests_artefacts/Release/HitTraceTests`.
