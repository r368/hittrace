#pragma once

#include "Theme.h"
#include "../engine/Clip.h"
#include <functional>

namespace ht
{
    // The loop's waveform with the hits HitTrace found underneath, one row per drum.
    // Hits can be fixed by hand: double-click to add or remove, drag up/down for velocity,
    // right-click for more.
    class HitTimeline final : public juce::Component
    {
    public:
        HitTimeline();

        void setAudio (const std::vector<float>* mono, double seconds);
        // lanes: every drum that has a sample (rows are shown even with no hits, so you can add some)
        void setClip (const Clip& c, std::vector<int> lanesToShow, int gridStepsPerBeat, std::function<juce::String (int lane)> laneName);
        // playing: moving line; stopped: where Play will start
        void setPlayhead (double seconds, bool isPlaying)
        {
            if (std::abs (seconds - playhead) > 1.0e-4 || isPlaying != playing)
            {
                // zoomed in and playing: turn the page when the playhead runs off the view
                if (isPlaying && viewLen < duration && seconds >= 0.0 && (seconds > viewStart + viewLen || seconds < viewStart))
                {
                    viewStart = seconds;
                    clampView();
                }
                playhead = seconds; playing = isPlaying; repaint();
            }
        }
        void setBusy (bool b, const juce::String& text) { busy = b; busyText = text; repaint(); }
        void setEmptyText (const juce::String& t) { emptyText = t; repaint(); }
        bool fileHover = false;

        // seconds are always the hit's time in the audio (ClipNote::seconds), never the quantised one
        std::function<void (double seconds, int lane)> onRemove;
        std::function<void (double seconds, int lane, int velocity)> onAdd, onVelocity;
        std::function<void (double seconds, int lane, int newLane, int velocity)> onMoveLane;
        std::function<void (int lane, float gain)> onAudition;
        std::function<void (double seconds)> onSeek;
        std::function<void (double start, double end)> onSection;   // (0, 0) = the whole loop
        void setSection (double start, double end) { if (start != secA || end != secB) { secA = start; secB = end; repaint(); } }

        // picking a sound off the waveform
        void setOnsets (std::vector<double> o) { onsets = std::move (o); repaint(); }
        std::function<void (double seconds)> onHearAlone, onHearInLoop;
        std::function<void (double seconds, int lane)> onPickSound;
        std::vector<int> allLanes;              // every drum you can say a sound is
        void highlightHit (double seconds);     // e.g. the hit being checked

        // zoom: how much of the loop is in view
        void zoomBy (double factor, double aroundSeconds);
        void zoomToFit();
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void mouseMagnify (const juce::MouseEvent&, float scale) override;
        void resized() override;
        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        struct Layout
        {
            juce::Rectangle<float> labels, wave, area, hint;
            float rowH = 0.0f;
        };
        Layout layout() const;
        float xOf (const Layout& l, double sec) const;
        double secondsAt (const Layout& l, float x) const;
        int laneRowAt (const Layout& l, juce::Point<float> p) const;   // index into lanes, or -1
        int noteAt (const Layout& l, juce::Point<float> p) const;      // index into clip.notes, or -1
        double snappedSeconds (double sec) const;
        void showMenu (int note, int row, double sec);
        void showWaveMenu (double sec);
        int hitRegionAt (double sec) const;     // index into onsets of the hit sounding at sec, or -1
        double viewEnd() const { return viewStart + viewLen; }
        void clampView();

        std::vector<float> peaks;   // max abs per 128 samples
        std::vector<float> mono;    // for drawing close up
        std::vector<double> onsets;
        int litHit = -1;            // hit highlighted on the waveform
        double viewStart = 0.0, viewLen = 0.0;
        juce::TextButton zoomOut { "-" }, zoomIn { "+" }, zoomFit { "Fit" };
        double duration = 0.0;
        Clip clip;
        int grid = 4;
        std::vector<int> lanes;
        std::vector<juce::String> laneNames;
        std::function<juce::String (int)> nameOf;
        double playhead = -1.0;
        bool playing = false;
        bool busy = false;
        juce::String busyText, emptyText { "Drop a drum loop or stem here" };

        int selected = -1, hoverNote = -1;
        double secA = 0.0, secB = 0.0;          // section (secB <= secA: whole loop)
        double dragA = -1.0, dragB = -1.0;      // section being dragged on the waveform
        int dragVelocity = -1, dragStartVelocity = 0;
        bool dragging = false;
    };
}
