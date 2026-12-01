#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <map>

using namespace ht;

namespace
{
    constexpr double maxOneShotSeconds = 4.0;
    constexpr double maxLoopSeconds    = 180.0;
    constexpr int    ignoreDrumId      = 63;   // drum id handed to the detector for "not a drum" samples
}

int ht::exclusiveGroupForLane (int lane)
{
    using L = gv::Lane;
    switch ((L) lane)
    {
        case L::HatClosed: case L::HatHalf: case L::HatOpen: case L::HatPedal: return 1;
        case L::Snare: case L::SnareRim: case L::SideStick:                    return 2;
        case L::Ride: case L::RideBell:                                       return 3;
        default: break;
    }
    return -1;
}

juce::String ht::laneLabel (int lane)
{
    if (lane == laneIgnore) return "Ignore";
    if (lane == laneNone)   return "Not on kit";
    return gv::laneName ((gv::Lane) lane);
}

// ============================================================================ worker
class HitTraceProcessor::Worker final : public juce::Thread
{
public:
    explicit Worker (HitTraceProcessor& p) : juce::Thread ("HitTrace analysis"), owner (p) { startThread(); }
    ~Worker() override { stopThread (4000); }

    struct Job
    {
        std::vector<float> loopMono;
        std::vector<HitDetector::Sample> samples;
        HitDetector::Options options;
        int id = 0;
    };

    void submit (Job j)
    {
        {
            const juce::ScopedLock sl (lock);
            next = std::make_unique<Job> (std::move (j));
            latestId = next->id;
        }
        notify();
    }

    void run() override
    {
        while (! threadShouldExit())
        {
            std::unique_ptr<Job> job;
            {
                const juce::ScopedLock sl (lock);
                job = std::move (next);
            }
            if (job == nullptr) { wait (-1); continue; }

            const int id = job->id;
            auto res = HitDetector::analyse (job->loopMono, job->samples, job->options, [this, id]
            {
                return threadShouldExit() || latestId.load() != id;
            });
            if (threadShouldExit() || latestId.load() != id)
                continue;

            {
                const juce::ScopedLock sl (owner.resultLock);
                owner.pendingResult = std::make_unique<HitDetector::Analysis> (std::move (res));
                owner.pendingResultId = id;
            }
            owner.triggerAsyncUpdate();
        }
    }

private:
    HitTraceProcessor& owner;
    juce::CriticalSection lock;
    std::unique_ptr<Job> next;
    std::atomic<int> latestId { 0 };
};

// ============================================================================ processor
HitTraceProcessor::HitTraceProcessor()
    : juce::AudioProcessor (BusesProperties()
                              .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    formats.registerBasicFormats();
    maps.push_back (gv::DrumMap::generalMidi());
    maps.push_back (gv::DrumMap::abletonDrumRack());
    worker = std::make_unique<Worker> (*this);
}

HitTraceProcessor::~HitTraceProcessor()
{
    stopTimer();
    cancelPendingUpdate();
    worker.reset();
}

bool HitTraceProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void HitTraceProcessor::prepareToPlay (double sr, int)
{
    const bool changed = std::abs (sr - hostRate) > 0.5;
    hostRate = sr;
    if (captureBuffer.getNumSamples() < (int) (sr * maxLoopSeconds))
        captureBuffer.setSize (2, (int) (sr * maxLoopSeconds), false, true, true);
    if (changed)
    {
        rateChanged = true;
        triggerAsyncUpdate();
    }
}

void HitTraceProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    lastProcessMs = juce::Time::getMillisecondCounter();
    const int n = buffer.getNumSamples();
    const int chans = buffer.getNumChannels();

    bool playing = false;
    double ppq = 0.0, bpm = 0.0;
    int bpb = 4;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying();
            if (auto b = pos->getBpm()) bpm = *b;
            if (auto p = pos->getPpqPosition()) ppq = *p;
            if (auto ts = pos->getTimeSignature()) bpb = juce::jmax (1, ts->numerator);
        }
    if (bpm > 0.0) lastHostBpm = bpm;
    const bool standalone = wrapperType == wrapperType_Standalone;

    // ---- capture what's playing on this track
    if (capturing.load())
    {
        const bool record = playing || standalone;
        int len = captureLength.load();
        if (record)
        {
            if (len == 0)
            {
                capturePpq = ppq;
                captureBpmAtStart = bpm;
                captureBeatsPerBar = bpb;
            }
            const int room = captureBuffer.getNumSamples() - len;
            const int take = juce::jmin (room, n);
            for (int c = 0; c < 2; ++c)
                captureBuffer.copyFrom (c, len, buffer, juce::jmin (c, chans - 1), 0, take);
            len += take;
            captureLength = len;
            if (take < n)
            {
                capturing = false;
                captureDone = true;
                triggerAsyncUpdate();
            }
        }
        else if (hostWasPlaying && len > 0)
        {
            capturing = false;   // the DAW stopped: that's the end of the take
            captureDone = true;
            triggerAsyncUpdate();
        }
    }
    hostWasPlaying = playing;

    // ---- preview: replaces what's coming in on the track while it plays
    if (previewPlaying.load())
    {
        buffer.clear();
        const juce::SpinLock::ScopedTryLockType sl (previewLock);
        if (sl.isLocked() && previewBuffer != nullptr && previewBuffer->getNumSamples() > 0)
        {
            const auto& pb = *previewBuffer;
            const int len = pb.getNumSamples();
            for (int i = 0; i < n; ++i)
            {
                if (previewPos >= len) previewPos = 0;
                for (int c = 0; c < chans; ++c)
                    buffer.addSample (c, i, pb.getSample (juce::jmin (c, pb.getNumChannels() - 1), previewPos));
                ++previewPos;
            }
            previewPosPublic = previewPos;
        }
    }

    {
        const juce::SpinLock::ScopedTryLockType sl (auditionLock);
        if (sl.isLocked() && auditionBuffer != nullptr)
        {
            const auto& ab = *auditionBuffer;
            const int take = juce::jmin (n, ab.getNumSamples() - auditionPos);
            for (int c = 0; c < chans && take > 0; ++c)
                buffer.addFrom (c, 0, ab, juce::jmin (c, ab.getNumChannels() - 1), auditionPos, take, auditionGain);
            auditionPos += juce::jmax (0, take);
            if (auditionPos >= ab.getNumSamples()) auditionBuffer.reset();
        }
    }
}

juce::AudioProcessorEditor* HitTraceProcessor::createEditor() { return new HitTraceEditor (*this); }

// ============================================================================ audio files
bool HitTraceProcessor::readAudio (const juce::File& f, double maxSeconds, juce::AudioBuffer<float>& out, double& sr, juce::String& err)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
    if (reader == nullptr)
    {
        err = "Can't read " + f.getFileName() + " (WAV, AIFF, FLAC, OGG and MP3 work).";
        return false;
    }
    sr = reader->sampleRate > 0 ? reader->sampleRate : 44100.0;
    const auto len = (int) juce::jmin ((juce::int64) (maxSeconds * sr), reader->lengthInSamples);
    if (len <= 0) { err = f.getFileName() + " is empty."; return false; }
    out.setSize ((int) juce::jlimit (1u, 2u, reader->numChannels), len);
    reader->read (&out, 0, len, 0, true, out.getNumChannels() > 1);
    return true;
}

void HitTraceProcessor::resampleForHost (KitSample& s) const
{
    if (s.atHostRate.getNumSamples() > 0) return;
    const double ratio = s.sampleRate / hostRate;
    const int outLen = (int) (s.audio.getNumSamples() / ratio);
    s.atHostRate.setSize (s.audio.getNumChannels(), juce::jmax (1, outLen));
    for (int c = 0; c < s.audio.getNumChannels(); ++c)
    {
        std::vector<float> src ((size_t) s.audio.getNumSamples() + 16, 0.0f);
        std::copy (s.audio.getReadPointer (c), s.audio.getReadPointer (c) + s.audio.getNumSamples(), src.begin());
        juce::LagrangeInterpolator li;
        li.process (ratio, src.data(), s.atHostRate.getWritePointer (c), outLen);
    }
}

// ============================================================================ kit
juce::String HitTraceProcessor::addSampleFile (const juce::File& f, int lane, bool guessLane, bool splitRanges)
{
    auto s = std::make_unique<KitSample>();
    juce::String err;
    if (! readAudio (f, maxOneShotSeconds, s->audio, s->sampleRate, err))
        return err;
    s->name = f.getFileNameWithoutExtension();
    s->file = f;
    if (guessLane) lastFolder = f.getParentDirectory();
    s->mono = toAnalysisMono (s->audio, s->sampleRate);
    s->peak = s->audio.getMagnitude (0, s->audio.getNumSamples());
    if (s->peak < 1.0e-4f)
        return f.getFileName() + " is silent.";

    gv::Lane guessed;
    s->lane = lane;
    if (lane == laneNone && guessLane && gv::guessLaneFromText (s->name, guessed))
        s->lane = (int) guessed;

    // A second sample on a drum: split the velocity range between them (user can change it).
    if (s->lane >= 0 && splitRanges)
    {
        auto same = samplesOnLane (s->lane);
        if (! same.empty())
        {
            const int count = (int) same.size() + 1;
            std::vector<KitSample*> all;
            for (int i : same) all.push_back (samples[(size_t) i].get());
            all.push_back (s.get());
            std::sort (all.begin(), all.end(), [] (KitSample* a, KitSample* b) { return a->peak < b->peak; });   // quieter = lower range
            for (int i = 0; i < count; ++i)
            {
                all[(size_t) i]->velLo = 1 + (127 * i) / count;
                all[(size_t) i]->velHi = (127 * (i + 1)) / count;
            }
        }
    }

    samples.push_back (std::move (s));
    requestAnalysis();
    sendChangeMessage();
    return {};
}

void HitTraceProcessor::removeSample (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) samples.size())) return;
    samples.erase (samples.begin() + index);
    requestAnalysis();
    sendChangeMessage();
}

void HitTraceProcessor::setSampleLane (int index, int lane)
{
    if (! juce::isPositiveAndBelow (index, (int) samples.size())) return;
    auto& s = *samples[(size_t) index];
    if (s.lane == lane) return;
    s.lane = lane;
    if (lane >= 0 && samplesOnLane (lane).size() == 1) { s.velLo = 1; s.velHi = 127; }
    requestAnalysis();
    sendChangeMessage();
}

void HitTraceProcessor::setSampleRange (int index, int lo, int hi)
{
    if (! juce::isPositiveAndBelow (index, (int) samples.size())) return;
    auto& s = *samples[(size_t) index];
    s.velLo = juce::jlimit (1, 127, juce::jmin (lo, hi));
    s.velHi = juce::jlimit (1, 127, juce::jmax (lo, hi));
    repick();
}

void HitTraceProcessor::clearKit()
{
    samples.clear();
    requestAnalysis();
    sendChangeMessage();
}

std::vector<int> HitTraceProcessor::samplesOnLane (int lane) const
{
    std::vector<int> out;
    for (int i = 0; i < (int) samples.size(); ++i)
        if (samples[(size_t) i]->lane == lane) out.push_back (i);
    return out;
}

juce::ValueTree HitTraceProcessor::kitTree() const
{
    juce::ValueTree kit ("Kit");
    for (auto& s : samples)
    {
        juce::ValueTree t ("Sample");
        t.setProperty ("file", s->file.getFullPathName(), nullptr);
        t.setProperty ("lane", s->lane, nullptr);
        t.setProperty ("lo", s->velLo, nullptr);
        t.setProperty ("hi", s->velHi, nullptr);
        t.setProperty ("sens", s->sensitivity, nullptr);
        t.setProperty ("name", s->name, nullptr);
        if (! s->examples.empty())
        {
            juce::StringArray ex;
            for (auto e : s->examples) ex.add (juce::String (e, 4));
            t.setProperty ("examples", ex.joinIntoString (","), nullptr);
            t.setProperty ("example", s->exampleIndex, nullptr);
        }
        kit.appendChild (t, nullptr);
    }
    return kit;
}

void HitTraceProcessor::restoreKit (const juce::ValueTree& kit)
{
    samples.clear();
    juce::StringArray missing;
    for (auto t : kit)
    {
        const juce::File f (t["file"].toString());
        if (! f.existsAsFile()) { missing.add (f.getFileName()); continue; }
        const int lane = (int) t.getProperty ("lane", laneNone);
        if (addSampleFile (f, lane, false).isNotEmpty()) { missing.add (f.getFileName()); continue; }
        auto& back = *samples.back();
        back.velLo = (int) t.getProperty ("lo", 1);
        back.velHi = (int) t.getProperty ("hi", 127);
        back.sensitivity = (float) t.getProperty ("sens", 0.0f);
        if (t.hasProperty ("name")) back.name = t["name"].toString();
        for (auto& e : juce::StringArray::fromTokens (t["examples"].toString(), ",", "")) back.examples.push_back (e.getDoubleValue());
        back.exampleIndex = juce::jlimit (0, juce::jmax (0, (int) back.examples.size() - 1), (int) t.getProperty ("example", 0));
    }
    if (! missing.isEmpty())
        status = "Couldn't find: " + missing.joinIntoString (", ");
}

bool HitTraceProcessor::saveKit (const juce::File& f) const
{
    if (auto xml = kitTree().createXml())
        return xml->writeTo (f);
    return false;
}

juce::String HitTraceProcessor::loadKit (const juce::File& f)
{
    auto xml = juce::XmlDocument::parse (f);
    if (xml == nullptr || ! xml->hasTagName ("Kit"))
        return f.getFileName() + " isn't a HitTrace kit.";
    restoreKit (juce::ValueTree::fromXml (*xml));
    requestAnalysis();
    sendChangeMessage();
    return {};
}

// ============================================================================ loop
juce::String HitTraceProcessor::loadLoopFile (const juce::File& f)
{
    auto l = std::make_unique<LoopAudio>();
    juce::String err;
    if (! readAudio (f, maxLoopSeconds, l->audio, l->sampleRate, err))
        return err;
    l->name = f.getFileNameWithoutExtension();
    l->file = f;
    l->mono = toAnalysisMono (l->audio, l->sampleRate);
    loop = std::move (l);
    loopAtHost.reset();
    onsetCache = HitDetector::onsets (loop->mono);
    edits.clear();
    secStart = secEnd = cue = 0.0;
    lastFolder = f.getParentDirectory();
    setPreviewPlaying (false);
    requestAnalysis();
    sendChangeMessage();
    return {};
}

void HitTraceProcessor::clearLoop()
{
    loop.reset();
    onsetCache.clear();
    edits.clear();
    secStart = secEnd = cue = 0.0;
    loopAtHost.reset();
    setPreviewPlaying (false);
    analysis = {};
    hits.clear();
    clip = {};
    status = "Drop in a drum loop or stem, or capture it from this track.";
    rebuildPreview();
    sendChangeMessage();
}

void HitTraceProcessor::startCapture()
{
    setPreviewPlaying (false);
    captureLength = 0;
    captureDone = false;
    if (captureBuffer.getNumSamples() < (int) (hostRate * maxLoopSeconds))
        captureBuffer.setSize (2, (int) (hostRate * maxLoopSeconds));
    capturing = true;
    status = wrapperType == wrapperType_Standalone ? "Recording from the input. Press Stop when done."
                                                   : "Press play in Ableton. HitTrace records this track until you stop.";
    sendChangeMessage();
}

void HitTraceProcessor::stopCapture()
{
    if (! capturing.load()) return;
    capturing = false;
    captureDone = true;
    handleAsyncUpdate();
}

double HitTraceProcessor::capturedSeconds() const { return captureLength.load() / hostRate; }

// ============================================================================ analysis
void HitTraceProcessor::requestAnalysis()
{
    if (loop == nullptr)
    {
        stopTimer();
        analysing = false;
        analysis = {};
        hits.clear();
        clip = {};
        rebuildPreview();
        return;
    }

    // Wait a moment before analysing: adding several samples (or Find sounds) then runs
    // one analysis instead of one per sample. The last result stays on screen meanwhile.
    analysing = true;
    status = "Listening for your samples in the loop...";
    startTimer (300);
    sendChangeMessage();
}

void HitTraceProcessor::timerCallback()
{
    stopTimer();
    if (loop == nullptr) { analysing = false; return; }

    Worker::Job job;
    job.loopMono = loop->mono;
    for (auto& s : samples)
    {
        HitDetector::Sample hs;
        hs.name = s->name;
        hs.mono = s->lane == laneNone ? std::vector<float>() : s->mono;   // not on the kit: skipped
        hs.drum = s->lane == laneIgnore ? ignoreDrumId : s->lane;
        hs.group = exclusiveGroupForLane (s->lane);
        hs.velLo = s->velLo;
        hs.velHi = s->velHi;
        job.samples.push_back (std::move (hs));
    }
    job.options.otherInstruments = settings.otherInstruments;
    job.id = ++requestId;
    worker->submit (std::move (job));
}

void HitTraceProcessor::handleAsyncUpdate()
{
    if (rateChanged.exchange (false))
    {
        for (auto& s : samples) s->atHostRate.setSize (0, 0);
        loopAtHost.reset();
        rebuildPreview();
    }

    if (captureDone.exchange (false))
    {
        const int len = captureLength.load();
        if (len < (int) (hostRate * 0.25))
        {
            status = "Nothing was captured. Press Capture, then play the track in Ableton.";
            sendChangeMessage();
        }
        else
        {
            auto l = std::make_unique<LoopAudio>();
            l->audio.setSize (2, len);
            for (int c = 0; c < 2; ++c) l->audio.copyFrom (c, 0, captureBuffer, c, 0, len);
            l->sampleRate = hostRate;
            l->name = "Captured " + juce::Time::getCurrentTime().formatted ("%H.%M.%S");
            l->captured = true;
            l->captureBpm = captureBpmAtStart.load();
            l->capturePpq = capturePpq.load();
            l->beatsPerBar = captureBeatsPerBar.load();
            l->mono = toAnalysisMono (l->audio, l->sampleRate);
            loop = std::move (l);
            loopAtHost.reset();
            onsetCache = HitDetector::onsets (loop->mono);
            edits.clear();
            secStart = secEnd = cue = 0.0;
            requestAnalysis();
        }
    }

    std::unique_ptr<HitDetector::Analysis> res;
    {
        const juce::ScopedLock sl (resultLock);
        res = std::move (pendingResult);
        if (pendingResultId != requestId) res.reset();   // an older request: a newer one is on its way
    }
    if (res != nullptr)
    {
        analysis = std::move (*res);
        analysing = false;
        repick();
    }
}

void HitTraceProcessor::repick()
{
    if (loop == nullptr || ! analysis.valid)
    {
        hits.clear();
        clip = {};
        rebuildPreview();
        sendChangeMessage();
        return;
    }

    // Velocity ranges can change without re-analysing.
    for (size_t i = 0; i < samples.size() && i < analysis.sampleRange.size(); ++i)
        analysis.sampleRange[i] = { samples[i]->velLo, samples[i]->velHi };

    HitDetector::PickSettings ps;
    ps.sensitivity = settings.sensitivity;
    ps.dynamicsDb = settings.dynamicsDb;
    for (int l = 0; l < gv::numLanes; ++l) ps.drumSensitivity[(size_t) l] = settings.laneSensitivity[(size_t) l];
    for (auto& smp : samples) ps.sampleSensitivity.push_back (smp->sensitivity);
    hits = HitDetector::pick (analysis, ps);
    hits.erase (std::remove_if (hits.begin(), hits.end(), [] (const HitDetector::Hit& h) { return h.drum < 0 || h.drum >= gv::numLanes; }),
                hits.end());
    applyEdits();

    // Only the chosen section becomes MIDI: cut the hits (and the onset curve used for tempo)
    // to it, build the clip as if the section were the whole file, then put it back in place.
    const double a = hasSection() ? secStart : 0.0;
    const double dur = hasSection() ? secEnd - secStart : analysis.durationSeconds;
    std::vector<HitDetector::Hit> inSection;
    for (auto h : hits)
        if (! hasSection() || (h.seconds >= a - 0.015 && h.seconds < secEnd - 0.015))
        {
            h.seconds = std::max (0.0, h.seconds - a);
            inSection.push_back (h);
        }
    std::vector<float> flux = analysis.flux;
    if (hasSection())
    {
        const auto frameOf = [] (double sec) { return (int) std::lround ((sec * analysisRate + (fftSize / 2 + 2 * hopSize)) / hopSize); };
        const int f0 = juce::jlimit (0, (int) flux.size(), frameOf (secStart)), f1 = juce::jlimit (f0, (int) flux.size(), frameOf (secEnd));
        flux = std::vector<float> (analysis.flux.begin() + f0, analysis.flux.begin() + f1);
    }

    ClipSettings cs;
    cs.grid = settings.grid;
    cs.strength = settings.strength;
    cs.startAtFirstHit = settings.startAtFirstHit;
    cs.tempoHint = lastHostBpm.load();
    if (settings.tempoMode == 2)                       cs.bpm = settings.manualBpm;
    else if (loop->captured && loop->captureBpm > 0.0) cs.bpm = loop->captureBpm;
    else if (settings.tempoMode == 1)                  cs.bpm = lastHostBpm.load();   // 0 = detect if the DAW gave none
    double capturePpqAtStart = 0.0;
    if (loop->captured && loop->captureBpm > 0.0)
    {
        capturePpqAtStart = loop->capturePpq + a * loop->captureBpm / 60.0;
        const double barStart = std::floor (capturePpqAtStart / loop->beatsPerBar) * loop->beatsPerBar;
        cs.startBeatOffset = capturePpqAtStart - barStart;
        cs.startAtFirstHit = false;
    }
    clip = makeClip (inSection, flux, dur, cs);
    clip.startSeconds += a;
    for (auto& nn : clip.notes) nn.seconds += a;

    std::map<int, int> counts;
    for (auto& nn : clip.notes) ++counts[nn.drum];
    juce::StringArray parts;
    for (auto& [lane, c] : counts) parts.add (juce::String (c) + " " + gv::laneName ((gv::Lane) lane).toLowerCase());
    status = clip.notes.empty() ? juce::String ("No hits found. Check the kit, or turn Sensitivity up.")
                                : juce::String ((int) clip.notes.size()) + " hits: " + parts.joinIntoString (", ");
    if (! clip.notes.empty() && loop->captured && loop->captureBpm > 0.0)
        status << ". Drop the MIDI at bar " << (int) std::floor (capturePpqAtStart / loop->beatsPerBar) + 1 << " to line up with the song";
    if (hasSection())
        status << " (section " << juce::String (secStart, 2) << "-" << juce::String (secEnd, 2) << " s)";
    if (! edits.empty())
        status << " (" << (int) edits.size() << (edits.size() == 1 ? " fix" : " fixes") << " by hand)";

    rebuildPreview();
    sendChangeMessage();
}

int HitTraceProcessor::hitsOnLane (int lane) const
{
    int n = 0;
    for (auto& nn : clip.notes) if (nn.drum == lane) ++n;
    return n;
}

void HitTraceProcessor::setSettings (const Settings& s)
{
    const bool reanalyse = s.otherInstruments != settings.otherInstruments;
    settings = s;
    if (reanalyse) requestAnalysis();
    else           repick();
}

// ============================================================================ preview
void HitTraceProcessor::rebuildPreview()
{
    std::shared_ptr<juce::AudioBuffer<float>> buf;
    if (loop != nullptr && loop->audio.getNumSamples() > 0)
    {
        if (loopAtHost == nullptr)
        {
            KitSample tmp;
            tmp.audio.makeCopyOf (loop->audio);
            tmp.sampleRate = loop->sampleRate;
            resampleForHost (tmp);
            loopAtHost = std::make_unique<juce::AudioBuffer<float>> (std::move (tmp.atHostRate));
        }
        const int from = juce::jlimit (0, loopAtHost->getNumSamples() - 1, (int) (sectionStart() * hostRate));
        const int len = juce::jmax (1, juce::jmin (loopAtHost->getNumSamples() - from, (int) ((sectionEnd() - sectionStart()) * hostRate)));
        buf = std::make_shared<juce::AudioBuffer<float>> (2, len);
        buf->clear();

        const int src = settings.previewSource;
        if (src == 0 || src == 2)
            for (int c = 0; c < 2; ++c)
                buf->addFrom (c, 0, *loopAtHost, juce::jmin (c, loopAtHost->getNumChannels() - 1), from, len, src == 2 ? 0.5f : 1.0f);

        if (src == 1 || src == 2)
            for (auto& nn : clip.notes)
            {
                if (! juce::isPositiveAndBelow (nn.sample, (int) samples.size())) continue;
                auto& smp = *samples[(size_t) nn.sample];
                resampleForHost (smp);
                const int at = (int) std::lround ((clip.beatToSeconds (nn.beat) - sectionStart()) * hostRate);
                if (at < 0 || at >= len) continue;
                const float g = std::pow (nn.velocity / 127.0f, 2.0f);
                const int take = juce::jmin (smp.atHostRate.getNumSamples(), len - at);
                for (int c = 0; c < 2; ++c)
                    buf->addFrom (c, at, smp.atHostRate, juce::jmin (c, smp.atHostRate.getNumChannels() - 1), 0, take, g);
            }
    }

    const juce::SpinLock::ScopedLockType sl (previewLock);
    previewBuffer = std::move (buf);
    if (previewBuffer == nullptr || previewPos >= previewBuffer->getNumSamples()) previewPos = 0;
}

void HitTraceProcessor::setPreviewPlaying (bool shouldPlay)
{
    if (shouldPlay)
    {
        // start from the playhead (if it's inside the part being played)
        const double from = cue >= sectionStart() && cue < sectionEnd() - 0.05 ? cue - sectionStart() : 0.0;
        const juce::SpinLock::ScopedLockType sl (previewLock);
        previewPos = (int) (from * hostRate);
        previewPosPublic = previewPos;
    }
    previewPlaying = shouldPlay && loop != nullptr;
    sendChangeMessage();
}

double HitTraceProcessor::previewSeconds() const { return sectionStart() + previewPosPublic.load() / hostRate; }

void HitTraceProcessor::setSection (double startSeconds, double endSeconds)
{
    if (loop == nullptr) return;
    const double total = loop->mono.size() / analysisRate;
    double a = juce::jlimit (0.0, total, std::min (startSeconds, endSeconds));
    double b = juce::jlimit (0.0, total, std::max (startSeconds, endSeconds));
    // Close to a beat of the current grid? Snap, so the section starts on the beat.
    if (clip.bpm > 0.0 && b - a > 0.1)
    {
        const double eighth = 30.0 / clip.bpm;
        auto snap = [&] (double sec)
        {
            const double beatSec = clip.beatToSeconds (std::round (clip.secondsToBeat (sec)));
            return std::abs (beatSec - sec) < eighth * 0.5 ? juce::jlimit (0.0, total, beatSec) : sec;
        };
        a = snap (a);
        b = snap (b);
    }
    if (b - a < 0.1 || (a <= 0.001 && b >= total - 0.001)) a = b = 0.0;   // the whole loop
    secStart = a;
    secEnd = b;
    cue = a;
    {
        const juce::SpinLock::ScopedLockType sl (previewLock);
        previewPos = 0;
    }
    repick();
}

void HitTraceProcessor::audition (int index, float gain)
{
    if (! juce::isPositiveAndBelow (index, (int) samples.size())) return;
    auto& s = *samples[(size_t) index];
    resampleForHost (s);
    auto b = std::make_shared<juce::AudioBuffer<float>> (s.atHostRate);
    const juce::SpinLock::ScopedLockType sl (auditionLock);
    auditionBuffer = std::move (b);
    auditionPos = 0;
    auditionGain = gain;
    lastAuditionMs = juce::Time::getMillisecondCounter();
}

void HitTraceProcessor::auditionLane (int lane, float gain)
{
    const auto on = samplesOnLane (lane);
    if (on.empty()) return;
    const int vel = juce::roundToInt (gain * 127.0f);
    int pick = on.back();
    for (int i : on)
        if (vel >= samples[(size_t) i]->velLo && vel <= samples[(size_t) i]->velHi) { pick = i; break; }
    audition (pick, juce::jlimit (0.05f, 1.0f, gain * gain));
}

void HitTraceProcessor::seekPreview (double seconds)
{
    cue = juce::jlimit (sectionStart(), sectionEnd(), seconds);
    sendChangeMessage();
    const juce::SpinLock::ScopedLockType sl (previewLock);
    previewPos = juce::jmax (0, (int) ((seconds - sectionStart()) * hostRate));
    previewPosPublic = previewPos;
}

// ============================================================================ output
juce::String HitTraceProcessor::importMap (const juce::File& f)
{
    gv::DrumMap m;
    juce::String err;
    if (! gv::loadDrumMapFile (f, m, err))
        return err;
    maps.push_back (m);
    settings.mapIndex = (int) maps.size() - 1;
    sendChangeMessage();
    return {};
}

int HitTraceProcessor::outputNoteFor (int lane) const
{
    if (lane < 0 || lane >= gv::numLanes) return -1;
    const auto& m = maps[(size_t) juce::jlimit (0, (int) maps.size() - 1, settings.mapIndex)];
    return m.outputNote ((gv::Lane) lane);
}

juce::String HitTraceProcessor::midiName() const
{
    const auto base = loop != nullptr ? loop->name : juce::String ("HitTrace");
    return juce::File::createLegalFileName (base + " drums " + juce::String (juce::roundToInt (clip.bpm)) + "bpm");
}

bool HitTraceProcessor::writeMidi (const juce::File& f) const
{
    if (clip.notes.empty()) return false;
    const auto mf = clip.toMidiFile ([this] (int lane) { return outputNoteFor (lane); });
    f.deleteFile();
    juce::FileOutputStream out (f);
    if (! out.openedOk()) return false;
    return mf.writeTo (out, 1);
}

juce::File HitTraceProcessor::writeMidiToTemp() const
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("HitTrace");
    dir.createDirectory();
    for (auto& old : dir.findChildFiles (juce::File::findFiles, false, "*.mid"))
        if (old.getLastModificationTime() < juce::Time::getCurrentTime() - juce::RelativeTime::days (1)) old.deleteFile();
    auto f = dir.getChildFile (midiName() + ".mid");
    return writeMidi (f) ? f : juce::File();
}

// ============================================================================ state
void HitTraceProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree st ("HitTrace");
    st.setProperty ("version", 1, nullptr);
    juce::ValueTree s ("Settings");
    s.setProperty ("sens", settings.sensitivity, nullptr);
    juce::StringArray ls;
    for (auto v : settings.laneSensitivity) ls.add (juce::String (v, 3));
    s.setProperty ("laneSens", ls.joinIntoString (","), nullptr);
    s.setProperty ("dyn", settings.dynamicsDb, nullptr);
    s.setProperty ("other", settings.otherInstruments, nullptr);
    s.setProperty ("grid", settings.grid, nullptr);
    s.setProperty ("strength", settings.strength, nullptr);
    s.setProperty ("tempoMode", settings.tempoMode, nullptr);
    s.setProperty ("bpm", settings.manualBpm, nullptr);
    s.setProperty ("firstHit", settings.startAtFirstHit, nullptr);
    s.setProperty ("map", settings.mapIndex, nullptr);
    s.setProperty ("preview", settings.previewSource, nullptr);
    st.appendChild (s, nullptr);
    st.appendChild (kitTree(), nullptr);

    juce::ValueTree m ("Maps");
    for (size_t i = 2; i < maps.size(); ++i)
        m.appendChild (juce::ValueTree ("Map").setProperty ("json", juce::JSON::toString (maps[i].toJson(), true), nullptr), nullptr);
    st.appendChild (m, nullptr);

    if (loop != nullptr && ! loop->captured)
    {
        juce::ValueTree lt ("Loop");
        lt.setProperty ("file", loop->file.getFullPathName(), nullptr);
        lt.setProperty ("secStart", secStart, nullptr);
        lt.setProperty ("secEnd", secEnd, nullptr);
        for (auto& e : edits)
        {
            juce::ValueTree et ("Edit");
            et.setProperty ("type", (int) e.type, nullptr);
            et.setProperty ("sec", e.seconds, nullptr);
            et.setProperty ("lane", e.lane, nullptr);
            et.setProperty ("vel", e.velocity, nullptr);
            et.setProperty ("group", e.group, nullptr);
            lt.appendChild (et, nullptr);
        }
        st.appendChild (lt, nullptr);
    }
    st.setProperty ("folder", lastFolder.getFullPathName(), nullptr);

    if (auto xml = st.createXml())
        copyXmlToBinary (*xml, dest);
}

void HitTraceProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr) return;
    const auto st = juce::ValueTree::fromXml (*xml);
    if (! st.hasType ("HitTrace")) return;

    const auto s = st.getChildWithName ("Settings");
    Settings n;
    n.sensitivity = (float) s.getProperty ("sens", 0.5f);
    auto ls = juce::StringArray::fromTokens (s["laneSens"].toString(), ",", "");
    for (int i = 0; i < juce::jmin (ls.size(), gv::numLanes); ++i) n.laneSensitivity[(size_t) i] = ls[i].getFloatValue();
    n.dynamicsDb = (float) s.getProperty ("dyn", 30.0f);
    n.otherInstruments = (bool) s.getProperty ("other", false);
    n.grid = (int) s.getProperty ("grid", 4);
    n.strength = (float) s.getProperty ("strength", 1.0f);
    n.tempoMode = (int) s.getProperty ("tempoMode", 0);
    n.manualBpm = (double) s.getProperty ("bpm", 120.0);
    n.startAtFirstHit = (bool) s.getProperty ("firstHit", false);
    n.previewSource = (int) s.getProperty ("preview", 2);

    maps.resize (2);
    for (auto mt : st.getChildWithName ("Maps"))
    {
        gv::DrumMap dm;
        if (gv::DrumMap::fromJson (juce::JSON::parse (mt["json"].toString()), dm)) maps.push_back (dm);
    }
    n.mapIndex = juce::jlimit (0, (int) maps.size() - 1, (int) s.getProperty ("map", 0));
    settings = n;

    restoreKit (st.getChildWithName ("Kit"));
    const auto lt = st.getChildWithName ("Loop");
    if (lt.isValid() && juce::File (lt["file"].toString()).existsAsFile())
    {
        loadLoopFile (juce::File (lt["file"].toString()));
        secStart = (double) lt.getProperty ("secStart", 0.0);
        secEnd = (double) lt.getProperty ("secEnd", 0.0);
        for (auto et : lt)
        {
            HitEdit e;
            e.type = (HitEdit::Type) juce::jlimit (0, 2, (int) et["type"]);
            e.seconds = (double) et["sec"];
            e.lane = (int) et["lane"];
            e.velocity = (int) et["vel"];
            e.group = (int) et["group"];
            editGroup = juce::jmax (editGroup, e.group);
            edits.push_back (e);
        }
    }
    else
        requestAnalysis();
    if (st.hasProperty ("folder")) lastFolder = juce::File (st["folder"].toString());
    sendChangeMessage();
}

// ============================================================================ hand edits
namespace
{
    constexpr double editMatchSeconds = 0.025;
}

void HitTraceProcessor::pushEdit (HitEdit e, bool newGroup)
{
    if (newGroup) ++editGroup;
    e.group = editGroup;
    edits.push_back (e);
}

void HitTraceProcessor::removeHit (double seconds, int lane)
{
    // Removing a hit you added yourself just takes that edit back out.
    for (auto it = edits.rbegin(); it != edits.rend(); ++it)
        if (it->type == HitEdit::Add && it->lane == lane && std::abs (it->seconds - seconds) < editMatchSeconds)
        {
            HitEdit e = *it;
            e.type = HitEdit::Remove;
            pushEdit (e);
            repick();
            return;
        }
    HitEdit e;
    e.type = HitEdit::Remove;
    e.seconds = seconds;
    e.lane = lane;
    pushEdit (e);
    repick();
}

void HitTraceProcessor::addHit (double seconds, int lane, int velocity)
{
    HitEdit e;
    e.type = HitEdit::Add;
    e.seconds = juce::jmax (0.0, seconds);
    e.lane = lane;
    e.velocity = juce::jlimit (1, 127, velocity);
    pushEdit (e);
    repick();
}

void HitTraceProcessor::setHitVelocity (double seconds, int lane, int velocity)
{
    HitEdit e;
    e.type = HitEdit::Velocity;
    e.seconds = seconds;
    e.lane = lane;
    e.velocity = juce::jlimit (1, 127, velocity);
    // dragging sends many changes: keep only the last one of a drag as one undo step
    if (! edits.empty() && edits.back().type == HitEdit::Velocity && edits.back().lane == lane
        && std::abs (edits.back().seconds - seconds) < 1.0e-9)
        edits.back().velocity = e.velocity;
    else
        pushEdit (e);
    repick();
}

void HitTraceProcessor::moveHitToLane (double seconds, int lane, int newLane, int velocity)
{
    if (lane == newLane) return;
    HitEdit r;
    r.type = HitEdit::Remove;
    r.seconds = seconds;
    r.lane = lane;
    pushEdit (r);
    HitEdit a;
    a.type = HitEdit::Add;
    a.seconds = seconds;
    a.lane = newLane;
    a.velocity = velocity;
    pushEdit (a, false);
    repick();
}

void HitTraceProcessor::undoEdit()
{
    if (edits.empty()) return;
    const int g = edits.back().group;
    while (! edits.empty() && edits.back().group == g) edits.pop_back();
    repick();
}

void HitTraceProcessor::clearEdits()
{
    edits.clear();
    repick();
}

void HitTraceProcessor::applyEdits()
{
    for (auto& e : edits)
    {
        auto match = [&] (const HitDetector::Hit& h) { return h.drum == e.lane && std::abs (h.seconds - e.seconds) < editMatchSeconds; };
        switch (e.type)
        {
            case HitEdit::Remove:
                hits.erase (std::remove_if (hits.begin(), hits.end(), match), hits.end());
                break;
            case HitEdit::Velocity:
                for (auto& h : hits) if (match (h)) { h.velocity = e.velocity; h.manual = true; }
                break;
            case HitEdit::Add:
            {
                hits.erase (std::remove_if (hits.begin(), hits.end(), match), hits.end());
                HitDetector::Hit h;
                h.seconds = e.seconds;
                h.drum = e.lane;
                h.velocity = e.velocity;
                h.confidence = 1.0f;
                h.manual = true;
                const auto on = samplesOnLane (e.lane);
                h.sample = on.empty() ? -1 : on.front();
                for (int i : on)   // the sample whose velocity range holds this velocity
                    if (e.velocity >= samples[(size_t) i]->velLo && e.velocity <= samples[(size_t) i]->velHi) { h.sample = i; break; }
                hits.push_back (h);
                break;
            }
        }
    }
    std::sort (hits.begin(), hits.end(), [] (const auto& a, const auto& b) { return a.seconds < b.seconds; });
}

// ============================================================================ kit from the loop
juce::String HitTraceProcessor::findSoundsInLoop()
{
    if (loop == nullptr || loop->mono.empty())
        return "Load a loop first.";

    // The first 40 seconds are plenty to hear every drum, and keep this quick.
    std::vector<float> part (loop->mono.begin(), loop->mono.begin() + (long) juce::jmin (loop->mono.size(), (size_t) (40.0 * analysisRate)));
    const auto found = HitDetector::findSounds (part, 12);
    if (found.empty())
        return "Couldn't hear separate drum hits in this loop.";

    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                   .getChildFile ("HitTrace").getChildFile ("Found sounds")
                   .getChildFile (juce::File::createLegalFileName (loop->name));
    dir.createDirectory();

    // Toms: one per pitch (the one heard most), highest pitch is Tom 1.
    std::vector<size_t> toms;
    {
        std::vector<size_t> all;
        for (size_t i = 0; i < found.size(); ++i) if (found[i].kind == HitDetector::Kind::Tom) all.push_back (i);
        std::sort (all.begin(), all.end(), [&] (size_t a, size_t b) { return found[a].count > found[b].count; });
        for (size_t i : all)
            if (std::none_of (toms.begin(), toms.end(), [&] (size_t t) { return std::abs (std::log (found[t].pitchHz / found[i].pitchHz)) < 0.14; }))
                toms.push_back (i);
        std::sort (toms.begin(), toms.end(), [&] (size_t a, size_t b) { return found[a].pitchHz > found[b].pitchHz; });
    }

    std::map<HitDetector::Kind, int> numbering;
    int placed = 0, extra = 0;
    juce::WavAudioFormat wav;
    for (size_t i = 0; i < found.size(); ++i)
    {
        const auto& f = found[i];
        const int n = ++numbering[f.kind];
        auto name = HitDetector::kindName (f.kind);
        name = name.substring (0, 1).toUpperCase() + name.substring (1) + (n > 1 ? " " + juce::String (n) : juce::String());
        auto file = dir.getChildFile (name + ".wav");

        juce::AudioBuffer<float> b (1, (int) f.mono.size());
        b.copyFrom (0, 0, f.mono.data(), (int) f.mono.size());
        file.deleteFile();
        {
            std::unique_ptr<juce::OutputStream> os (file.createOutputStream().release());
            if (os == nullptr) continue;
            auto opts = juce::AudioFormatWriterOptions{}.withSampleRate (analysisRate).withNumChannels (1).withBitsPerSample (24);
            auto w = wav.createWriterFor (os, opts);
            if (w == nullptr) continue;
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }

        int lane = laneNone;
        using L = gv::Lane;
        if (f.primary || f.kind == HitDetector::Kind::Tom)
            switch (f.kind)
            {
                case HitDetector::Kind::Kick:      lane = (int) L::Kick; break;
                case HitDetector::Kind::Snare:     lane = (int) L::Snare; break;
                case HitDetector::Kind::HatClosed: lane = (int) L::HatClosed; break;
                case HitDetector::Kind::HatOpen:   lane = (int) L::HatOpen; break;
                case HitDetector::Kind::Cymbal:    lane = (int) L::Crash1; break;
                case HitDetector::Kind::Tom:
                {
                    const auto pos = (int) (std::find (toms.begin(), toms.end(), i) - toms.begin());
                    if (pos < (int) toms.size() && pos < 4) lane = (int) L::Tom1 + pos;
                    break;
                }
                case HitDetector::Kind::Other:     break;
            }
        // don't stack on a drum that already has your own sample
        if (lane >= 0 && ! samplesOnLane (lane).empty()) lane = laneNone;

        if (addSampleFile (file, lane, false).isEmpty())
        {
            samples.back()->name = name + " (from loop)";
            samples.back()->examples = f.examples;
            if (lane >= 0) ++placed; else ++extra;
        }
    }
    lastFolder = dir;
    requestAnalysis();
    sendChangeMessage();
    juce::String msg;
    msg << "Found " << (placed + extra) << " sounds in the loop and put " << placed << " on the kit";
    if (extra > 0) msg << ". The other " << extra << " are in the sample list: drag any onto a drum, or onto Ignore";
    msg << ". Saved in Documents/HitTrace/Found sounds.";
    return msg;
}

// ============================================================================ audio out
juce::StringArray HitTraceProcessor::renderAudioToTemp (bool stems) const
{
    juce::StringArray out;
    if (loop == nullptr || clip.notes.empty()) return out;

    const double sr = loop->sampleRate;
    const int len = juce::jmax (1, (int) ((sectionEnd() - sectionStart()) * sr));
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("HitTrace");
    dir.createDirectory();

    // Resample each used sample to the loop's rate once.
    std::map<int, juce::AudioBuffer<float>> res;
    auto resampled = [&] (int idx) -> const juce::AudioBuffer<float>&
    {
        auto it = res.find (idx);
        if (it != res.end()) return it->second;
        const auto& s = *samples[(size_t) idx];
        const double ratio = s.sampleRate / sr;
        const int outLen = juce::jmax (1, (int) (s.audio.getNumSamples() / ratio));
        juce::AudioBuffer<float> b (s.audio.getNumChannels(), outLen);
        for (int c = 0; c < s.audio.getNumChannels(); ++c)
        {
            std::vector<float> src ((size_t) s.audio.getNumSamples() + 16, 0.0f);
            std::copy (s.audio.getReadPointer (c), s.audio.getReadPointer (c) + s.audio.getNumSamples(), src.begin());
            juce::LagrangeInterpolator li;
            li.process (ratio, src.data(), b.getWritePointer (c), outLen);
        }
        return res.emplace (idx, std::move (b)).first->second;
    };

    std::map<int, juce::AudioBuffer<float>> buses;   // lane (or -1 for the mix) -> audio
    for (auto& nn : clip.notes)
    {
        if (! juce::isPositiveAndBelow (nn.sample, (int) samples.size())) continue;
        const int key = stems ? nn.drum : -1;
        auto& bus = buses[key];
        if (bus.getNumSamples() == 0) { bus.setSize (2, len); bus.clear(); }
        const auto& smp = resampled (nn.sample);
        const int at = (int) std::lround ((clip.beatToSeconds (nn.beat) - sectionStart()) * sr);
        if (at < 0 || at >= len) continue;
        const float g = std::pow (nn.velocity / 127.0f, 2.0f);
        const int take = juce::jmin (smp.getNumSamples(), len - at);
        for (int c = 0; c < 2; ++c)
            bus.addFrom (c, at, smp, juce::jmin (c, smp.getNumChannels() - 1), 0, take, g);
    }

    juce::WavAudioFormat wav;
    const auto base = juce::File::createLegalFileName (loop->name);
    for (auto& [lane, bus] : buses)
    {
        const float peak = bus.getMagnitude (0, bus.getNumSamples());
        if (peak > 0.98f) bus.applyGain (0.98f / peak);   // never clip
        auto name = base + (lane < 0 ? juce::String (" (HitTrace drums)") : " - " + gv::laneName ((gv::Lane) lane));
        auto file = dir.getChildFile (juce::File::createLegalFileName (name) + ".wav");
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> os (file.createOutputStream().release());
        if (os == nullptr) continue;
        auto opts = juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24);
        auto w = wav.createWriterFor (os, opts);
        if (w == nullptr) continue;
        w->writeFromAudioSampleBuffer (bus, 0, bus.getNumSamples());
        w.reset();
        out.add (file.getFullPathName());
    }
    return out;
}

// ============================================================================ sounds from the loop
juce::File HitTraceProcessor::foundFolder() const
{
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                   .getChildFile ("HitTrace").getChildFile ("Found sounds")
                   .getChildFile (juce::File::createLegalFileName (loop != nullptr ? loop->name : juce::String ("Loop")));
    dir.createDirectory();
    return dir;
}

bool HitTraceProcessor::writeWav (const juce::File& f, const std::vector<float>& mono) const
{
    juce::AudioBuffer<float> b (1, (int) mono.size());
    b.copyFrom (0, 0, mono.data(), (int) mono.size());
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
    if (os == nullptr) return false;
    juce::WavAudioFormat wav;
    auto opts = juce::AudioFormatWriterOptions{}.withSampleRate (analysisRate).withNumChannels (1).withBitsPerSample (24);
    auto w = wav.createWriterFor (os, opts);
    if (w == nullptr) return false;
    return w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}

bool HitTraceProcessor::reloadSampleAudio (KitSample& s, const juce::File& f)
{
    juce::String err;
    juce::AudioBuffer<float> audio;
    double sr = 44100.0;
    if (! readAudio (f, maxOneShotSeconds, audio, sr, err)) return false;
    s.audio = std::move (audio);
    s.sampleRate = sr;
    s.mono = toAnalysisMono (s.audio, s.sampleRate);
    s.peak = s.audio.getMagnitude (0, s.audio.getNumSamples());
    s.atHostRate.setSize (0, 0);
    return true;
}

void HitTraceProcessor::setSampleSensitivity (int index, float offset)
{
    if (! juce::isPositiveAndBelow (index, (int) samples.size())) return;
    samples[(size_t) index]->sensitivity = juce::jlimit (-0.5f, 0.5f, offset);
    repick();
}

juce::String HitTraceProcessor::stepExample (int index, int step)
{
    if (! juce::isPositiveAndBelow (index, (int) samples.size()) || loop == nullptr) return "Load the loop it came from first.";
    auto& s = *samples[(size_t) index];
    if (s.examples.size() < 2) return "This sound was only heard once.";
    const int count = (int) s.examples.size();
    for (int tries = 0; tries < count; ++tries)
    {
        s.exampleIndex = ((s.exampleIndex + step) % count + count) % count;
        const auto cut = HitDetector::cutSoundAt (loop->mono, s.examples[(size_t) s.exampleIndex]);
        if (cut.empty()) continue;
        if (! writeWav (s.file, cut) || ! reloadSampleAudio (s, s.file)) return "Couldn't write " + s.file.getFileName();
        audition (index);
        requestAnalysis();
        sendChangeMessage();
        return {};
    }
    return "Couldn't cut another example out of the loop.";
}

void HitTraceProcessor::playLoopAt (double seconds, double length)
{
    if (loop == nullptr) return;
    if (loopAtHost == nullptr) rebuildPreview();
    if (loopAtHost == nullptr) return;
    const int from = juce::jlimit (0, loopAtHost->getNumSamples(), (int) ((seconds - 0.03) * hostRate));
    const int len = juce::jmin (loopAtHost->getNumSamples() - from, (int) (length * hostRate));
    if (len <= 0) return;
    auto b = std::make_shared<juce::AudioBuffer<float>> (loopAtHost->getNumChannels(), len);
    for (int c = 0; c < b->getNumChannels(); ++c) b->copyFrom (c, 0, *loopAtHost, c, from, len);
    const int fade = juce::jmin (len / 4, (int) (0.02 * hostRate));
    b->applyGainRamp (len - fade, fade, 1.0f, 0.0f);
    const juce::SpinLock::ScopedLockType sl (auditionLock);
    auditionBuffer = std::move (b);
    auditionPos = 0;
    auditionGain = 1.0f;
    lastAuditionMs = juce::Time::getMillisecondCounter();
}

void HitTraceProcessor::playBuffer (std::shared_ptr<juce::AudioBuffer<float>> b, float gain)
{
    const juce::SpinLock::ScopedLockType sl (auditionLock);
    auditionBuffer = std::move (b);
    auditionPos = 0;
    auditionGain = gain;
    lastAuditionMs = juce::Time::getMillisecondCounter();
}

static std::shared_ptr<juce::AudioBuffer<float>> twice (const juce::AudioBuffer<float>& one, double rate)
{
    const int gap = (int) (0.4 * rate), n = one.getNumSamples();
    auto b = std::make_shared<juce::AudioBuffer<float>> (juce::jmax (1, one.getNumChannels()), n * 2 + gap);
    b->clear();
    for (int c = 0; c < b->getNumChannels(); ++c)
    {
        b->copyFrom (c, 0, one, juce::jmin (c, one.getNumChannels() - 1), 0, n);
        b->copyFrom (c, n + gap, one, juce::jmin (c, one.getNumChannels() - 1), 0, n);
    }
    return b;
}

void HitTraceProcessor::auditionLong (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) samples.size())) return;
    auto& s = *samples[(size_t) index];
    resampleForHost (s);
    playBuffer (twice (s.atHostRate, hostRate), 0.8f);
}

void HitTraceProcessor::hearAloneAt (double seconds)
{
    if (loop == nullptr) return;
    auto cut = HitDetector::cutSoundAt (loop->mono, seconds);
    if (cut.empty()) return;
    const double ratio = analysisRate / hostRate;
    const int outLen = juce::jmax (1, (int) (cut.size() / ratio));
    juce::AudioBuffer<float> one (1, outLen);
    cut.resize (cut.size() + 16, 0.0f);
    juce::LagrangeInterpolator li;
    li.process (ratio, cut.data(), one.getWritePointer (0), outLen);
    playBuffer (twice (one, hostRate), 0.9f);
}

void HitTraceProcessor::auditionInLoop (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) samples.size()) || loop == nullptr) return;
    const auto& s = *samples[(size_t) index];
    double at = -1.0;
    if (! s.examples.empty()) at = s.examples[(size_t) juce::jlimit (0, (int) s.examples.size() - 1, s.exampleIndex)];
    else
        for (auto& n : clip.notes) if (n.sample == index) { at = n.seconds; break; }   // its first hit in the loop
    if (at >= 0.0) playLoopAt (at);
}

juce::String HitTraceProcessor::pickSoundAt (double seconds, int lane)
{
    if (loop == nullptr) return "Load a loop first.";
    double start = seconds;
    const auto cut = HitDetector::cutSoundAt (loop->mono, seconds, &start);
    if (cut.empty()) return "There's no clear hit there. Click right on the start of a sound.";
    const auto laneText = lane == laneIgnore ? juce::String ("Not a drum") : gv::laneName ((gv::Lane) lane);
    auto dir = foundFolder();
    auto file = dir.getNonexistentChildFile ("Picked " + juce::File::createLegalFileName (laneText), ".wav", false);
    if (! writeWav (file, cut)) return "Couldn't save the sound.";
    if (auto err = addSampleFile (file, lane, false, false); err.isNotEmpty()) return err;
    auto& s = *samples.back();
    s.name = laneText + " (picked at " + juce::String (start, 2) + " s)";
    // other hits that sound like it, so you can flip to a cleaner one
    s.examples = { start };
    for (auto& f : HitDetector::findSounds (std::vector<float> (loop->mono.begin(), loop->mono.begin() + (long) juce::jmin (loop->mono.size(), (size_t) (40.0 * analysisRate))), 12))
        if (std::any_of (f.examples.begin(), f.examples.end(), [&] (double e) { return std::abs (e - start) < 0.03; }))
        {
            for (auto e : f.examples) if (std::abs (e - start) >= 0.03) s.examples.push_back (e);
            break;
        }
    sendChangeMessage();
    return {};
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new HitTraceProcessor(); }
