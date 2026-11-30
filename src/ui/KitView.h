#pragma once

#include "Theme.h"
#include "../maps/DrumMap.h"
#include <functional>

namespace ht
{
    // The drum kit graphic. Drop samples onto a drum to tell HitTrace what they are.
    class KitView final : public juce::Component,
                          public juce::DragAndDropTarget,
                          private juce::Timer
    {
    public:
        struct Piece
        {
            juce::String name;
            std::vector<int> lanes;          // first = main lane, others = articulations
            juce::Rectangle<float> area;     // 0..1 of the component
            enum Shape { Drum, Cymbal, Kick, Pad } shape = Drum;
        };

        KitView();

        static const std::vector<Piece>& pieces();
        static int pieceForLane (int lane);
        static constexpr int ignorePiece = 1000;   // the "not a drum" pad

        int pieceAt (juce::Point<float> p) const;   // -1 if none

        // From the editor
        std::function<int (int lane)> sampleCount;              // samples on a lane
        std::function<int (int lane)> hitCount;                 // hits found for a lane
        std::function<void (int piece)> onSelect;
        std::function<void (int lane)> onAudition;
        std::function<void (int sampleIndex, int lane)> onAssign;
        std::function<void (const juce::StringArray& files, int lane)> onFilesOnLane;

        void setSelected (int piece) { if (selected != piece) { selected = piece; repaint(); } }
        int getSelected() const { return selected; }
        void flashLane (int lane, float amount = 1.0f);

        // Asks which articulation (closed / open hat...) when a piece has several, then calls back.
        void chooseLane (int piece, std::function<void (int lane)> then);

        void setFileHover (int piece) { if (fileHover != piece) { fileHover = piece; repaint(); } }

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }

        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragMove (const SourceDetails&) override;
        void itemDragExit (const SourceDetails&) override { dragHover = -1; repaint(); }
        void itemDropped (const SourceDetails&) override;

    private:
        void timerCallback() override;
        juce::Rectangle<float> areaOf (const Piece& p) const;
        juce::Rectangle<float> ignoreArea() const;
        void drawPiece (juce::Graphics& g, int index, const Piece& p);

        int selected = -1, hover = -1, dragHover = -1, fileHover = -1;
        std::array<float, gv::numLanes> flash {};
    };
}
