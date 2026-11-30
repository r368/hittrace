#pragma once

#include "Theme.h"
#include <functional>

namespace ht
{
    // Big button you press and drag onto a DAW track.
    class DragButton final : public juce::Component
    {
    public:
        explicit DragButton (juce::String titleText = "DRAG MIDI") : title (std::move (titleText)) {}

        std::function<void (juce::Component*)> onDrag;
        std::function<void()> onClick;            // a click without dragging
        bool enabled = false;
        juce::String disabledHint { "select a groove first" };
        juce::String enabledHint { "drag onto a track" };
        void setTitle (const juce::String& t) { if (title != t) { title = t; repaint(); } }

        void setEnabledState (bool e) { if (enabled != e) { enabled = e; repaint(); } }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (1.0f);
            g.setColour (enabled ? (hover ? theme::accent.brighter (0.15f) : theme::accent) : theme::panelHi);
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (enabled ? juce::Colours::white : theme::dimText);
            auto top = r.removeFromTop (r.getHeight() * 0.58f);
            g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
            g.drawText (title, top, juce::Justification::centredBottom);
            g.setFont (juce::FontOptions (11.5f));
            g.drawText (enabled ? enabledHint : disabledHint, r.withTrimmedTop (3.0f), juce::Justification::centredTop);
        }

        void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { hover = false; repaint(); }
        void mouseDown (const juce::MouseEvent&) override  { started = false; }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! started && enabled && onClick && e.mouseWasClicked()) onClick();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! enabled || started || e.getDistanceFromDragStart() < 4) return;
            started = true;
            if (onDrag) onDrag (this);
        }

    private:
        juce::String title;
        bool hover = false, started = false;
    };
}
