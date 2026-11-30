#include "KitView.h"
#include "../PluginProcessor.h"

namespace ht
{
    using L = gv::Lane;

    const std::vector<KitView::Piece>& KitView::pieces()
    {
        static const std::vector<Piece> p {
            { "Crash 1",  { (int) L::Crash1 },                                          { 0.05f, 0.05f, 0.25f, 0.13f }, Piece::Cymbal },
            { "Splash",   { (int) L::Splash },                                          { 0.37f, 0.01f, 0.15f, 0.08f }, Piece::Cymbal },
            { "Crash 2",  { (int) L::Crash2 },                                          { 0.58f, 0.04f, 0.23f, 0.13f }, Piece::Cymbal },
            { "China",    { (int) L::China },                                           { 0.83f, 0.07f, 0.16f, 0.09f }, Piece::Cymbal },
            { "Hi-hat",   { (int) L::HatClosed, (int) L::HatHalf, (int) L::HatOpen, (int) L::HatPedal },
                                                                                        { 0.01f, 0.33f, 0.21f, 0.11f }, Piece::Cymbal },
            { "Ride",     { (int) L::Ride, (int) L::RideBell },                         { 0.75f, 0.24f, 0.24f, 0.13f }, Piece::Cymbal },
            { "Tom 1",    { (int) L::Tom1 },                                            { 0.30f, 0.19f, 0.15f, 0.17f }, Piece::Drum },
            { "Tom 2",    { (int) L::Tom2 },                                            { 0.50f, 0.19f, 0.15f, 0.17f }, Piece::Drum },
            { "Snare",    { (int) L::Snare, (int) L::SnareRim, (int) L::SideStick },    { 0.17f, 0.52f, 0.19f, 0.18f }, Piece::Drum },
            { "Kick",     { (int) L::Kick },                                            { 0.38f, 0.40f, 0.25f, 0.43f }, Piece::Kick },
            { "Floor tom 1", { (int) L::Tom3 },                                         { 0.66f, 0.44f, 0.17f, 0.21f }, Piece::Drum },
            { "Floor tom 2", { (int) L::Tom4 },                                         { 0.81f, 0.58f, 0.17f, 0.21f }, Piece::Drum },
            { "Clap",     { (int) L::Clap },                                            { 0.01f, 0.88f, 0.17f, 0.11f }, Piece::Pad },
            { "Cowbell",  { (int) L::Cowbell },                                         { 0.20f, 0.88f, 0.17f, 0.11f }, Piece::Pad },
            { "Tambourine", { (int) L::Tambourine },                                    { 0.39f, 0.88f, 0.17f, 0.11f }, Piece::Pad },
        };
        return p;
    }

    int KitView::pieceForLane (int lane)
    {
        if (lane == laneIgnore) return ignorePiece;
        const auto& ps = pieces();
        for (int i = 0; i < (int) ps.size(); ++i)
            for (int l : ps[(size_t) i].lanes)
                if (l == lane) return i;
        return -1;
    }

    KitView::KitView()
    {
        setRepaintsOnMouseActivity (false);
        startTimerHz (30);
    }

    juce::Rectangle<float> KitView::areaOf (const Piece& p) const
    {
        const auto b = getLocalBounds().toFloat().reduced (8.0f);
        return { b.getX() + p.area.getX() * b.getWidth(), b.getY() + p.area.getY() * b.getHeight(),
                 p.area.getWidth() * b.getWidth(), p.area.getHeight() * b.getHeight() };
    }

    juce::Rectangle<float> KitView::ignoreArea() const
    {
        const auto b = getLocalBounds().toFloat().reduced (8.0f);
        return { b.getX() + 0.62f * b.getWidth(), b.getY() + 0.88f * b.getHeight(), 0.37f * b.getWidth(), 0.11f * b.getHeight() };
    }

    int KitView::pieceAt (juce::Point<float> pt) const
    {
        if (ignoreArea().contains (pt)) return ignorePiece;
        const auto& ps = pieces();
        // Reverse order: things drawn last (in front) win.
        for (int i = (int) ps.size() - 1; i >= 0; --i)
        {
            const auto r = areaOf (ps[(size_t) i]).expanded (4.0f);
            if (ps[(size_t) i].shape == Piece::Pad || ps[(size_t) i].shape == Piece::Drum)
            {
                if (r.contains (pt)) return i;
                continue;
            }
            juce::Path e;
            e.addEllipse (ps[(size_t) i].shape == Piece::Kick ? r.withHeight (r.getHeight() * 0.9f) : r);
            if (e.contains (pt)) return i;
        }
        return -1;
    }

    void KitView::flashLane (int lane, float amount)
    {
        if (juce::isPositiveAndBelow (lane, gv::numLanes))
            flash[(size_t) lane] = std::max (flash[(size_t) lane], amount);
    }

    void KitView::timerCallback()
    {
        bool any = false;
        for (auto& f : flash)
            if (f > 0.0f) { f = std::max (0.0f, f - 0.08f); any = true; }
        if (any) repaint();
    }

    void KitView::paint (juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (theme::bg1);
        g.fillRoundedRectangle (b, 8.0f);
        g.setColour (theme::line);
        g.drawRoundedRectangle (b.reduced (0.5f), 8.0f, 1.0f);

        // floor / rug
        auto rug = b.reduced (b.getWidth() * 0.08f, 0).withTrimmedTop (b.getHeight() * 0.62f).withTrimmedBottom (b.getHeight() * 0.15f);
        g.setGradientFill (juce::ColourGradient (theme::bg2, rug.getCentreX(), rug.getCentreY(), theme::bg1, rug.getRight(), rug.getBottom(), true));
        g.fillEllipse (rug);

        const auto& ps = pieces();
        // stands first
        g.setColour (theme::line2);
        for (auto& p : ps)
            if (p.shape == Piece::Cymbal)
            {
                const auto r = areaOf (p);
                g.drawLine (r.getCentreX(), r.getCentreY(), r.getCentreX(), std::min (b.getBottom() - b.getHeight() * 0.16f, r.getBottom() + b.getHeight() * 0.28f), 2.0f);
            }

        for (int i = 0; i < (int) ps.size(); ++i)
            drawPiece (g, i, ps[(size_t) i]);

        // ignore pad
        const auto ir = ignoreArea();
        const int ign = sampleCount ? sampleCount (laneIgnore) : 0;
        const bool hot = dragHover == ignorePiece || fileHover == ignorePiece;
        g.setColour (hot ? theme::bg3 : theme::bg2);
        g.fillRoundedRectangle (ir, 6.0f);
        juce::Path dash;
        dash.addRoundedRectangle (ir.reduced (1.0f), 6.0f);
        const float dl[] = { 4.0f, 3.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dash, dash, dl, 2);
        g.setColour (selected == ignorePiece || hot ? theme::sig : theme::line2);
        g.fillPath (dash);
        g.setColour (theme::text2);
        g.setFont (theme::font (12.0f, true));
        g.drawText ("Not a drum (ignore)", ir.withTrimmedBottom (ir.getHeight() * 0.42f), juce::Justification::centredBottom);
        g.setColour (theme::text3);
        g.setFont (theme::font (10.5f));
        g.drawText (ign > 0 ? juce::String (ign) + (ign == 1 ? " sound" : " sounds") + " to skip"
                            : "bass, vocal or room sounds to skip", ir.withTrimmedTop (ir.getHeight() * 0.58f), juce::Justification::centredTop);
    }

    void KitView::drawPiece (juce::Graphics& g, int index, const Piece& p)
    {
        auto r = areaOf (p);
        int count = 0, hits = 0;
        for (int l : p.lanes)
        {
            count += sampleCount ? sampleCount (l) : 0;
            hits  += hitCount ? hitCount (l) : 0;
        }
        float fl = 0.0f;
        for (int l : p.lanes) fl = std::max (fl, flash[(size_t) l]);

        const bool sel = selected == index;
        const bool hot = dragHover == index || fileHover == index || hover == index;
        const bool has = count > 0;
        const auto rim = sel ? theme::sig : has ? theme::sig.withAlpha (0.75f) : (hot ? theme::text3 : theme::line2);

        if (fl > 0.0f || dragHover == index || fileHover == index)
        {
            g.setColour (theme::sig.withAlpha (0.25f * std::max (fl, (dragHover == index || fileHover == index) ? 1.0f : 0.0f)));
            g.fillEllipse (r.expanded (8.0f));
        }

        switch (p.shape)
        {
            case Piece::Cymbal:
            {
                juce::ColourGradient cg (juce::Colour (0xff6e6450).withAlpha (has ? 1.0f : 0.55f), r.getCentreX(), r.getY(),
                                         juce::Colour (0xff3a342a).withAlpha (has ? 1.0f : 0.55f), r.getCentreX(), r.getBottom(), false);
                g.setGradientFill (cg);
                g.fillEllipse (r);
                g.setColour (juce::Colours::white.withAlpha (0.08f));
                for (float k = 0.25f; k < 1.0f; k += 0.25f)
                    g.drawEllipse (r.reduced (r.getWidth() * k * 0.5f, r.getHeight() * k * 0.5f), 1.0f);
                const auto bell = r.withSizeKeepingCentre (r.getWidth() * 0.18f, r.getHeight() * 0.32f);
                g.setColour (juce::Colour (0xff8a7d60).withAlpha (has ? 1.0f : 0.6f));
                g.fillEllipse (bell);
                g.setColour (rim);
                g.drawEllipse (r, sel ? 2.5f : 1.5f);
                break;
            }
            case Piece::Drum:
            {
                const float headH = r.getHeight() * 0.42f;
                auto head = r.withHeight (headH);
                auto shell = r.withTrimmedTop (headH * 0.5f);
                g.setColour (has ? juce::Colour (0xff2b3a52) : theme::bg3);
                g.fillRect (shell.withTrimmedBottom (headH * 0.5f));
                g.fillEllipse (shell.withTop (shell.getBottom() - headH));
                g.setColour (theme::bg0.withAlpha (0.35f));
                g.drawLine (shell.getX(), shell.getY(), shell.getX(), shell.getBottom() - headH * 0.5f, 1.0f);
                g.drawLine (shell.getRight(), shell.getY(), shell.getRight(), shell.getBottom() - headH * 0.5f, 1.0f);
                g.setColour (juce::Colour (0xffd9d6cf).withAlpha (has ? 0.95f : 0.4f));
                g.fillEllipse (head);
                g.setColour (rim);
                g.drawEllipse (head, sel ? 2.5f : 1.8f);
                break;
            }
            case Piece::Kick:
            {
                const float d = std::min (r.getWidth(), r.getHeight() * 0.9f);
                auto face = juce::Rectangle<float> (d, d).withCentre ({ r.getCentreX(), r.getY() + d * 0.5f });
                g.setColour (has ? juce::Colour (0xff2b3a52) : theme::bg3);
                g.fillEllipse (face.expanded (4.0f));
                g.setColour (juce::Colour (0xff1a1d22));
                g.fillEllipse (face);
                g.setColour (rim);
                g.drawEllipse (face.expanded (4.0f), sel ? 3.0f : 2.0f);
                // logo on the reso head
                theme::drawLockup (g, face.withSizeKeepingCentre (d * 0.62f, 34.0f), "Hit", "Trace");
                break;
            }
            case Piece::Pad:
            {
                g.setColour (has ? juce::Colour (0xff2b3a52) : theme::bg2);
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (rim);
                g.drawRoundedRectangle (r, 6.0f, sel ? 2.0f : 1.2f);
                break;
            }
        }

        // label + count
        auto lab = p.shape == Piece::Pad ? r : r.withY (p.shape == Piece::Kick ? r.getBottom() - 30.0f : r.getBottom() + 1.0f).withHeight (30.0f);
        if (p.shape == Piece::Cymbal) lab = r.withY (r.getCentreY() - 15.0f).withHeight (30.0f);
        auto nameR = lab.withTrimmedBottom (14.0f), subR = lab.withTrimmedTop (16.0f);
        if (p.shape == Piece::Pad) { nameR = lab.withTrimmedBottom (lab.getHeight() * 0.5f); subR = lab.withTrimmedTop (lab.getHeight() * 0.5f + 1.0f); }
        g.setColour (has ? theme::text : theme::text2);
        g.setFont (theme::font (12.0f, true));
        g.drawText (p.name, nameR, juce::Justification::centredBottom);
        g.setFont (theme::font (10.5f));
        g.setColour (has ? theme::sig : theme::text3);
        juce::String sub = has ? juce::String (count) + (count == 1 ? " sample" : " samples") : juce::String ("drop sample");
        if (hits > 0) sub << "  -  " << hits << " hits";
        g.drawText (sub, subR, juce::Justification::centredTop);
    }

    void KitView::mouseMove (const juce::MouseEvent& e)
    {
        const int h = pieceAt (e.position);
        if (h != hover) { hover = h; repaint(); }
        setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void KitView::mouseDown (const juce::MouseEvent& e)
    {
        const int pc = pieceAt (e.position);
        if (pc < 0) return;
        setSelected (pc);
        if (onSelect) onSelect (pc);
        if (pc != ignorePiece && onAudition && sampleCount)
            for (int l : pieces()[(size_t) pc].lanes)
                if (sampleCount (l) > 0) { onAudition (l); flashLane (l); break; }
    }

    void KitView::chooseLane (int piece, std::function<void (int)> then)
    {
        if (piece == ignorePiece) { then (laneIgnore); return; }
        if (! juce::isPositiveAndBelow (piece, (int) pieces().size())) return;
        const auto& p = pieces()[(size_t) piece];
        if (p.lanes.size() == 1) { then (p.lanes.front()); return; }

        juce::PopupMenu m;
        m.addSectionHeader ("Which " + p.name.toLowerCase() + " sound is it?");
        for (size_t i = 0; i < p.lanes.size(); ++i)
            m.addItem ((int) i + 1, gv::laneName ((gv::Lane) p.lanes[i]));
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                         [lanes = p.lanes, then] (int r) { if (r > 0) then (lanes[(size_t) r - 1]); });
    }

    bool KitView::isInterestedInDragSource (const SourceDetails& d)
    {
        return d.description.toString().startsWith ("sample:");
    }

    void KitView::itemDragMove (const SourceDetails& d)
    {
        const int h = pieceAt (d.localPosition.toFloat());
        if (h != dragHover) { dragHover = h; repaint(); }
    }

    void KitView::itemDropped (const SourceDetails& d)
    {
        const int pc = pieceAt (d.localPosition.toFloat());
        dragHover = -1;
        repaint();
        if (pc < 0) return;
        const int sampleIndex = d.description.toString().fromFirstOccurrenceOf ("sample:", false, false).getIntValue();
        setSelected (pc);
        if (onSelect) onSelect (pc);
        chooseLane (pc, [this, sampleIndex] (int lane) { if (onAssign) onAssign (sampleIndex, lane); });
    }
}
