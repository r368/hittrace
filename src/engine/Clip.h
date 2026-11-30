#pragma once

#include "HitDetector.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace ht
{
    // Turns detected hits into a MIDI clip: tempo, where beat 1 is, optional quantise.
    struct ClipSettings
    {
        double bpm = 0.0;              // 0 = detect from the audio
        double tempoHint = 0.0;        // the DAW's tempo, used when the loop is a whole number of bars at it
        int    grid = 4;               // steps per beat: 0 = off, 2 = 8ths, 3 = 8th triplets, 4 = 16ths, 6 = 16th triplets, 8 = 32nds
        float  strength = 1.0f;        // 0..1 how far hits move towards the grid
        bool   startAtFirstHit = false; // skip a short silence at the start of the file (MIDI then no longer starts with the audio clip)
        double startBeatOffset = 0.0;  // captured audio: where in the bar the capture began (beats)
    };

    struct ClipNote
    {
        double beat = 0.0;
        int    drum = 0;
        int    sample = 0;
        int    velocity = 100;
        double seconds = 0.0;
        float  confidence = 1.0f;
        bool   manual = false;
    };

    struct Clip
    {
        std::vector<ClipNote> notes;
        double bpm = 120.0;
        bool   bpmDetected = false;
        double startSeconds = 0.0;   // where beat 0 is in the audio
        double beatOffset = 0.0;     // beat of the audio's start inside the first bar (captured audio)
        int    bars = 1;

        double secondsToBeat (double sec) const { return beatOffset + (sec - startSeconds) * bpm / 60.0; }
        double beatToSeconds (double beat) const { return startSeconds + (beat - beatOffset) * 60.0 / bpm; }

        // noteForDrum: drum id -> output note (-1 drops it).
        juce::MidiFile toMidiFile (const std::function<int (int)>& noteForDrum, int channel = 10) const;
    };

    Clip makeClip (const std::vector<HitDetector::Hit>& hits, const std::vector<float>& flux, double durationSeconds,
                   const ClipSettings& s);

    double estimateTempo (const std::vector<float>& onsetStrength, double framesPerSecond, double durationSeconds,
                          double tempoHint = 0.0);
}
