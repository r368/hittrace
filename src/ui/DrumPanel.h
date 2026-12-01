#pragma once

#include "Theme.h"
#include <functional>

namespace ht
{
    // Settings for the drum selected on the kit: its samples, their velocity ranges,
    // its own sensitivity and the MIDI note it writes.
    class DrumPanel final : public juce::Component
    {
    public:
        struct SampleInfo
        {
            int index; juce::String name; int lo, hi;
            int examples = 0, exampleIndex = 0;   // other hits of this sound in the loop (cut-out samples)
            float sensitivity = 0.0f;             // this sample's own match offset
            int hits = 0;                         // hits it got
            bool fromLoop = false;
        };

        struct State
        {
            juce::String title;
            bool isIgnore = false;
            std::vector<std::pair<int, juce::String>> lanes;   // articulation tabs (lane, name)
            std::vector<int> laneCounts;                        // samples per tab
            int lane = -1;                                      // current tab
            std::vector<SampleInfo> samples;
            float laneSensitivity = 0.0f;
            juce::String noteText;
            int hits = 0;
        };

        DrumPanel();
        ~DrumPanel() override;
        void show (const State& s);
        void clear();

        std::function<void (int lane)> onLaneTab, onAddToLane;
        std::function<void (int sampleIndex, int lo, int hi)> onRange;
        std::function<void (int sampleIndex)> onPlay, onUnassign;
        std::function<void (int lane, float value)> onLaneSensitivity;
        std::function<void (int sampleIndex)> onPlayInLoop, onCheckHits;
        std::function<void (int sampleIndex, int step)> onStepExample;
        std::function<void (int sampleIndex, float value)> onSampleSensitivity;

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        class Row;
        State state;
        bool hasState = false;
        juce::OwnedArray<juce::TextButton> tabs;
        juce::OwnedArray<Row> rows;
        juce::Viewport rowView;
        juce::Component rowHolder;
        juce::Slider sens { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::TextButton addButton { "Add sample to this drum" };
        int infoY = 0;
    };
}
