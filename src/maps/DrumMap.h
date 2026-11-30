#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <vector>

namespace gv
{
    // General MIDI drum notes used across GrooveVault.
    namespace gm
    {
        constexpr int kick = 36, rim = 37, snare = 38, clap = 39, snare2 = 40,
                      floorTom = 41, closedHat = 42, lowTom = 43, pedalHat = 44,
                      midTom = 45, openHat = 46, midTom2 = 47, highTom2 = 48,
                      crash = 49, highTom = 50, ride = 51, china = 52, rideBell = 53,
                      tambourine = 54, splash = 55, cowbell = 56, crash2 = 57, ride2 = 59;
    }

    // Maps the Roland TD-11 note numbers used by the Magenta Groove MIDI Dataset
    // (and other e-kit exports) onto plain GM, following the GMD paper's
    // reduced mapping. Notes that are already GM pass through unchanged.
    int normaliseDrumNoteToGM (int note) noexcept;

    // ------------------------------------------------------------------ lanes
    // The drums GrooveVault knows about. Every map says which note(s) each lane uses.
    enum class Lane
    {
        Kick, Snare, SnareRim, SideStick, Clap,
        HatClosed, HatHalf, HatOpen, HatPedal,
        Tom1, Tom2, Tom3, Tom4,
        Crash1, Crash2, China, Splash, Ride, RideBell,
        Cowbell, Tambourine,
        numLanes
    };

    constexpr int numLanes = (int) Lane::numLanes;

    juce::String laneName (Lane l);
    bool laneFromName (const juce::String& exactName, Lane& out);

    // Guesses a lane from a free-text drum name ("Kick In", "Snare Rimshot", "HH Tip Closed", "Floor Tom 2").
    // Returns false if nothing sensible matched.
    bool guessLaneFromText (const juce::String& text, Lane& out);

    // Internal note for each lane. GrooveVault keeps every groove in these notes (GM where GM has
    // the drum); a DrumMap turns them into another VST's notes on the way out.
    int internalNoteForLane (Lane l) noexcept;
    bool laneForInternalNote (int note, Lane& out) noexcept;

    // ------------------------------------------------------------------- maps
    struct DrumMap
    {
        juce::String name;
        juce::String origin;   // "Built-in", "Custom", or the imported file name

        // For each lane: notes that mean this drum in this map. The first one is used for output;
        // all of them are recognised when reading a clip that uses this map. Empty = not in this map.
        std::array<std::vector<int>, (size_t) numLanes> notes;

        std::vector<int>& operator[] (Lane l)             { return notes[(size_t) l]; }
        const std::vector<int>& operator[] (Lane l) const { return notes[(size_t) l]; }

        int outputNote (Lane l) const;                  // with fallbacks (half hat -> open hat...); -1 if nothing fits
        bool laneForNote (int note, Lane& out) const;   // reverse lookup for reading clips
        int numMappedLanes() const;

        // 128-entry table: internal note -> this map's note (-1 = drop).
        std::array<int, 128> buildOutputTable() const;

        juce::var toJson() const;
        static bool fromJson (const juce::var& json, DrumMap& out);

        static DrumMap generalMidi();
        static DrumMap abletonDrumRack();
    };

    // Reads a map file: .gvmap (GrooveVault JSON), .drm (Cubase drum map XML),
    // or a plain text/CSV note list ("36 Kick", "Kick=36", "36,Kick", "C1 Kick"). False + error on failure.
    bool loadDrumMapFile (const juce::File& file, DrumMap& out, juce::String& error);
    bool parseDrumMapText (const juce::String& text, const juce::String& name, DrumMap& out, juce::String& error);
    bool saveDrumMapFile (const DrumMap& map, const juce::File& file);

    juce::String noteName (int note);          // "C1 (36)", Ableton octave naming (C3 = 60)
    int parseNoteToken (const juce::String& s); // "36", "C1", "F#1", "Db2" -> note number, -1 if not a note
}
