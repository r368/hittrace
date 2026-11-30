#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// Red Media shared look ("Signal" palette, clean type, ring knobs).
// HitTrace's signal colour is blue; red stays the Red Media brand mark.
namespace ht::theme
{
    const juce::Colour bg0   { 0xff0d0e11 };
    const juce::Colour bg1   { 0xff15171b };
    const juce::Colour bg2   { 0xff1c1f24 };
    const juce::Colour bg3   { 0xff252930 };
    const juce::Colour bg4   { 0xff2f343c };
    const juce::Colour line  { 0xff2a2e35 };
    const juce::Colour line2 { 0xff363b44 };
    const juce::Colour text  { 0xffecedf0 };
    const juce::Colour text2 { 0xffa3a8b2 };
    const juce::Colour text3 { 0xff6b707b };
    const juce::Colour brand { 0xffe3262f };   // Red Media red
    const juce::Colour sig   { 0xff3d9bff };   // HitTrace signal
    const juce::Colour sigDim{ 0xff1d3f66 };
    const juce::Colour ok    { 0xff3ddc84 };
    const juce::Colour warn  { 0xfff39a3d };

    // Compatibility names used by the shared DragButton.
    const juce::Colour accent  = sig;
    const juce::Colour panelHi = bg3;
    const juce::Colour dimText = text3;

    // A stable colour per drum lane for the timeline.
    inline juce::Colour laneColour (int lane)
    {
        static const juce::uint32 c[] = { 0xffff5a4f, 0xff3d9bff, 0xff6fb8ff, 0xff8fa3ff, 0xffb48cff,
                                          0xfff0c14b, 0xffe3b23c, 0xfff39a3d, 0xffc9a640,
                                          0xff3ddc84, 0xff34c38f, 0xff2fae8a, 0xff2a9a7d,
                                          0xffff8ab4, 0xffff6f9f, 0xffe86a8a, 0xffffa0c5, 0xff4fd1e0, 0xff7ee4ee,
                                          0xffd0d4dc, 0xffb8bcc6 };
        return juce::Colour (c[(size_t) juce::jlimit (0, 20, lane)]);
    }

    inline juce::FontOptions font (float size, bool bold = false)
    {
        return juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain);
    }

    inline juce::FontOptions label (float size = 10.0f)
    {
        return juce::FontOptions (size, juce::Font::bold).withKerningFactor (0.12f);
    }

    // The Red Media lockup: red tile with three level bars, RED MEDIA over the product name.
    inline void drawLockup (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& product, const juce::String& emphasis)
    {
        auto tile = r.removeFromLeft (26.0f).withSizeKeepingCentre (26.0f, 26.0f);
        g.setColour (brand);
        g.fillRoundedRectangle (tile, 6.0f);
        g.setColour (juce::Colours::white);
        const float s = tile.getWidth() / 26.0f;
        g.fillRoundedRectangle (tile.getX() + 6.5f * s, tile.getY() + 11.0f * s, 3.0f * s, 9.0f * s, 1.0f);
        g.fillRoundedRectangle (tile.getX() + 11.5f * s, tile.getY() + 6.0f * s, 3.0f * s, 14.0f * s, 1.0f);
        g.fillRoundedRectangle (tile.getX() + 16.5f * s, tile.getY() + 9.0f * s, 3.0f * s, 11.0f * s, 1.0f);

        r.removeFromLeft (10.0f);
        auto top = r.withHeight (r.getHeight() * 0.42f).withY (r.getCentreY() - 15.0f);
        g.setColour (text3);
        g.setFont (label (9.0f));
        g.drawText ("RED MEDIA", top.withHeight (11.0f), juce::Justification::centredLeft);

        juce::GlyphArrangement ga;
        const juce::Font f (font (16.0f, true));
        auto nameRow = juce::Rectangle<float> (r.getX(), top.getY() + 11.0f, r.getWidth(), 20.0f);
        g.setFont (f);
        g.setColour (text);
        g.drawText (product, nameRow, juce::Justification::centredLeft);
        const float w = juce::GlyphArrangement::getStringWidth (f, product);
        g.setColour (sig);
        g.drawText (emphasis, nameRow.withTrimmedLeft (w), juce::Justification::centredLeft);
    }

    class LookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel()
        {
            setColour (juce::ResizableWindow::backgroundColourId, bg0);
            setColour (juce::TextButton::buttonColourId, bg3);
            setColour (juce::TextButton::buttonOnColourId, sig);
            setColour (juce::TextButton::textColourOffId, text);
            setColour (juce::TextButton::textColourOnId, juce::Colours::white);
            setColour (juce::ComboBox::backgroundColourId, bg3);
            setColour (juce::ComboBox::outlineColourId, line2);
            setColour (juce::ComboBox::textColourId, text);
            setColour (juce::ComboBox::arrowColourId, text3);
            setColour (juce::PopupMenu::backgroundColourId, bg2);
            setColour (juce::PopupMenu::highlightedBackgroundColourId, sigDim);
            setColour (juce::PopupMenu::textColourId, text);
            setColour (juce::PopupMenu::headerTextColourId, text3);
            setColour (juce::TextEditor::backgroundColourId, bg3);
            setColour (juce::TextEditor::outlineColourId, line2);
            setColour (juce::TextEditor::focusedOutlineColourId, sig);
            setColour (juce::TextEditor::textColourId, text);
            setColour (juce::ToggleButton::textColourId, text2);
            setColour (juce::ToggleButton::tickColourId, sig);
            setColour (juce::ToggleButton::tickDisabledColourId, text3);
            setColour (juce::ListBox::backgroundColourId, bg1);
            setColour (juce::Slider::thumbColourId, sig);
            setColour (juce::Slider::trackColourId, sig);
            setColour (juce::Slider::backgroundColourId, bg4);
            setColour (juce::Slider::rotarySliderFillColourId, sig);
            setColour (juce::Slider::rotarySliderOutlineColourId, bg4);
            setColour (juce::Slider::textBoxTextColourId, text);
            setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            setColour (juce::Slider::textBoxHighlightColourId, sigDim);
            setColour (juce::Label::textColourId, text);
            setColour (juce::ScrollBar::thumbColourId, line2);
            setColour (juce::AlertWindow::backgroundColourId, bg2);
            setColour (juce::AlertWindow::textColourId, text);
            setColour (juce::AlertWindow::outlineColourId, line2);
            setColour (juce::TooltipWindow::backgroundColourId, bg3);
            setColour (juce::TooltipWindow::textColourId, text);
            setColour (juce::TooltipWindow::outlineColourId, line2);
        }

        // Ring knob: flat face, grey track, signal arc. Bipolar knobs (property "bipolar") start from the top.
        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s) override
        {
            auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (3.0f);
            const float d = std::min (r.getWidth(), r.getHeight());
            r = r.withSizeKeepingCentre (d, d);
            const float th = juce::jmax (3.0f, d * 0.085f);
            const auto c = r.getCentre();
            const float rad = d * 0.5f - th * 0.5f;

            juce::Path track;
            track.addCentredArc (c.x, c.y, rad, rad, 0.0f, a0, a1, true);
            g.setColour (bg4);
            g.strokePath (track, juce::PathStrokeType (th, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const bool bipolar = (bool) s.getProperties().getWithDefault ("bipolar", false);
            const float ang = a0 + pos * (a1 - a0);
            const float from = bipolar ? (a0 + a1) * 0.5f : a0;
            juce::Path arc;
            arc.addCentredArc (c.x, c.y, rad, rad, 0.0f, std::min (from, ang), std::max (from, ang), true);
            g.setColour (s.isEnabled() ? sig : text3);
            g.strokePath (arc, juce::PathStrokeType (th, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const float face = rad - th * 1.1f;
            g.setColour (bg3);
            g.fillEllipse (c.x - face, c.y - face, face * 2.0f, face * 2.0f);
            const juce::Point<float> tip (c.x + std::sin (ang) * face * 0.78f, c.y - std::cos (ang) * face * 0.78f);
            g.setColour (text);
            g.drawLine ({ c, tip }, 2.0f);
        }

        void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bgc, bool over, bool down) override
        {
            auto r = b.getLocalBounds().toFloat().reduced (0.5f);
            auto c = b.getToggleState() ? findColour (juce::TextButton::buttonOnColourId) : bgc;
            if (down) c = c.brighter (0.15f);
            else if (over) c = c.brighter (0.07f);
            g.setColour (c);
            g.fillRoundedRectangle (r, 5.0f);
            if (! b.getToggleState())
            {
                g.setColour (line2);
                g.drawRoundedRectangle (r, 5.0f, 1.0f);
            }
        }

        juce::Font getTextButtonFont (juce::TextButton&, int h) override { return juce::Font (font (juce::jmin (13.0f, h * 0.5f), true)); }

        void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override
        {
            auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
            g.setColour (bg3);
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (box.hasKeyboardFocus (false) ? sig : line2);
            g.drawRoundedRectangle (r, 5.0f, 1.0f);
            juce::Path p;
            const float ax = (float) w - 14.0f, ay = (float) h * 0.5f;
            p.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
            g.setColour (text3);
            g.fillPath (p);
        }

        juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (font (13.0f)); }
        juce::Font getPopupMenuFont() override { return juce::Font (font (14.0f)); }

        juce::Label* createSliderTextBox (juce::Slider& s) override
        {
            auto* l = juce::LookAndFeel_V4::createSliderTextBox (s);
            l->setFont (juce::Font (font (12.0f)));
            l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
            l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
            l->setColour (juce::Label::textColourId, text2);
            return l;
        }
    };
}
