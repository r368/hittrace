#pragma once

#include "PluginProcessor.h"
#include "ui/Theme.h"
#include "ui/KitView.h"
#include "ui/SampleBin.h"
#include "ui/DrumPanel.h"
#include "ui/HitTimeline.h"
#include "ui/DragButton.h"

class HitTraceEditor final : public juce::AudioProcessorEditor,
                             public juce::DragAndDropContainer,
                             public juce::FileDragAndDropTarget,
                             private juce::ChangeListener,
                             private juce::Timer
{
public:
    explicit HitTraceEditor (HitTraceProcessor&);
    ~HitTraceEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    enum class DropTarget { None, Samples, Kit, Loop };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void refresh();
    void refreshDrumPanel();
    void checkHits (int sampleIndex);
    void refreshControls();
    void pushSettings();
    DropTarget targetAt (juce::Point<int> p, int* piece = nullptr) const;
    void addSamples (const juce::StringArray& files, int lane);
    void showError (const juce::String& text);
    void chooseFiles (const juce::String& title, bool multiple, std::function<void (const juce::Array<juce::File>&)> then);
    void showHelp();
    void selectPiece (int piece);
    juce::File startFolder (juce::File::SpecialLocationType fallback) const;
    void setTempo (double bpm);

    HitTraceProcessor& proc;
    ht::theme::LookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 600 };

    ht::SampleBin bin;
    ht::KitView kit;
    ht::DrumPanel drum;
    ht::HitTimeline timeline;

    juce::TextButton loadLoopButton { "Load loop" }, captureButton { "Capture from track" }, clearLoopButton { "Clear" };
    juce::TextButton playButton { "Play" }, saveMidiButton { "Save MIDI" }, helpButton { "?" };
    juce::TextButton findSoundsButton { "Find sounds in loop" }, undoButton { "Undo" };
    juce::TextButton halfButton { juce::String::fromUTF8 ("\xc2\xbd") }, doubleButton { juce::String::fromUTF8 ("\xc3\x97" "2") };
    juce::ComboBox previewSource, quantise, tempoMode, mapBox;
    juce::TextEditor bpmEdit;
    juce::Slider sensitivity { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
    juce::Slider dynamics    { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
    juce::Slider strength    { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
    juce::ToggleButton otherInstruments { "Loop has other instruments" }, firstHit { "Beat 1 at first hit" };
    ht::DragButton dragMidi { "DRAG MIDI" }, dragAudio { "DRAG AUDIO" };
    bool audioStems = false;

    std::unique_ptr<juce::FileChooser> chooser;
    int selectedPiece = -1;
    int selectedLane = -1;
    const ht::LoopAudio* shownLoop = nullptr;
    juce::String shownLoopName;
    double lastPlayhead = -1.0;
    bool updatingControls = false;
    DropTarget hoverTarget = DropTarget::None;

    juce::Rectangle<int> headerArea, loopHeader, controlsArea, statusArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HitTraceEditor)
};
