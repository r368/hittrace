#pragma once

#include "Theme.h"
#include "../engine/Clip.h"

namespace ht
{
    // The loop's waveform with the hits HitTrace found underneath, one row per drum.
    class HitTimeline final : public juce::Component
    {
    public:
        void setAudio (const std::vector<float>* mono, double seconds);
        void setClip (const Clip& c, std::function<juce::String (int lane)> laneName);
        void setPlayhead (double seconds) { if (std::abs (seconds - playhead) > 1.0e-4) { playhead = seconds; repaint(); } }
        void setBusy (bool b, const juce::String& text) { busy = b; busyText = text; repaint(); }
        void setEmptyText (const juce::String& t) { emptyText = t; repaint(); }
        bool fileHover = false;

        void paint (juce::Graphics&) override;

    private:
        std::vector<float> peaks;   // max abs per column block
        double duration = 0.0;
        Clip clip;
        std::vector<int> lanes;
        std::vector<juce::String> laneNames;
        double playhead = -1.0;
        bool busy = false;
        juce::String busyText, emptyText { "Drop a drum loop or stem here" };
    };
}
