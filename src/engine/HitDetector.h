#pragma once

#include "Spectrogram.h"
#include <array>
#include <functional>

namespace ht
{
    // Finds the user's drum samples inside a loop.
    //
    // Each one-shot becomes a fingerprint: how its energy is spread over 40 frequency bands
    // across its first ~140 ms. The loop is then explained as a sum of those fingerprints
    // placed at the moments where something new starts (non-negative matrix factor
    // deconvolution with the fingerprints held fixed). Because the fit is a sum, a kick under
    // a hat or a snare on top of a ringing crash is split into its parts instead of being
    // read as one blended sound. Each fingerprint's weight at a hit tells us how loud that
    // sound was there, which is where velocity comes from.
    //
    // analyse() does the heavy fit once. pick() applies sensitivity and velocity settings to
    // that result and is cheap enough to re-run while a knob is turned.
    class HitDetector
    {
    public:
        static constexpr int maxTemplateFrames = 344;  // fingerprints follow the sound's decay, up to ~2 s
        static constexpr int minTemplateFrames = 12;

        struct Sample
        {
            juce::String name;
            std::vector<float> mono;   // at analysisRate
            int drum   = 0;            // caller's drum id (a gv::Lane)
            int group  = -1;           // drums in one group can't sound together (closed/open hat): the stronger wins
            int velLo  = 1;
            int velHi  = 127;
        };

        struct Fingerprint
        {
            std::vector<float> w;         // frames * numBands
            int   frames = 0;
            float energy = 0.0f;          // sum of w
            float attackEnergy = 0.0f;    // sum of the first 4 frames
            float levelDb = -100.0f;      // the one-shot's own peak level
            int   startOffsetSamples = 0; // template frame 0 -> where the sound actually starts
            bool  valid = false;
        };

        static Fingerprint makeFingerprint (const std::vector<float>& mono);

        struct Options
        {
            bool otherInstruments = false;   // loop has bass/keys/vocals: add free components to soak them up
            int  iterations = 40;
            bool decayVariants = true;        // also try each sample ringing shorter / longer
        };

        // One place where something started, with how much of each drum the fit put there.
        struct Candidate
        {
            int    frame = 0;
            float  flux  = 0.0f;
            double seconds = 0.0;

            struct PerDrum
            {
                int   drum = -1;
                int   sample = -1;        // best-fitting sample of this drum
                float db = -200.0f;       // loudness in dB (same scale as the samples' own levels)
                float share = 0.0f;       // fraction of the sound at this moment the drum explains
                float coverage = 0.0f;    // how much of what the fingerprint predicts is really there
                float novelty = 0.0f;     // how much the drum's own frequencies jumped here (0 = was already ringing)
                double seconds = 0.0;     // exact start, from the chosen sample's onset
                double weight = 0.0;      // fitted energy
            };
            std::vector<PerDrum> drums;   // only drums with any weight
        };

        struct Analysis
        {
            std::vector<Candidate> candidates;
            std::vector<float> flux;          // onset strength per frame (for tempo)
            double durationSeconds = 0.0;
            std::vector<int> sampleDrum;      // drum of each sample index
            std::vector<std::pair<int,int>> sampleRange;   // velLo, velHi
            std::vector<juce::String> sampleName;
            bool valid = false;
        };

        // Heavy step. Samples whose fingerprint fails (silent files) are ignored.
        // shouldStop (optional) is polled between iterations.
        static Analysis analyse (const std::vector<float>& loopMono, const std::vector<Sample>& samples,
                                 const Options& opt, const std::function<bool()>& shouldStop = {});

        struct PickSettings
        {
            float sensitivity = 0.5f;                 // 0 = only clear hits, 1 = ghost notes and quiet bleed too
            std::array<float, 64> drumSensitivity;    // per drum offset (-0.5 .. +0.5), indexed by drum id
            std::vector<float> sampleSensitivity;     // per sample offset (-0.5 .. +0.5), indexed like the samples
            float dynamicsDb = 30.0f;                 // this many dB below a sample's loudest hit = bottom of its range

            PickSettings() { drumSensitivity.fill (0.0f); }
        };

        struct Hit
        {
            double seconds = 0.0;
            int    drum = 0;
            int    sample = 0;
            int    velocity = 100;
            float  db = 0.0f;
            float  confidence = 0.0f;   // 0..1
            bool   manual = false;      // added or changed by hand
        };

        static std::vector<Hit> pick (const Analysis& a, const PickSettings& s);

        // ---- building a kit from the loop itself
        // Cuts the loop at every hit, groups hits that sound alike, drops groups that are just two
        // other sounds played together, and returns the cleanest example of each group, with a
        // guess at what drum it is. For when you don't have the one-shots.
        enum class Kind { Kick, Snare, HatClosed, HatOpen, Tom, Cymbal, Other };
        struct FoundSound
        {
            std::vector<float> mono;   // analysisRate
            Kind kind = Kind::Other;
            int count = 0;             // how many hits sounded like this
            float pitchHz = 0.0f;      // strongest low band (orders toms)
            bool  primary = false;     // the cleanest sound of its kind (others may have a second drum in them)
            int   bandwidth = 0;       // bands within 30 dB of its loudest band
            std::vector<double> examples;   // where each hit of this sound starts (s), the cleanest first
        };
        static std::vector<FoundSound> findSounds (const std::vector<float>& loopMono, int maxSounds = 10);
        static juce::String kindName (Kind k);

        // Cuts out the one hit that starts near `seconds` (until the next hit, tail rebuilt if
        // it was cut off). Returns empty if there's no hit there. startOut: where it starts (s).
        static std::vector<float> cutSoundAt (const std::vector<float>& loopMono, double seconds, double* startOut = nullptr);
        // Where hits start in the loop (seconds), for picking sounds off the waveform.
        static std::vector<double> onsets (const std::vector<float>& loopMono);
    };
}
