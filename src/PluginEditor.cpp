#include "PluginEditor.h"
#include "ui/HitReviewer.h"

using namespace ht;

namespace
{
    constexpr int editorW = 1240, editorH = 800;
    constexpr int importMapId = 1000;

    juce::String laneShort (int lane)
    {
        return gv::laneName ((gv::Lane) lane).replace ("Hi-Hat ", "Hat ").replace (" (high)", "").replace (" (mid)", "")
                                             .replace (" (low/floor)", "").replace (" (floor)", "");
    }
}

HitTraceEditor::HitTraceEditor (HitTraceProcessor& p) : juce::AudioProcessorEditor (p), proc (p)
{
    setLookAndFeel (&lnf);
    setSize (editorW, editorH);

    addAndMakeVisible (bin);
    addAndMakeVisible (kit);
    addAndMakeVisible (drum);
    addAndMakeVisible (timeline);

    // ---- samples
    bin.onAdd = [this] { chooseFiles ("Add drum samples", true, [this] (const juce::Array<juce::File>& fs)
    {
        juce::StringArray paths;
        for (auto& f : fs) paths.add (f.getFullPathName());
        addSamples (paths, laneNone);
    }); };
    bin.onPlay = [this] (int i) { proc.audition (i); bin.flashSample (i); };
    bin.onRemove = [this] (int i) { proc.removeSample (i); };
    bin.onClick = [this] (int i)
    {
        const auto& s = proc.getSamples();
        if (! juce::isPositiveAndBelow (i, (int) s.size())) return;
        proc.audition (i);   // hear it, to know which drum it is
        bin.flashSample (i);
        const int lane = s[(size_t) i]->lane;
        if (lane == laneNone) return;
        selectedLane = lane;
        selectPiece (KitView::pieceForLane (lane));
    };
    bin.onClear = [this] { proc.clearKit(); };
    bin.onSaveKit = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Save kit", startFolder (juce::File::userDocumentsDirectory).getChildFile ("My kit.htkit"), "*.htkit");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f == juce::File()) return;
            proc.lastFolder = f.getParentDirectory();
            if (! proc.saveKit (f.withFileExtension ("htkit"))) showError ("Couldn't save the kit there.");
        });
    };
    bin.onLoadKit = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Load kit", startFolder (juce::File::userDocumentsDirectory), "*.htkit");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f.existsAsFile())
            {
                proc.lastFolder = f.getParentDirectory();
                if (auto err = proc.loadKit (f); err.isNotEmpty()) showError (err);
            }
        });
    };

    // ---- kit
    kit.sampleCount = [this] (int lane) { return (int) proc.samplesOnLane (lane).size(); };
    kit.hitCount = [this] (int lane) { return proc.hitsOnLane (lane); };
    kit.onSelect = [this] (int piece) { selectedLane = -1; selectPiece (piece); };
    kit.onAudition = [this] (int lane) { proc.auditionLane (lane); };
    kit.onAssign = [this] (int sampleIndex, int lane)
    {
        selectedLane = lane;
        proc.setSampleLane (sampleIndex, lane);
    };

    // ---- drum panel
    drum.onLaneTab = [this] (int lane) { selectedLane = lane; refreshDrumPanel(); };
    drum.onRange = [this] (int i, int lo, int hi) { proc.setSampleRange (i, lo, hi); };
    drum.onPlay = [this] (int i) { proc.auditionLong (i); };
    drum.onPlayInLoop = [this] (int i) { proc.auditionInLoop (i); };
    drum.onStepExample = [this] (int i, int step)
    {
        if (auto err = proc.stepExample (i, step); err.isNotEmpty()) showError (err);
        else proc.auditionLong (i);
    };
    drum.onSampleSensitivity = [this] (int i, float v) { proc.setSampleSensitivity (i, v); };
    drum.onCheckHits = [this] (int i) { checkHits (i); };
    drum.onUnassign = [this] (int i) { proc.setSampleLane (i, laneNone); };
    drum.onLaneSensitivity = [this] (int lane, float v)
    {
        auto s = proc.getSettings();
        if (juce::isPositiveAndBelow (lane, gv::numLanes)) s.laneSensitivity[(size_t) lane] = v;
        proc.setSettings (s);
    };
    drum.onAddToLane = [this] (int lane)
    {
        chooseFiles ("Add samples to this drum", true, [this, lane] (const juce::Array<juce::File>& fs)
        {
            juce::StringArray paths;
            for (auto& f : fs) paths.add (f.getFullPathName());
            addSamples (paths, lane);
        });
    };

    // ---- loop
    for (auto* b : { &loadLoopButton, &captureButton, &clearLoopButton, &playButton, &saveMidiButton, &helpButton,
                     &findSoundsButton, &undoButton, &halfButton, &doubleButton })
        addAndMakeVisible (b);
    findSoundsButton.setTooltip ("No one-shots? HitTrace listens to the loop, finds each different drum sound in it, "
                                 "cuts out a clean example of each and puts them on the kit. Check what it guessed, then fix any drum it got wrong.");
    findSoundsButton.onClick = [this]
    {
        if (proc.getLoop() == nullptr) { showError ("Load or capture a drum loop first."); return; }
        const auto msg = proc.findSoundsInLoop();
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Sounds found in the loop", msg);
    };
    undoButton.setTooltip ("Undo your last fix on the timeline (Ctrl+Z).");
    undoButton.onClick = [this] { proc.undoEdit(); };
    halfButton.setTooltip ("Half the tempo: use when the MIDI comes out twice as long as the loop (in double time).");
    doubleButton.setTooltip ("Double the tempo: use when the MIDI comes out half as long as the loop.");
    halfButton.onClick = [this] { if (proc.hasResult()) setTempo (proc.getClip().bpm / 2.0); };
    doubleButton.onClick = [this] { if (proc.hasResult()) setTempo (proc.getClip().bpm * 2.0); };
    loadLoopButton.setTooltip ("Load a drum loop or stem (WAV, AIFF, FLAC, MP3). You can also drag a clip from Ableton onto the timeline.");
    captureButton.setTooltip ("Put HitTrace on the audio track with the drums, press this, then play the track in Ableton. "
                              "It records until you stop, and the MIDI lines up with your bars.");
    loadLoopButton.onClick = [this]
    {
        chooseFiles ("Load a drum loop", false, [this] (const juce::Array<juce::File>& fs)
        {
            if (! fs.isEmpty())
                if (auto err = proc.loadLoopFile (fs[0]); err.isNotEmpty()) showError (err);
        });
    };
    captureButton.onClick = [this]
    {
        if (proc.isCapturing()) proc.stopCapture();
        else                    proc.startCapture();
    };
    clearLoopButton.onClick = [this] { proc.clearLoop(); };

    playButton.setClickingTogglesState (false);
    playButton.setTooltip ("Hear the loop, your samples at the hits, or both (pick below). It starts from the playhead: "
                           "click the waveform to move it. Space also works. "
                           "While it plays it replaces what's coming in on the track.");
    playButton.onClick = [this] { proc.setPreviewPlaying (! proc.isPreviewPlaying()); };
    previewSource.addItemList ({ "Original loop", "Your samples (MIDI)", "Both" }, 1);
    previewSource.setTooltip ("What Play plays: the loop, your samples at the detected hits and velocities, or both together to check they line up.");
    previewSource.onChange = [this] { pushSettings(); };
    addAndMakeVisible (previewSource);

    // ---- detection controls
    auto setupKnob = [this] (juce::Slider& s, double lo, double hi, double step, double def, const juce::String& tip)
    {
        s.setRange (lo, hi, step);
        s.setDoubleClickReturnValue (true, def);
        s.setTooltip (tip);
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 18);
        s.onValueChange = [this] { if (! updatingControls) pushSettings(); };
        addAndMakeVisible (s);
    };
    setupKnob (sensitivity, 0.0, 100.0, 1.0, 50.0, "How quiet a hit can be and still count. Up catches ghost notes and soft hats; down keeps only clear hits.");
    sensitivity.textFromValueFunction = [] (double v) { return juce::String ((int) v) + "%"; };
    setupKnob (dynamics, 6.0, 48.0, 1.0, 30.0, "How much quieter (in dB) than a sample's loudest hit a hit must be to reach the bottom of its velocity range. "
                                               "Smaller = more even velocities.");
    dynamics.textFromValueFunction = [] (double v) { return juce::String ((int) v) + " dB"; };
    setupKnob (strength, 0.0, 100.0, 1.0, 100.0, "How far hits move onto the grid. 100% = exactly on the grid, lower keeps some of the drummer's feel.");
    strength.textFromValueFunction = [] (double v) { return juce::String ((int) v) + "%"; };
    for (auto* s : { &sensitivity, &dynamics, &strength })
        s->valueFromTextFunction = [] (const juce::String& t) { return t.retainCharacters ("0123456789.").getDoubleValue(); };

    quantise.addItem ("Off (exact timing)", 1);
    quantise.addItem ("1/8", 3);
    quantise.addItem ("1/8 triplet", 4);
    quantise.addItem ("1/16", 5);
    quantise.addItem ("1/16 triplet", 7);
    quantise.addItem ("1/32", 9);
    quantise.onChange = [this] { if (! updatingControls) pushSettings(); };
    addAndMakeVisible (quantise);

    tempoMode.addItemList ({ "From the loop (Warp on)", "Ableton's tempo (Warp off)", "Type it" }, 1);
    tempoMode.setTooltip ("How the MIDI lines up with the audio in Ableton.\n"
                          "From the loop: HitTrace finds the loop's tempo. Use it when the audio clip is warped (Warp on), "
                          "so the MIDI follows the beat at any song tempo.\n"
                          "Ableton's tempo: use when the audio clip is NOT warped. The MIDI then sits exactly under the audio at the song's tempo.\n"
                          "Type it: you know the loop's tempo.");
    tempoMode.onChange = [this] { if (! updatingControls) pushSettings(); };
    addAndMakeVisible (tempoMode);
    bpmEdit.setInputRestrictions (6, "0123456789.");
    bpmEdit.setJustification (juce::Justification::centred);
    bpmEdit.onReturnKey = [this] { setTempo (bpmEdit.getText().getDoubleValue()); };
    bpmEdit.onFocusLost = [this] { if (proc.getSettings().tempoMode == 2) setTempo (bpmEdit.getText().getDoubleValue()); };
    addAndMakeVisible (bpmEdit);

    otherInstruments.setTooltip ("Turn on for full mixes or stems with bass, keys or vocals in them. Slower, but stops those sounds turning into drums.");
    firstHit.setTooltip ("Skip a short silence at the start of the file, so the first hit lands on beat 1. "
                         "Leave it off when you drop the MIDI next to the audio clip: then both start at the same point.");
    otherInstruments.onClick = [this] { pushSettings(); };
    firstHit.onClick = [this] { pushSettings(); };
    addAndMakeVisible (otherInstruments);
    addAndMakeVisible (firstHit);

    // ---- output
    dragMidi.disabledHint = "find some hits first";
    dragMidi.onDrag = [this] (juce::Component* src)
    {
        const auto f = proc.writeMidiToTemp();
        if (f.existsAsFile())
            juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, src);
    };
    addAndMakeVisible (dragMidi);
    dragMidi.enabledHint = "onto a MIDI track";

    dragAudio.disabledHint = "find some hits first";
    auto audioHint = [this] { dragAudio.enabledHint = audioStems ? "one file per drum (click to change)" : "your samples, one mix (click to change)"; dragAudio.repaint(); };
    audioHint();
    dragAudio.onClick = [this, audioHint]
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Drag audio as");
        m.addItem ("One mix of all drums", true, ! audioStems, [this, audioHint] { audioStems = false; audioHint(); });
        m.addItem ("One file per drum (stems)", true, audioStems, [this, audioHint] { audioStems = true; audioHint(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&dragAudio));
    };
    dragAudio.onDrag = [this] (juce::Component* src)
    {
        const auto files = proc.renderAudioToTemp (audioStems);
        if (! files.isEmpty())
            juce::DragAndDropContainer::performExternalDragDropOfFiles (files, false, src);
    };
    addAndMakeVisible (dragAudio);

    // ---- timeline fixes
    timeline.onRemove = [this] (double sec, int lane) { proc.removeHit (sec, lane); };
    timeline.onAdd = [this] (double sec, int lane, int vel) { proc.addHit (sec, lane, vel); proc.auditionLane (lane, vel / 127.0f); };
    timeline.onVelocity = [this] (double sec, int lane, int vel) { proc.setHitVelocity (sec, lane, vel); };
    timeline.onMoveLane = [this] (double sec, int lane, int newLane, int vel) { proc.moveHitToLane (sec, lane, newLane, vel); };
    timeline.onAudition = [this] (int lane, float gain) { if (! proc.isPreviewPlaying()) proc.auditionLane (lane, gain); };
    timeline.onSeek = [this] (double sec) { proc.seekPreview (sec); lastPlayhead = -1.0; };
    timeline.onSection = [this] (double a, double b) { proc.setSection (a, b); };
    for (int l = 0; l < gv::numLanes; ++l) timeline.allLanes.push_back (l);
    timeline.onHearAlone = [this] (double sec) { proc.hearAloneAt (sec); };
    timeline.onHearInLoop = [this] (double sec) { proc.playLoopAt (sec); };
    timeline.onPickSound = [this] (double sec, int lane)
    {
        if (auto err = proc.pickSoundAt (sec, lane); err.isNotEmpty()) { showError (err); return; }
        proc.auditionLong ((int) proc.getSamples().size() - 1);
        if (lane >= 0)
        {
            selectedLane = lane;
            for (int p = 0; p < (int) KitView::pieces().size(); ++p)
            {
                const auto& ls = KitView::pieces()[(size_t) p].lanes;
                if (std::find (ls.begin(), ls.end(), lane) != ls.end()) { selectedPiece = p; break; }
            }
        }
        else selectedPiece = KitView::ignorePiece;
        refreshDrumPanel();
    };
    setWantsKeyboardFocus (true);

    saveMidiButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Save MIDI", startFolder (juce::File::userDocumentsDirectory).getChildFile (proc.midiName() + ".mid"), "*.mid");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f == juce::File()) return;
            proc.lastFolder = f.getParentDirectory();
            if (! proc.writeMidi (f.withFileExtension ("mid"))) showError ("Couldn't write the MIDI file.");
        });
    };

    mapBox.setTooltip ("Which drum plugin the MIDI is for. Notes follow that plugin's map (import maps from GrooveVault, Cubase .drm, or a text list).");
    mapBox.onChange = [this]
    {
        if (updatingControls) return;
        if (mapBox.getSelectedId() == importMapId)
        {
            refreshControls();
            chooseFiles ("Import a drum map", false, [this] (const juce::Array<juce::File>& fs)
            {
                if (! fs.isEmpty())
                    if (auto err = proc.importMap (fs[0]); err.isNotEmpty()) showError (err);
            });
            return;
        }
        pushSettings();
    };
    addAndMakeVisible (mapBox);
    helpButton.onClick = [this] { showHelp(); };

    proc.addChangeListener (this);
    sendLookAndFeelChange();
    refresh();
    startTimerHz (30);
}

HitTraceEditor::~HitTraceEditor()
{
    proc.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

// ============================================================================ layout
void HitTraceEditor::resized()
{
    auto b = getLocalBounds();
    headerArea = b.removeFromTop (56);
    {
        auto h = headerArea.reduced (14, 12);
        helpButton.setBounds (h.removeFromRight (32));
        h.removeFromRight (8);
        mapBox.setBounds (h.removeFromRight (250));
    }
    b.reduce (8, 0);
    b.removeFromBottom (8);

    auto main = b.removeFromTop (440);
    bin.setBounds (main.removeFromLeft (260));
    main.removeFromLeft (8);
    drum.setBounds (main.removeFromRight (300));
    main.removeFromRight (8);
    kit.setBounds (main);

    b.removeFromTop (8);
    controlsArea = b.removeFromRight (412);
    b.removeFromRight (8);
    loopHeader = b.removeFromTop (34);
    {
        auto h = loopHeader;
        clearLoopButton.setBounds (h.removeFromRight (56).reduced (0, 3));
        h.removeFromRight (6);
        captureButton.setBounds (h.removeFromRight (136).reduced (0, 3));
        h.removeFromRight (6);
        loadLoopButton.setBounds (h.removeFromRight (86).reduced (0, 3));
        h.removeFromRight (6);
        findSoundsButton.setBounds (h.removeFromRight (140).reduced (0, 3));
        h.removeFromRight (6);
        undoButton.setBounds (h.removeFromRight (56).reduced (0, 3));
    }
    statusArea = b.removeFromBottom (20);
    b.removeFromTop (4);
    b.removeFromBottom (2);
    timeline.setBounds (b);

    auto c = controlsArea.reduced (12, 10);
    auto knobs = c.removeFromTop (104);
    auto right = knobs.removeFromRight (156);
    knobs.removeFromTop (16);
    const int kw = knobs.getWidth() / 3;
    sensitivity.setBounds (knobs.removeFromLeft (kw));
    dynamics.setBounds (knobs.removeFromLeft (kw));
    strength.setBounds (knobs);
    right.removeFromTop (14);
    quantise.setBounds (right.removeFromTop (26));
    right.removeFromTop (18);
    tempoMode.setBounds (right.removeFromTop (26));

    c.removeFromTop (6);
    auto tempoRow = c.removeFromTop (26);
    tempoRow.removeFromLeft (44);   // "BPM" label
    bpmEdit.setBounds (tempoRow.removeFromLeft (60));
    tempoRow.removeFromLeft (4);
    halfButton.setBounds (tempoRow.removeFromLeft (30));
    tempoRow.removeFromLeft (4);
    doubleButton.setBounds (tempoRow.removeFromLeft (30));
    tempoRow.removeFromLeft (12);
    firstHit.setBounds (tempoRow);
    c.removeFromTop (4);
    otherInstruments.setBounds (c.removeFromTop (24));
    c.removeFromTop (8);
    auto prev = c.removeFromTop (30);
    playButton.setBounds (prev.removeFromLeft (70));
    prev.removeFromLeft (6);
    previewSource.setBounds (prev.removeFromLeft (170));
    prev.removeFromLeft (6);
    saveMidiButton.setBounds (prev);
    c.removeFromTop (8);
    dragAudio.setBounds (c.removeFromRight ((c.getWidth() - 8) / 2));
    c.removeFromRight (8);
    dragMidi.setBounds (c);
}

void HitTraceEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg0);

    // header
    g.setColour (theme::bg1);
    g.fillRect (headerArea);
    g.setColour (theme::line);
    g.drawHorizontalLine (headerArea.getBottom() - 1, 0.0f, (float) getWidth());
    theme::drawLockup (g, headerArea.reduced (16, 10).toFloat().withWidth (220.0f), "Hit", "Trace");
    g.setColour (theme::text3);
    g.setFont (theme::font (12.0f));
    g.drawText ("drum audio to MIDI, from your own samples", headerArea.withTrimmedLeft (160).withWidth (320), juce::Justification::centredLeft);
    g.setFont (theme::label());
    g.drawText ("MIDI FOR", mapBox.getBounds().translated (-70, 0).withWidth (64), juce::Justification::centredRight);

    // loop header
    auto lh = loopHeader.withRight (undoButton.getX() - 8);
    g.setColour (theme::text3);
    g.setFont (theme::label());
    g.drawText ("LOOP", lh.removeFromLeft (44), juce::Justification::centredLeft);
    const auto* loop = proc.getLoop();
    g.setColour (theme::text);
    g.setFont (theme::font (13.0f, true));
    juce::String loopText = loop != nullptr ? loop->name + "   " + juce::String (loop->seconds(), 1) + " s" : juce::String ("none loaded");
    if (proc.isCapturing())
        loopText = proc.isWaitingForPlay() ? "Waiting for Ableton to play..." : "Recording " + juce::String (proc.capturedSeconds(), 1) + " s";
    g.drawText (loopText, lh, juce::Justification::centredLeft, true);

    // status line under the timeline
    g.setColour (proc.isAnalysing() ? theme::sig : theme::text2);
    g.setFont (theme::font (12.0f));
    juce::String statusText = proc.getStatus();
    if (proc.soundWanted() && proc.msSinceAudio() > 600)
    {
        // Nothing can be heard: the host isn't running this plugin's audio at all.
        g.setColour (theme::brand);
        statusText = juce::JUCEApplicationBase::isStandaloneApp()
                   ? "No sound: open Options > Audio/MIDI Settings and pick an output device."
                   : "No sound: Ableton isn't running HitTrace. Put it on an audio track (not frozen, device on) and set the track's Monitor to In.";
    }
    g.drawText (statusText, statusArea.withTrimmedLeft (4), juce::Justification::centredLeft, true);

    // controls panel
    g.setColour (theme::bg1);
    g.fillRoundedRectangle (controlsArea.toFloat(), 8.0f);
    g.setColour (theme::line);
    g.drawRoundedRectangle (controlsArea.toFloat().reduced (0.5f), 8.0f, 1.0f);
    g.setColour (theme::text3);
    g.setFont (theme::label());
    for (auto* s : { &sensitivity, &dynamics, &strength })
    {
        const auto name = s == &sensitivity ? "SENSITIVITY" : s == &dynamics ? "DYNAMICS" : "STRENGTH";
        g.drawText (name, s->getBounds().withY (s->getY() - 16).withHeight (14), juce::Justification::centred);
    }
    g.drawText ("QUANTISE", quantise.getBounds().withY (quantise.getY() - 14).withHeight (12), juce::Justification::centredLeft);
    juce::String tempo = "TEMPO";
    if (proc.hasResult()) tempo << "   " << juce::String (proc.getClip().bpm, 1) << (proc.getClip().bpmDetected ? " found" : "") << ", "
                                << proc.getClip().bars << (proc.getClip().bars == 1 ? " bar" : " bars");
    g.drawText (tempo, tempoMode.getBounds().withY (tempoMode.getY() - 14).withHeight (12).withWidth (200), juce::Justification::centredLeft);

    g.drawText ("BPM", bpmEdit.getBounds().translated (-44, 0).withWidth (40), juce::Justification::centredLeft);
}

// ============================================================================ refresh
void HitTraceEditor::changeListenerCallback (juce::ChangeBroadcaster*) { refresh(); }

void HitTraceEditor::refresh()
{
    std::vector<SampleBin::Row> rows;
    for (auto& s : proc.getSamples())
        rows.push_back ({ s->name, s->lane, s->lane >= 0 ? laneLabel (s->lane) : (s->lane == laneIgnore ? "Ignore" : "Drag onto a drum") });
    bin.setRows (std::move (rows));
    kit.repaint();
    refreshDrumPanel();
    refreshControls();

    const auto* loop = proc.getLoop();
    if (loop != shownLoop || (loop != nullptr && loop->name != shownLoopName))
    {
        shownLoop = loop;
        shownLoopName = loop != nullptr ? loop->name : juce::String();
        timeline.setAudio (loop != nullptr ? &loop->mono : nullptr, loop != nullptr ? loop->mono.size() / analysisRate : 0.0);
        timeline.setOnsets (proc.onsetTimes());
        // Drum audio in, MIDI out: with no samples on the kit yet, find the drums in the loop straight away.
        if (loop != nullptr && proc.getSamples().empty() && ! proc.isCapturing())
        {
            juce::Component::SafePointer<HitTraceEditor> safe (this);
            juce::MessageManager::callAsync ([safe]
            {
                if (safe != nullptr && safe->proc.getLoop() != nullptr && safe->proc.getSamples().empty())
                    safe->proc.findSoundsInLoop();
            });
        }
    }
    std::vector<int> kitLanes;
    for (auto& smp : proc.getSamples()) if (smp->lane >= 0) kitLanes.push_back (smp->lane);
    timeline.setClip (proc.getClip(), kitLanes, proc.getSettings().grid, [] (int lane) { return laneShort (lane); });
    timeline.setBusy (proc.isAnalysing(), "Finding your samples in the loop...");
    timeline.setSection (proc.hasSection() ? proc.sectionStart() : 0.0, proc.hasSection() ? proc.sectionEnd() : 0.0);
    timeline.setEmptyText (proc.isCapturing() ? "Recording this track... press Stop when you're done"
                                              : "Drag drum audio here (a loop or stem, straight from Ableton) and it becomes drum MIDI. "
                                                "Or put HitTrace on the drum track and press Capture");

    dragMidi.setEnabledState (! proc.getClip().notes.empty() && ! proc.isAnalysing());
    dragAudio.setEnabledState (! proc.getClip().notes.empty() && ! proc.isAnalysing());
    undoButton.setEnabled (proc.canUndo());
    findSoundsButton.setEnabled (proc.getLoop() != nullptr && ! proc.isCapturing());
    halfButton.setEnabled (proc.hasResult());
    doubleButton.setEnabled (proc.hasResult());
    saveMidiButton.setEnabled (! proc.getClip().notes.empty());
    captureButton.setButtonText (proc.isCapturing() ? "Stop capture" : "Capture from track");
    captureButton.setToggleState (proc.isCapturing(), juce::dontSendNotification);
    playButton.setButtonText (proc.isPreviewPlaying() ? "Stop" : "Play");
    playButton.setToggleState (proc.isPreviewPlaying(), juce::dontSendNotification);
    playButton.setEnabled (proc.getLoop() != nullptr);
    clearLoopButton.setEnabled (proc.getLoop() != nullptr);
    repaint();
}

void HitTraceEditor::selectPiece (int piece)
{
    selectedPiece = piece;
    kit.setSelected (piece);
    refreshDrumPanel();
}

void HitTraceEditor::refreshDrumPanel()
{
    if (selectedPiece < 0) { drum.clear(); bin.setHighlightLane (-100); return; }

    DrumPanel::State st;
    std::vector<int> lanes;
    if (selectedPiece == KitView::ignorePiece)
    {
        st.title = "Not a drum";
        st.isIgnore = true;
        lanes = { laneIgnore };
    }
    else
    {
        const auto& p = KitView::pieces()[(size_t) selectedPiece];
        st.title = p.name;
        lanes = p.lanes;
    }

    if (std::find (lanes.begin(), lanes.end(), selectedLane) == lanes.end())
    {
        selectedLane = lanes.front();
        for (int l : lanes)
            if (! proc.samplesOnLane (l).empty()) { selectedLane = l; break; }
    }
    st.lane = selectedLane;
    if (! st.isIgnore)
        for (int l : lanes)
        {
            st.lanes.push_back ({ l, laneShort (l).replace ("Hat ", "").replace ("Snare ", "") });
            st.laneCounts.push_back ((int) proc.samplesOnLane (l).size());
        }
    for (int i : proc.samplesOnLane (selectedLane))
    {
        const auto& s = *proc.getSamples()[(size_t) i];
        DrumPanel::SampleInfo info { i, s.name, s.velLo, s.velHi };
        info.examples = (int) s.examples.size();
        info.exampleIndex = s.exampleIndex;
        info.sensitivity = s.sensitivity;
        info.fromLoop = ! s.examples.empty();
        for (auto& n : proc.getClip().notes) if (n.sample == i && n.drum == s.lane) ++info.hits;
        st.samples.push_back (info);
    }
    if (selectedLane >= 0)
    {
        st.laneSensitivity = proc.getSettings().laneSensitivity[(size_t) selectedLane];
        const int note = proc.outputNoteFor (selectedLane);
        st.noteText = note >= 0 ? gv::noteName (note) : "not in this map";
        st.hits = proc.hitsOnLane (selectedLane);
    }
    drum.show (st);
    bin.setHighlightLane (selectedLane);
}

void HitTraceEditor::refreshControls()
{
    const juce::ScopedValueSetter<bool> svs (updatingControls, true);
    const auto& s = proc.getSettings();
    sensitivity.setValue (s.sensitivity * 100.0, juce::dontSendNotification);
    dynamics.setValue (s.dynamicsDb, juce::dontSendNotification);
    strength.setValue (s.strength * 100.0, juce::dontSendNotification);
    quantise.setSelectedId (s.grid + 1, juce::dontSendNotification);
    strength.setEnabled (s.grid > 0);
    tempoMode.setSelectedId (s.tempoMode + 1, juce::dontSendNotification);
    if (! bpmEdit.hasKeyboardFocus (true))
        bpmEdit.setText (s.tempoMode == 2 ? juce::String (s.manualBpm, 1) : (proc.hasResult() ? juce::String (proc.getClip().bpm, 1) : "-"),
                         juce::dontSendNotification);
    bpmEdit.setEnabled (true);
    bpmEdit.setTooltip ("The tempo the MIDI uses. Type a tempo to set it yourself.");
    otherInstruments.setToggleState (s.otherInstruments, juce::dontSendNotification);
    firstHit.setToggleState (s.startAtFirstHit, juce::dontSendNotification);
    previewSource.setSelectedId (s.previewSource + 1, juce::dontSendNotification);

    mapBox.clear (juce::dontSendNotification);
    const auto& maps = proc.getMaps();
    for (size_t i = 0; i < maps.size(); ++i)
        mapBox.addItem (maps[i].name, (int) i + 1);
    mapBox.addSeparator();
    mapBox.addItem ("Import drum map...", importMapId);
    mapBox.setSelectedId (s.mapIndex + 1, juce::dontSendNotification);
}

void HitTraceEditor::pushSettings()
{
    if (updatingControls) return;
    auto s = proc.getSettings();
    s.sensitivity = (float) sensitivity.getValue() / 100.0f;
    s.dynamicsDb = (float) dynamics.getValue();
    s.strength = (float) strength.getValue() / 100.0f;
    s.grid = juce::jmax (0, quantise.getSelectedId() - 1);
    s.tempoMode = juce::jmax (0, tempoMode.getSelectedId() - 1);
    const double typed = bpmEdit.getText().getDoubleValue();
    if (s.tempoMode == 2 && typed >= 30.0 && typed <= 300.0) s.manualBpm = typed;
    s.otherInstruments = otherInstruments.getToggleState();
    s.startAtFirstHit = firstHit.getToggleState();
    s.previewSource = juce::jmax (0, previewSource.getSelectedId() - 1);
    if (mapBox.getSelectedId() > 0 && mapBox.getSelectedId() != importMapId) s.mapIndex = mapBox.getSelectedId() - 1;
    proc.setSettings (s);
}

void HitTraceEditor::timerCallback()
{
    bin.fadeFlashes();
    if (proc.isPreviewPlaying())
    {
        const double ph = proc.previewSeconds();
        const auto& clip = proc.getClip();
        // light up every drum and sample as it's heard
        auto flashBetween = [&] (double from, double to)
        {
            for (auto& n : clip.notes)
            {
                const double t = clip.beatToSeconds (n.beat);
                if (t >= from && t < to)
                {
                    kit.flashLane (n.drum, (float) n.velocity / 127.0f);
                    bin.flashSample (n.sample, (float) n.velocity / 127.0f);
                }
            }
        };
        if (lastPlayhead >= 0.0)
        {
            if (ph >= lastPlayhead) flashBetween (lastPlayhead, ph);
            else { flashBetween (lastPlayhead, proc.sectionEnd()); flashBetween (proc.sectionStart(), ph); }   // looped round
        }
        lastPlayhead = ph;
        timeline.setPlayhead (ph, true);
    }
    else
    {
        lastPlayhead = -1.0;
        timeline.setPlayhead (proc.getLoop() != nullptr ? proc.cueSeconds() : -1.0, false);
    }

    if (proc.isCapturing())
        repaint (loopHeader);
    if (proc.soundWanted())
        repaint (statusArea);
}

// ============================================================================ files
HitTraceEditor::DropTarget HitTraceEditor::targetAt (juce::Point<int> p, int* piece) const
{
    if (kit.getBounds().contains (p))
    {
        const int pc = kit.pieceAt (kit.getLocalPoint (this, p).toFloat());
        if (piece) *piece = pc;
        return pc >= 0 ? DropTarget::Kit : DropTarget::Samples;
    }
    if (timeline.getBounds().contains (p) || loopHeader.contains (p)) return DropTarget::Loop;
    if (bin.getBounds().contains (p) || drum.getBounds().contains (p)) return DropTarget::Samples;
    return DropTarget::None;
}

bool HitTraceEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (proc.getFormats().findFormatForFileExtension (juce::File (f).getFileExtension()) != nullptr) return true;
    return false;
}

void HitTraceEditor::fileDragMove (const juce::StringArray&, int x, int y)
{
    int piece = -1;
    hoverTarget = targetAt ({ x, y }, &piece);
    kit.setFileHover (hoverTarget == DropTarget::Kit ? piece : -1);
    bin.fileHover = hoverTarget == DropTarget::Samples;
    timeline.fileHover = hoverTarget == DropTarget::Loop;
    bin.repaint();
    timeline.repaint();
}

void HitTraceEditor::fileDragExit (const juce::StringArray&)
{
    hoverTarget = DropTarget::None;
    kit.setFileHover (-1);
    bin.fileHover = timeline.fileHover = false;
    bin.repaint();
    timeline.repaint();
}

void HitTraceEditor::filesDropped (const juce::StringArray& files, int x, int y)
{
    fileDragExit (files);
    int piece = -1;
    auto target = targetAt ({ x, y }, &piece);

    if (target == DropTarget::None)
    {
        // Somewhere else: one long file is a loop, short ones are samples.
        target = DropTarget::Samples;
        if (files.size() == 1)
            if (std::unique_ptr<juce::AudioFormatReader> r (proc.getFormats().createReaderFor (juce::File (files[0]))); r != nullptr)
                if (r->lengthInSamples > r->sampleRate * 3.0) target = DropTarget::Loop;
    }

    if (target == DropTarget::Loop)
    {
        if (auto err = proc.loadLoopFile (juce::File (files[0])); err.isNotEmpty()) showError (err);
        return;
    }
    if (target == DropTarget::Kit)
    {
        selectPiece (piece);
        kit.chooseLane (piece, [this, files] (int lane) { selectedLane = lane; addSamples (files, lane); });
        return;
    }
    addSamples (files, laneNone);
}

void HitTraceEditor::addSamples (const juce::StringArray& files, int lane)
{
    juce::StringArray errors;
    for (auto& f : files)
        if (auto err = proc.addSampleFile (juce::File (f), lane); err.isNotEmpty()) errors.add (err);
    if (lane != laneNone)
    {
        selectedLane = lane;
        selectPiece (KitView::pieceForLane (lane));
    }
    if (! errors.isEmpty()) showError (errors.joinIntoString ("\n"));
}

void HitTraceEditor::chooseFiles (const juce::String& title, bool multiple, std::function<void (const juce::Array<juce::File>&)> then)
{
    chooser = std::make_unique<juce::FileChooser> (title, startFolder (juce::File::userMusicDirectory),
                                                   proc.getFormats().getWildcardForAllFormats() + ";*.gvmap;*.drm;*.txt;*.csv");
    auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    if (multiple) flags |= juce::FileBrowserComponent::canSelectMultipleItems;
    chooser->launchAsync (flags, [then] (const juce::FileChooser& fc) { then (fc.getResults()); });
}

juce::File HitTraceEditor::startFolder (juce::File::SpecialLocationType fallback) const
{
    return proc.lastFolder.isDirectory() ? proc.lastFolder : juce::File::getSpecialLocation (fallback);
}

void HitTraceEditor::setTempo (double bpm)
{
    if (bpm < 30.0 || bpm > 300.0) { refreshControls(); return; }
    auto s = proc.getSettings();
    s.tempoMode = 2;
    s.manualBpm = bpm;
    proc.setSettings (s);
}

bool HitTraceEditor::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::spaceKey)
    {
        if (proc.getLoop() != nullptr) proc.setPreviewPlaying (! proc.isPreviewPlaying());
        return true;
    }
    if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0))
    {
        proc.undoEdit();
        return true;
    }
    return false;
}

void HitTraceEditor::checkHits (int sampleIndex)
{
    const auto& ss = proc.getSamples();
    if (! juce::isPositiveAndBelow (sampleIndex, (int) ss.size())) return;
    const int lane = ss[(size_t) sampleIndex]->lane;
    auto r = std::make_unique<HitReviewer>();
    r->sampleName = ss[(size_t) sampleIndex]->name;
    for (int l = 0; l < gv::numLanes; ++l)
        if (l != lane) r->lanes.push_back ({ l, gv::laneName ((gv::Lane) l) });
    r->getHits = [this, sampleIndex, lane]
    {
        std::vector<HitReviewer::HitRef> out;
        for (auto& n : proc.getClip().notes)
            if (n.sample == sampleIndex && n.drum == lane) out.push_back ({ n.seconds, n.velocity });
        std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.seconds < b.seconds; });
        return out;
    };
    r->onShow = [this] (double sec) { timeline.highlightHit (sec); proc.seekPreview (sec); };
    r->onHearInLoop = [this] (double sec) { proc.playLoopAt (sec); };
    r->onHearAlone = [this] (double sec) { proc.hearAloneAt (sec); };
    // edits re-pick straight away, so the reviewer can read the new hits back
    r->onRemove = [this, lane] (double sec, int) { proc.removeHit (sec, lane); };
    r->onMove = [this, lane] (double sec, int vel, int newLane) { proc.moveHitToLane (sec, lane, newLane, vel); };
    r->start();
    juce::CallOutBox::launchAsynchronously (std::move (r), drum.getScreenBounds().withHeight (40).translated (0, 60)
                                                                .withX (drum.getScreenX()).withWidth (20), nullptr);
}

void HitTraceEditor::showError (const juce::String& text)
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "HitTrace", text);
}

void HitTraceEditor::showHelp()
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "How HitTrace works",
        "1. Load the one-shots that are in your loop (the same kick, snare, hats...) and drag each onto its drum on the kit. "
        "Hats, snare and ride ask which sound it is (closed / open, head / rim...). No one-shots? Load the loop and press "
        "'Find sounds in loop': HitTrace cuts a clean example of each drum out of the recording and puts it on the kit.\n\n"
        "2. Two or more samples on one drum? Click the drum and give each one a velocity range, e.g. soft snare 1-69, hard snare 70-127.\n\n"
        "3. Drag the drum loop or stem onto the timeline (straight from Ableton works), or put HitTrace on the drum track, press Capture, then play.\n\n"
        "4. HitTrace finds each sample's sound in the loop, even when hits overlap, and turns the hits into MIDI. "
        "Velocity comes from how loud each hit was. Pale hits are ones it's less sure of.\n\n"
        "5. Fix anything it got wrong on the timeline: double-click to add or remove a hit, drag a hit up or down for velocity, "
        "right-click to move it to another drum. Ctrl+Z undoes. Your fixes stay when you change Sensitivity.\n\n"
        "6. Press Play (or Space) to hear it, then drag the MIDI onto a MIDI track, or DRAG AUDIO for your samples as audio "
        "(click it to choose one mix or one file per drum).\n\n"
        "Lining up in Ableton: if the audio clip is warped (Warp on), use Tempo 'From the loop'. If it isn't warped, use "
        "'Ableton's tempo'. Drop the MIDI at the same bar as the audio clip. Captured audio tells you which bar.\n\n"
        "Sounds in the loop that aren't drums (bass, vocal) can go on 'Not a drum' so they don't become MIDI.");
}
