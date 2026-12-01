#include "SampleBin.h"

namespace ht
{
    SampleBin::SampleBin()
    {
        for (auto* b : { &addButton, &saveButton, &loadButton, &clearButton })
            addAndMakeVisible (b);
        addButton.setColour (juce::TextButton::buttonColourId, theme::sigDim);
        addButton.onClick   = [this] { if (onAdd) onAdd(); };
        saveButton.onClick  = [this] { if (onSaveKit) onSaveKit(); };
        loadButton.onClick  = [this] { if (onLoadKit) onLoadKit(); };
        clearButton.onClick = [this] { if (onClear) onClear(); };
        addButton.setTooltip ("Load one-shots (WAV, AIFF, FLAC, MP3). You can also drop files anywhere on this panel or straight onto a drum.");
        saveButton.setTooltip ("Save these samples and their drums as a kit file to reuse later.");
        loadButton.setTooltip ("Load a kit file you saved before.");
    }

    void SampleBin::setRows (std::vector<Row> r)
    {
        rows = std::move (r);
        flash.resize (rows.size(), 0.0f);
        scroll = juce::jlimit (0, juce::jmax (0, (int) rows.size() * rowH - listArea().getHeight()), scroll);
        repaint();
    }

    juce::Rectangle<int> SampleBin::listArea() const
    {
        return getLocalBounds().reduced (10).withTrimmedTop (60).withTrimmedBottom (40);
    }

    juce::Rectangle<int> SampleBin::rowBounds (int i) const
    {
        const auto a = listArea();
        return { a.getX(), a.getY() + i * rowH - scroll, a.getWidth(), rowH - 4 };
    }

    int SampleBin::rowAt (juce::Point<int> p) const
    {
        if (! listArea().contains (p)) return -1;
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rowBounds (i).contains (p)) return i;
        return -1;
    }

    void SampleBin::resized()
    {
        auto b = getLocalBounds().reduced (10);
        auto top = b.removeFromTop (54).withTrimmedTop (24);
        addButton.setBounds (top.removeFromTop (28));
        auto bottom = b.removeFromBottom (30);
        const int w = (bottom.getWidth() - 8) / 3;
        saveButton.setBounds (bottom.removeFromLeft (w));
        bottom.removeFromLeft (4);
        loadButton.setBounds (bottom.removeFromLeft (w));
        bottom.removeFromLeft (4);
        clearButton.setBounds (bottom);
    }

    void SampleBin::paint (juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (theme::bg1);
        g.fillRoundedRectangle (b, 8.0f);
        g.setColour (fileHover ? theme::sig : theme::line);
        g.drawRoundedRectangle (b.reduced (0.5f), 8.0f, fileHover ? 2.0f : 1.0f);

        g.setColour (theme::text3);
        g.setFont (theme::label());
        g.drawText ("SAMPLES", getLocalBounds().reduced (12, 8).removeFromTop (16), juce::Justification::centredLeft);
        g.drawText (juce::String ((int) rows.size()), getLocalBounds().reduced (12, 8).removeFromTop (16), juce::Justification::centredRight);

        const auto la = listArea();
        if (rows.empty())
        {
            g.setColour (theme::text3);
            g.setFont (theme::font (12.5f));
            g.drawFittedText ("Drop your one-shots here.\n\nThen drag each one onto a drum on the kit. "
                              "Two samples on one drum (soft and hard snare, say) each get their own velocity range.",
                              la.reduced (8, 0).withTrimmedTop (10), juce::Justification::centredTop, 10);
            return;
        }

        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (la);
        for (int i = 0; i < (int) rows.size(); ++i)
        {
            const auto r = rowBounds (i);
            if (r.getBottom() < la.getY() || r.getY() > la.getBottom()) continue;
            const auto& row = rows[(size_t) i];
            const bool hl = row.lane == highlight && row.lane > -100;
            g.setColour (hl ? theme::bg3 : (i == hoverRow ? theme::bg2.brighter (0.04f) : theme::bg2));
            g.fillRoundedRectangle (r.toFloat(), 5.0f);
            if (hl) { g.setColour (theme::sig); g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 5.0f, 1.0f); }
            if (i < (int) flash.size() && flash[(size_t) i] > 0.0f)
            {
                // being heard right now: glow in the drum's colour
                const auto c = row.lane >= 0 ? theme::laneColour (row.lane) : theme::sig;
                g.setColour (c.withAlpha (0.28f * flash[(size_t) i]));
                g.fillRoundedRectangle (r.toFloat(), 5.0f);
                g.setColour (c.withAlpha (flash[(size_t) i]));
                g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 5.0f, 1.5f);
            }

            auto rr = r.reduced (8, 4);
            // grip
            g.setColour (theme::text3);
            for (int k = 0; k < 3; ++k)
                g.fillRect (rr.getX(), rr.getCentreY() - 5 + k * 4, 8, 1);
            rr.removeFromLeft (14);

            auto play = rr.removeFromRight (22);
            auto del = rr.removeFromRight (20);
            juce::Path tri;
            tri.addTriangle ((float) play.getCentreX() - 4.0f, (float) play.getCentreY() - 6.0f, (float) play.getCentreX() - 4.0f,
                             (float) play.getCentreY() + 6.0f, (float) play.getCentreX() + 6.0f, (float) play.getCentreY());
            g.setColour (theme::text2);
            g.fillPath (tri);
            g.setColour (theme::text3);
            g.setFont (theme::font (13.0f));
            g.drawText (juce::String::fromUTF8 ("\xc3\x97"), del, juce::Justification::centred);

            const auto dot = row.lane >= 0 ? theme::laneColour (row.lane) : (row.lane == -2 ? theme::text3 : theme::warn);
            g.setColour (dot);
            g.fillEllipse ((float) rr.getX(), (float) rr.getCentreY() - 4.0f, 8.0f, 8.0f);
            rr.removeFromLeft (14);
            g.setColour (theme::text);
            g.setFont (theme::font (13.0f, true));
            g.drawText (row.name, rr.removeFromTop (rr.getHeight() / 2 + 1), juce::Justification::bottomLeft, true);
            g.setColour (row.lane == -1 ? theme::warn : theme::text3);
            g.setFont (theme::font (11.0f));
            g.drawText (row.laneText, rr, juce::Justification::topLeft, true);
        }
    }

    void SampleBin::mouseMove (const juce::MouseEvent& e)
    {
        const int r = rowAt (e.getPosition());
        if (r != hoverRow) { hoverRow = r; repaint(); }
        setMouseCursor (r >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void SampleBin::mouseDown (const juce::MouseEvent& e)
    {
        dragging = false;
        pressedRow = rowAt (e.getPosition());
        if (pressedRow < 0) return;
        auto rr = rowBounds (pressedRow).reduced (8, 4);
        auto play = rr.removeFromRight (22);
        auto del = rr.removeFromRight (20);
        if (play.contains (e.getPosition()))     { if (onPlay) onPlay (pressedRow); pressedRow = -1; }
        else if (del.contains (e.getPosition())) { if (onRemove) onRemove (pressedRow); pressedRow = -1; }
        else
        {
            if (onPlay) onPlay (pressedRow);
            if (onClick) onClick (pressedRow);
        }
    }

    void SampleBin::mouseDrag (const juce::MouseEvent& e)
    {
        if (pressedRow < 0 || dragging || e.getDistanceFromDragStart() < 5) return;
        dragging = true;
        if (auto* c = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            juce::Image img (juce::Image::ARGB, 180, 30, true);
            {
                juce::Graphics g (img);
                g.setColour (theme::sig.withAlpha (0.9f));
                g.fillRoundedRectangle (0, 0, 180, 30, 6.0f);
                g.setColour (juce::Colours::white);
                g.setFont (theme::font (13.0f, true));
                g.drawText (rows[(size_t) pressedRow].name, 8, 0, 164, 30, juce::Justification::centredLeft, true);
            }
            c->startDragging ("sample:" + juce::String (pressedRow), this, juce::ScaledImage (img), true);
        }
    }

    void SampleBin::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
    {
        const int maxScroll = juce::jmax (0, (int) rows.size() * rowH - listArea().getHeight());
        scroll = juce::jlimit (0, maxScroll, scroll - (int) (w.deltaY * 120.0f));
        repaint();
    }
}
