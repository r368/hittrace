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
        // Light a sample up as it's heard (fades by itself).
        void flashSample (int index, float amount = 1.0f)
        {
            if (! juce::isPositiveAndBelow (index, (int) rows.size())) return;
            if ((int) flash.size() != (int) rows.size()) flash.assign (rows.size(), 0.0f);
            flash[(size_t) index] = std::max (flash[(size_t) index], juce::jlimit (0.35f, 1.0f, amount));
            repaint();
        }
        void fadeFlashes()
        {
            bool any = false;
            for (auto& f : flash) if (f > 0.0f) { f = std::max (0.0f, f - 0.07f); any = true; }
            if (any) repaint();
        }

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
        std::vector<float> flash;
        int highlight = -100, hoverRow = -1, pressedRow = -1, scroll = 0;
        bool dragging = false;
        static constexpr int rowH = 40;
        juce::TextButton addButton { "Add samples" }, saveButton { "Save kit" }, loadButton { "Load kit" }, clearButton { "Clear" };
    };
}
