#pragma once

#include "Theme.h"
#include <functional>

namespace ht
{
    // Every loaded one-shot. Drag a row onto the kit to assign it.
    class SampleBin final : public juce::Component
    {
    public:
        struct Row { juce::String name; int lane; juce::String laneText; };

        SampleBin();

        void setRows (std::vector<Row> r);
        void setHighlightLane (int lane) { if (highlight != lane) { highlight = lane; repaint(); } }

        std::function<void (int index)> onPlay, onRemove, onClick;
        std::function<void()> onAdd, onSaveKit, onLoadKit, onClear;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { hoverRow = -1; repaint(); }
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override;

        bool fileHover = false;

    private:
        juce::Rectangle<int> listArea() const;
        juce::Rectangle<int> rowBounds (int i) const;
        int rowAt (juce::Point<int> p) const;

        std::vector<Row> rows;
        int highlight = -100, hoverRow = -1, pressedRow = -1, scroll = 0;
        bool dragging = false;
        static constexpr int rowH = 40;
        juce::TextButton addButton { "Add samples" }, saveButton { "Save kit" }, loadButton { "Load kit" }, clearButton { "Clear" };
    };
}
