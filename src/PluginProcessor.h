#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "engine/HitDetector.h"
#include "engine/Clip.h"
#include "maps/DrumMap.h"
#include <atomic>
#include <memory>
#include <limits>

namespace ht
{
    constexpr int laneNone   = -1;   // loaded, not on the kit yet
    constexpr int laneIgnore = -2;   // "not a drum": helps the fit, makes no MIDI

    int exclusiveGroupForLane (int lane);       // hats / snare articulations / ride + bell
    juce::String laneLabel (int lane);

    struct KitSample
    {
        juce::String name;
        juce::File file;
        juce::AudioBuffer<float> audio;          // as loaded (for audition)
        double sampleRate = 44100.0;
        std::vector<float> mono;                 // analysis rate
        juce::AudioBuffer<float> atHostRate;     // for previews
        int lane = laneNone;
        int velLo = 1, velHi = 127;
        float peak = 0.0f;
        float sensitivity = 0.0f;                // this sample's own offset on top of the drum's (-0.5..0.5)
        // cut from the loop: the other hits that sounded the same (seconds), and which one this is
        std::vector<double> examples;
        int exampleIndex = 0;
    };

    struct LoopAudio
    {
        juce::String name;
        juce::File file;                         // empty when captured from the track
        juce::AudioBuffer<float> audio;
        double sampleRate = 44100.0;
        std::vector<float> mono;
        bool captured = false;
        double captureBpm = 0.0;
        double capturePpq = 0.0;
        int beatsPerBar = 4;
        double seconds() const { return audio.getNumSamples() / sampleRate; }
    };

    struct Settings
    {
        float sensitivity = 0.5f;
        std::array<float, gv::numLanes> laneSensitivity {};
        float dynamicsDb = 30.0f;
        bool  otherInstruments = false;
        int   grid = 4;                 // ClipSettings::grid
        float strength = 1.0f;
        int   tempoMode = 0;            // 0 the loop's own tempo (warped clip), 1 the DAW's tempo (unwarped clip), 2 typed
        double manualBpm = 120.0;
        bool  startAtFirstHit = false;  // off: MIDI starts where the audio file starts, so the two line up
        int   mapIndex = 0;
        int   previewSource = 2;        // 0 original, 1 detected, 2 both
    };

    // A change made by hand on the timeline. Kept apart from the detection, so changing
    // Sensitivity or the kit keeps your fixes.
    struct HitEdit
    {
        enum Type { Remove, Add, Velocity };
        Type type = Remove;
        double seconds = 0.0;    // in the audio
        int lane = 0;
        int velocity = 100;
        int group = 0;           // edits made by one action undo together
    };
}

class HitTraceProcessor final : public juce::AudioProcessor,
                                public juce::ChangeBroadcaster,
                                private juce::AsyncUpdater,
                                private juce::Timer
{
public:
    HitTraceProcessor();
    ~HitTraceProcessor() override;

    // ---- AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "HitTrace"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // "Never silent": stops hosts putting HitTrace to sleep when the track is quiet, which
    // would also silence Play and the sample play buttons.
    double getTailLengthSeconds() const override { return std::numeric_limits<double>::infinity(); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- kit
    const std::vector<std::unique_ptr<ht::KitSample>>& getSamples() const { return samples; }
    juce::String addSampleFile (const juce::File& f, int lane = ht::laneNone, bool guessLane = true, bool splitRanges = true);   // error text or empty
    void setSampleSensitivity (int index, float offset);
    // Sounds cut from the loop: use another hit of the same sound as the sample (step -1/+1).
    juce::String stepExample (int index, int step);
    // Hear a sample: alone (as cut), or in the loop where it was heard (with what's around it).
    void auditionInLoop (int index);
    // Say what the sound at this point of the loop is: it's cut out and added to that drum.
    juce::String pickSoundAt (double seconds, int lane);
    std::vector<double> onsetTimes() const { return onsetCache; }
    void playLoopAt (double seconds, double length = 2.0);
    // Longer listen to a sound on its own: it plays twice with a short gap.
    void auditionLong (int index);
    void hearAloneAt (double seconds);
    void removeSample (int index);
    void setSampleLane (int index, int lane);
    void setSampleRange (int index, int lo, int hi);
    void clearKit();
    std::vector<int> samplesOnLane (int lane) const;
    bool saveKit (const juce::File& f) const;
    juce::String loadKit (const juce::File& f);

    // ---- loop
    const ht::LoopAudio* getLoop() const { return loop.get(); }
    juce::String loadLoopFile (const juce::File& f);
    void clearLoop();
    void startCapture();
    void stopCapture();
    bool isCapturing() const { return capturing.load(); }
    double capturedSeconds() const;
    bool isWaitingForPlay() const { return capturing.load() && captureLength.load() == 0; }

    // ---- settings / results
    const ht::Settings& getSettings() const { return settings; }
    void setSettings (const ht::Settings& s);          // re-picks, or re-analyses when needed
    bool isAnalysing() const { return analysing.load(); }

    const std::vector<ht::HitDetector::Hit>& getHits() const { return hits; }
    const ht::Clip& getClip() const { return clip; }
    bool hasResult() const { return analysis.valid && loop != nullptr; }
    juce::String getStatus() const { return status; }
    double hostBpm() const { return lastHostBpm.load(); }
    int hitsOnLane (int lane) const;

    // ---- fixing hits by hand
    void removeHit (double seconds, int lane);
    void addHit (double seconds, int lane, int velocity);
    void setHitVelocity (double seconds, int lane, int velocity);
    void moveHitToLane (double seconds, int lane, int newLane, int velocity);
    bool canUndo() const { return ! edits.empty(); }
    void undoEdit();
    void clearEdits();
    int  numEdits() const { return (int) edits.size(); }

    // ---- building the kit from the loop
    juce::String findSoundsInLoop();     // summary text

    // ---- output
    const std::vector<gv::DrumMap>& getMaps() const { return maps; }
    // The hits played with your samples, lined up like the MIDI: one mix, or one file per drum.
    juce::StringArray renderAudioToTemp (bool stems) const;   // file paths
    juce::File lastFolder;               // where the last file came from (file dialogs start there)
    juce::String importMap (const juce::File& f);
    int outputNoteFor (int lane) const;
    juce::File writeMidiToTemp() const;
    bool writeMidi (const juce::File& f) const;
    juce::String midiName() const;

    // ---- preview
    void setPreviewPlaying (bool shouldPlay);
    bool isPreviewPlaying() const { return previewPlaying.load(); }
    double previewSeconds() const;        // position in the loop (seconds)
    void audition (int sampleIndex, float gain = 0.8f);
    void playBuffer (std::shared_ptr<juce::AudioBuffer<float>> b, float gain);
    void auditionLane (int lane, float gain = 0.8f);   // plays the sample whose range holds this loudness
    void seekPreview (double seconds);      // moves the playhead; Play starts from there
    double cueSeconds() const { return cue; }
    // How long since the host last ran the audio (ms). Large while sound is wanted = the host
    // isn't processing this plugin, so nothing can be heard.
    juce::uint32 msSinceAudio() const { return juce::Time::getMillisecondCounter() - lastProcessMs.load(); }
    bool soundWanted() const { return previewPlaying.load() || juce::Time::getMillisecondCounter() - lastAuditionMs < 1500; }

    // ---- section: only this part of the loop becomes MIDI (end 0 = the whole loop)
    void setSection (double startSeconds, double endSeconds);
    double sectionStart() const { return secStart; }
    double sectionEnd() const { return secEnd > secStart ? secEnd : (loop != nullptr ? loop->mono.size() / ht::analysisRate : 0.0); }
    bool hasSection() const { return secEnd > secStart; }

    juce::AudioFormatManager& getFormats() { return formats; }

private:
    class Worker;
    friend class Worker;

    void handleAsyncUpdate() override;
    void timerCallback() override;          // sends the analysis once changes settle
    void requestAnalysis();
    void repick();
    void rebuildPreview();
    void resampleForHost (ht::KitSample& s) const;
    bool readAudio (const juce::File& f, double maxSeconds, juce::AudioBuffer<float>& out, double& sr, juce::String& err);
    juce::ValueTree kitTree() const;
    void restoreKit (const juce::ValueTree& kit);

    void applyEdits();
    void pushEdit (ht::HitEdit e, bool newGroup = true);

    std::vector<ht::HitEdit> edits;
    int editGroup = 0;
    double secStart = 0.0, secEnd = 0.0;
    double cue = 0.0;                       // where Play starts (seconds in the loop)
    std::vector<double> onsetCache;
    juce::File foundFolder() const;
    bool writeWav (const juce::File& f, const std::vector<float>& mono) const;
    bool reloadSampleAudio (ht::KitSample& s, const juce::File& f);
    std::atomic<juce::uint32> lastProcessMs { 0 };
    juce::uint32 lastAuditionMs = 0;

    juce::AudioFormatManager formats;
    std::vector<std::unique_ptr<ht::KitSample>> samples;
    std::unique_ptr<ht::LoopAudio> loop;
    ht::Settings settings;
    std::vector<gv::DrumMap> maps;

    // results (message thread)
    ht::HitDetector::Analysis analysis;
    std::vector<ht::HitDetector::Hit> hits;
    ht::Clip clip;
    juce::String status { "Load your drum samples, put them on the kit, then drop in a loop." };

    // analysis worker
    std::unique_ptr<Worker> worker;
    std::atomic<bool> analysing { false };
    juce::CriticalSection resultLock;
    std::unique_ptr<ht::HitDetector::Analysis> pendingResult;
    int pendingResultId = 0;
    int requestId = 0;

    // audio thread
    double hostRate = 44100.0;
    std::atomic<double> lastHostBpm { 0.0 };
    std::atomic<bool> capturing { false }, previewPlaying { false };
    juce::AudioBuffer<float> captureBuffer;
    std::atomic<int> captureLength { 0 };
    std::atomic<double> capturePpq { 0.0 }, captureBpmAtStart { 0.0 };
    std::atomic<int> captureBeatsPerBar { 4 };
    bool hostWasPlaying = false;
    std::atomic<bool> captureDone { false }, rateChanged { false };
    std::unique_ptr<juce::AudioBuffer<float>> loopAtHost;   // message thread cache
    double previewBeatOffset = 0.0;

    juce::SpinLock previewLock;
    std::shared_ptr<juce::AudioBuffer<float>> previewBuffer;   // swapped under previewLock
    int previewPos = 0;
    std::atomic<int> previewPosPublic { 0 };

    juce::SpinLock auditionLock;
    std::shared_ptr<juce::AudioBuffer<float>> auditionBuffer;
    int auditionPos = 0;
    float auditionGain = 0.8f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HitTraceProcessor)
};
