#include "HitTimeline.h"
#include <set>

namespace ht
{
    HitTimeline::HitTimeline()
    {
        setWantsKeyboardFocus (true);
        setMouseClickGrabsKeyboardFocus (true);
        for (auto* b : { &zoomOut, &zoomIn, &zoomFit })
        {
            addChildComponent (b);
            b->setWantsKeyboardFocus (false);
        }
        zoomIn.setTooltip ("Zoom in (Ctrl + mouse wheel)");
        zoomOut.setTooltip ("Zoom out");
        zoomFit.setTooltip ("Show the whole loop");
        zoomIn.setButtonText ("+");
        zoomIn.onClick = [this] { zoomBy (0.5, playhead >= 0.0 ? playhead : viewStart + viewLen * 0.5); };
        zoomOut.onClick = [this] { zoomBy (2.0, viewStart + viewLen * 0.5); };
        zoomFit.onClick = [this] { zoomToFit(); };
    }

    void HitTimeline::resized()
    {
        auto r = getLocalBounds().reduced (10, 8).removeFromTop (20).removeFromRight (100);
        zoomFit.setBounds (r.removeFromRight (36));
        r.removeFromRight (4);
        zoomIn.setBounds (r.removeFromRight (26));
        r.removeFromRight (4);
        zoomOut.setBounds (r.removeFromRight (26));
    }

    void HitTimeline::clampView()
    {
        viewLen = juce::jlimit (juce::jmin (0.25, duration), juce::jmax (0.25, duration), viewLen);
        viewStart = juce::jlimit (0.0, juce::jmax (0.0, duration - viewLen), viewStart);
    }

    void HitTimeline::zoomBy (double factor, double around)
    {
        if (duration <= 0.0) return;
        const double frac = viewLen > 0.0 ? (around - viewStart) / viewLen : 0.5;
        viewLen *= factor;
        clampView();
        viewStart = around - frac * viewLen;
        clampView();
        repaint();
    }

    void HitTimeline::zoomToFit()
    {
        viewStart = 0.0;
        viewLen = duration;
        repaint();
    }

    void HitTimeline::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (duration <= 0.0) return;
        const auto l = layout();
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            zoomBy (w.deltaY > 0 ? 0.8 : 1.25, secondsAt (l, e.position.x));
        else
        {
            // scroll sideways when zoomed in
            const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
            viewStart -= d * viewLen * 0.5;
            clampView();
            repaint();
        }
    }

    void HitTimeline::mouseMagnify (const juce::MouseEvent& e, float scale)
    {
        zoomBy (1.0 / juce::jmax (0.1f, scale), secondsAt (layout(), e.position.x));
    }

    int HitTimeline::hitRegionAt (double sec) const
    {
        int best = -1;
        for (int i = 0; i < (int) onsets.size(); ++i)
            if (onsets[(size_t) i] <= sec + 0.03) best = i;
        return best;
    }

    void HitTimeline::highlightHit (double seconds)
    {
        litHit = hitRegionAt (seconds);
        // keep it in view
        if (seconds < viewStart || seconds > viewEnd()) { viewStart = seconds - viewLen * 0.3; clampView(); }
        repaint();
    }

    void HitTimeline::showWaveMenu (double sec)
    {
        litHit = hitRegionAt (sec);
        repaint();
        if (litHit < 0) return;
        const double at = onsets[(size_t) litHit];
        juce::Component::SafePointer<HitTimeline> safe (this);
        juce::PopupMenu m;
        m.addSectionHeader ("The sound at " + juce::String (at, 2) + " s");
        m.addItem ("Hear it alone", [safe, at] { if (safe && safe->onHearAlone) safe->onHearAlone (at); });
        m.addItem ("Hear it in the loop", [safe, at] { if (safe && safe->onHearInLoop) safe->onHearInLoop (at); });
        m.addSeparator();
        juce::PopupMenu is;
        for (int lane : allLanes)
            is.addItem (nameOf ? nameOf (lane) : juce::String (lane), [safe, at, lane] { if (safe && safe->onPickSound) safe->onPickSound (at, lane); });
        is.addSeparator();
        is.addItem ("Not a drum (ignore it)", [safe, at] { if (safe && safe->onPickSound) safe->onPickSound (at, -2); });
        m.addSubMenu ("This sound is a...", is);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
    }

    void HitTimeline::setAudio (const std::vector<float>* m, double seconds)
    {
        peaks.clear();
        mono.clear();
        onsets.clear();
        litHit = -1;
        duration = seconds;
        viewStart = 0.0;
        viewLen = seconds;
        selected = hoverNote = -1;
        if (m != nullptr && ! m->empty())
        {
            mono = *m;
            float top = 0.0f;
            for (auto v : mono) top = std::max (top, std::abs (v));
            if (top > 0.0f) for (auto& v : mono) v /= top;
            peaks.assign (mono.size() / 128 + 1, 0.0f);
            for (size_t i = 0; i < mono.size(); ++i) peaks[i / 128] = std::max (peaks[i / 128], std::abs (mono[i]));
        }
        for (auto* b : { &zoomOut, &zoomIn, &zoomFit }) b->setVisible (! peaks.empty());
        repaint();
    }

    void HitTimeline::setClip (const Clip& c, std::vector<int> lanesToShow, int gridStepsPerBeat, std::function<juce::String (int)> laneName)
    {
        // keep the selection on the same hit if it's still there
        double selSec = -1.0; int selLane = -1;
        if (juce::isPositiveAndBelow (selected, (int) clip.notes.size())) { selSec = clip.notes[(size_t) selected].seconds; selLane = clip.notes[(size_t) selected].drum; }

        clip = c;
        grid = gridStepsPerBeat;
        nameOf = std::move (laneName);
        std::set<int> used (lanesToShow.begin(), lanesToShow.end());
        for (auto& n : clip.notes) used.insert (n.drum);
        lanes.assign (used.begin(), used.end());
        laneNames.clear();
        for (int l : lanes) laneNames.push_back (nameOf ? nameOf (l) : juce::String (l));

        selected = -1;
        if (! dragging)
            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (clip.notes[i].drum == selLane && std::abs (clip.notes[i].seconds - selSec) < 0.03) { selected = (int) i; break; }
        hoverNote = -1;
        repaint();
    }

    // ------------------------------------------------------------------ geometry
    HitTimeline::Layout HitTimeline::layout() const
    {
        Layout l;
        auto b = getLocalBounds().toFloat();
        auto area = b.reduced (8.0f);
        l.hint = area.removeFromBottom (lanes.empty() ? 0.0f : 14.0f);
        l.labels = area.removeFromLeft (96.0f);
        l.wave = area.removeFromTop (juce::jmax (36.0f, area.getHeight() * (lanes.empty() ? 1.0f : 0.3f)));
        area.removeFromTop (4.0f);
        l.area = area;
        l.rowH = lanes.empty() ? 0.0f : std::min (22.0f, area.getHeight() / (float) lanes.size());
        return l;
    }

    float HitTimeline::xOf (const Layout& l, double sec) const
    {
        return l.area.getX() + (float) ((sec - viewStart) / juce::jmax (1.0e-6, viewLen)) * l.area.getWidth();
    }

    double HitTimeline::secondsAt (const Layout& l, float x) const
    {
        return juce::jlimit (0.0, duration, viewStart + (double) (x - l.area.getX()) / l.area.getWidth() * viewLen);
    }

    int HitTimeline::laneRowAt (const Layout& l, juce::Point<float> p) const
    {
        if (lanes.empty() || p.x < l.labels.getX() || p.x > l.area.getRight() || p.y < l.area.getY()) return -1;
        const int r = (int) ((p.y - l.area.getY()) / l.rowH);
        return juce::isPositiveAndBelow (r, (int) lanes.size()) ? r : -1;
    }

    int HitTimeline::noteAt (const Layout& l, juce::Point<float> p) const
    {
        const int row = laneRowAt (l, p);
        if (row < 0 || p.x < l.area.getX()) return -1;
        int best = -1;
        float bestD = 7.0f;
        for (size_t i = 0; i < clip.notes.size(); ++i)
        {
            const auto& n = clip.notes[i];
            if (n.drum != lanes[(size_t) row]) continue;
            const float d = std::abs (xOf (l, clip.beatToSeconds (n.beat)) - p.x);
            if (d < bestD) { bestD = d; best = (int) i; }
        }
        return best;
    }

    double HitTimeline::snappedSeconds (double sec) const
    {
        if (grid <= 0 || clip.bpm <= 0.0) return sec;
        const double beat = clip.secondsToBeat (sec);
        return clip.beatToSeconds (std::round (beat * grid) / grid);
    }

    // ------------------------------------------------------------------ mouse
    void HitTimeline::mouseMove (const juce::MouseEvent& e)
    {
        const int n = noteAt (layout(), e.position);
        if (n != hoverNote) { hoverNote = n; repaint(); }
        setMouseCursor (n >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    }

    void HitTimeline::mouseExit (const juce::MouseEvent&)
    {
        if (hoverNote >= 0) { hoverNote = -1; repaint(); }
    }

    void HitTimeline::mouseDown (const juce::MouseEvent& e)
    {
        dragging = false;
        dragVelocity = -1;
        dragA = dragB = -1.0;
        if (peaks.empty()) return;
        const auto l = layout();
        const int n = noteAt (l, e.position);
        const int row = laneRowAt (l, e.position);

        if (e.mods.isPopupMenu() && (l.wave.contains (e.position) || e.position.y < l.area.getY()) && e.position.x >= l.area.getX())
        {
            showWaveMenu (secondsAt (l, e.position.x));
            return;
        }
        if (e.mods.isPopupMenu())
        {
            if (n >= 0) selected = n;
            if (n >= 0 || row >= 0) showMenu (n, row, secondsAt (l, e.position.x));
            repaint();
            return;
        }

        selected = n;
        if (n >= 0)
        {
            const auto& note = clip.notes[(size_t) n];
            dragStartVelocity = note.velocity;
            if (onAudition) onAudition (note.drum, (float) note.velocity / 127.0f);
        }
        else if ((l.wave.contains (e.position) || e.position.y < l.area.getY()) && e.position.x >= l.area.getX())
        {
            dragA = secondsAt (l, e.position.x);   // a click seeks, a drag picks a section
        }
        repaint();
    }

    void HitTimeline::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragA >= 0.0)
        {
            if (std::abs (e.getDistanceFromDragStartX()) > 3)
            {
                dragB = secondsAt (layout(), e.position.x);
                repaint();
            }
            return;
        }
        if (! juce::isPositiveAndBelow (selected, (int) clip.notes.size()) || e.mods.isPopupMenu()) return;
        if (! dragging && std::abs (e.getDistanceFromDragStartY()) < 3) return;
        dragging = true;
        // 1 velocity step per pixel, finer with shift
        const float scale = e.mods.isShiftDown() ? 0.25f : 1.0f;
        dragVelocity = juce::jlimit (1, 127, dragStartVelocity - juce::roundToInt ((float) e.getDistanceFromDragStartY() * scale));
        clip.notes[(size_t) selected].velocity = dragVelocity;
        repaint();
    }

    void HitTimeline::mouseUp (const juce::MouseEvent&)
    {
        if (dragA >= 0.0)
        {
            const double a = dragA, b = dragB;
            dragA = dragB = -1.0;
            if (b >= 0.0) { if (onSection) onSection (std::min (a, b), std::max (a, b)); }
            else
            {
                litHit = hitRegionAt (a);   // the sound you clicked lights up
                if (onSeek) onSeek (a);
            }
            repaint();
            return;
        }
        if (dragging && dragVelocity > 0 && juce::isPositiveAndBelow (selected, (int) clip.notes.size()))
        {
            const auto n = clip.notes[(size_t) selected];
            dragging = false;
            if (onVelocity) onVelocity (n.seconds, n.drum, dragVelocity);
            if (onAudition) onAudition (n.drum, (float) dragVelocity / 127.0f);
        }
        dragging = false;
    }

    void HitTimeline::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (busy || peaks.empty() || e.mods.isPopupMenu()) return;
        const auto l = layout();
        if (l.wave.contains (e.position))
        {
            if (onSection) onSection (0.0, 0.0);   // back to the whole loop
            return;
        }
        const int n = noteAt (l, e.position);
        if (n >= 0)
        {
            const auto note = clip.notes[(size_t) n];
            selected = -1;
            if (onRemove) onRemove (note.seconds, note.drum);
            return;
        }
        const int row = laneRowAt (l, e.position);
        if (row >= 0 && e.position.x >= l.area.getX() && onAdd)
            onAdd (snappedSeconds (secondsAt (l, e.position.x)), lanes[(size_t) row], 100);
    }

    bool HitTimeline::keyPressed (const juce::KeyPress& k)
    {
        if ((k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && juce::isPositiveAndBelow (selected, (int) clip.notes.size()))
        {
            const auto note = clip.notes[(size_t) selected];
            selected = -1;
            if (onRemove) onRemove (note.seconds, note.drum);
            return true;
        }
        if ((k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::downKey)
            && juce::isPositiveAndBelow (selected, (int) clip.notes.size()))
        {
            const auto note = clip.notes[(size_t) selected];
            const int step = k.getModifiers().isShiftDown() ? 1 : 8;
            const int v = juce::jlimit (1, 127, note.velocity + (k.getKeyCode() == juce::KeyPress::upKey ? step : -step));
            if (onVelocity) onVelocity (note.seconds, note.drum, v);
            return true;
        }
        return false;   // let the editor see Space / Ctrl+Z
    }

    void HitTimeline::showMenu (int note, int row, double sec)
    {
        juce::PopupMenu m;
        juce::Component::SafePointer<HitTimeline> safe (this);
        if (note >= 0)
        {
            const auto n = clip.notes[(size_t) note];
            m.addSectionHeader ((nameOf ? nameOf (n.drum) : juce::String()) + ", velocity " + juce::String (n.velocity));
            m.addItem ("Remove this hit", [safe, n] { if (safe && safe->onRemove) safe->onRemove (n.seconds, n.drum); });
            juce::PopupMenu vel;
            for (int v : { 127, 110, 90, 70, 50, 30 })
                vel.addItem (juce::String (v), true, v == n.velocity, [safe, n, v] { if (safe && safe->onVelocity) safe->onVelocity (n.seconds, n.drum, v); });
            m.addSubMenu ("Velocity", vel);
            juce::PopupMenu move;
            for (int l : lanes)
                if (l != n.drum)
                    move.addItem (nameOf ? nameOf (l) : juce::String (l),
                                  [safe, n, l] { if (safe && safe->onMoveLane) safe->onMoveLane (n.seconds, n.drum, l, n.velocity); });
            m.addSubMenu ("It's really a...", move, move.getNumItems() > 0);
        }
        else if (row >= 0)
        {
            const int lane = lanes[(size_t) row];
            const double at = snappedSeconds (sec);
            m.addItem ("Add a " + (nameOf ? nameOf (lane) : juce::String()) + " hit here",
                       [safe, at, lane] { if (safe && safe->onAdd) safe->onAdd (at, lane, 100); });
        }
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
    }

    // ------------------------------------------------------------------ paint
    void HitTimeline::paint (juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (theme::bg1);
        g.fillRoundedRectangle (b, 8.0f);
        g.setColour (fileHover ? theme::sig : (hasKeyboardFocus (false) ? theme::line2 : theme::line));
        g.drawRoundedRectangle (b.reduced (0.5f), 8.0f, fileHover ? 2.0f : 1.0f);

        if (peaks.empty() || duration <= 0.0)
        {
            g.setColour (fileHover ? theme::sig : theme::text3);
            g.setFont (theme::font (14.0f, true));
            g.drawFittedText (emptyText, b.reduced (20.0f).toNearestInt(), juce::Justification::centred, 3);
            return;
        }

        const auto l = layout();
        const auto& area = l.area;
        const auto& wave = l.wave;
        juce::Graphics::ScopedSaveState clipState (g);
        g.reduceClipRegion (juce::Rectangle<float> (l.labels.getX(), wave.getY(), area.getRight() - l.labels.getX(), area.getBottom() - wave.getY() + 1.0f).toNearestInt()
                                .getUnion (l.hint.toNearestInt()));

        // beat grid
        if (clip.bpm > 0.0)
        {
            const double totalBeats = clip.secondsToBeat (duration);
            for (int beat = 0; beat <= (int) std::ceil (totalBeats); ++beat)
            {
                const float x = xOf (l, clip.beatToSeconds (beat));
                if (x < area.getX() || x > area.getRight()) continue;
                const bool bar = beat % 4 == 0;
                g.setColour (bar ? theme::line2 : theme::line);
                g.drawVerticalLine ((int) x, wave.getY(), area.getBottom());
                if (bar)
                {
                    g.setColour (theme::text3);
                    g.setFont (theme::font (10.0f));
                    g.drawText (juce::String (beat / 4 + 1), juce::Rectangle<float> (x + 3.0f, wave.getY(), 30.0f, 12.0f), juce::Justification::centredLeft);
                }
            }
        }

        // the sound you clicked: from its start to the next one
        if (juce::isPositiveAndBelow (litHit, (int) onsets.size()))
        {
            const double a = onsets[(size_t) litHit];
            const double e2 = litHit + 1 < (int) onsets.size() ? onsets[(size_t) litHit + 1] : std::min (duration, a + 1.0);
            const float xa = juce::jmax (area.getX(), xOf (l, a)), xb = juce::jmin (area.getRight(), xOf (l, e2));
            if (xb > xa)
            {
                g.setColour (theme::sig.withAlpha (0.16f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xa, wave.getY(), xb, wave.getBottom()));
                g.setColour (theme::sig.withAlpha (0.8f));
                g.drawVerticalLine ((int) xa, wave.getY(), wave.getBottom());
            }
        }

        // waveform (finer as you zoom in)
        {
            const int cols = (int) area.getWidth();
            const double sr = mono.size() / juce::jmax (1.0e-6, duration);
            const double perCol = viewLen * sr / juce::jmax (1, cols);
            for (int x = 0; x < cols; ++x)
            {
                const auto i0 = (size_t) juce::jmax (0.0, viewStart * sr + x * perCol);
                const auto i1 = std::min (mono.size(), std::max (i0 + 1, (size_t) (viewStart * sr + (x + 1) * perCol)));
                float m = 0.0f;
                if (perCol >= 256.0)
                    for (size_t i = i0 / 128; i <= (i1 - 1) / 128 && i < peaks.size(); ++i) m = std::max (m, peaks[i]);
                else
                    for (size_t i = i0; i < i1 && i < mono.size(); ++i) m = std::max (m, std::abs (mono[i]));
                const float h = m * wave.getHeight() * 0.48f;
                const double sec = viewStart + (x + 0.5) * viewLen / cols;
                const bool lit = juce::isPositiveAndBelow (litHit, (int) onsets.size()) && sec >= onsets[(size_t) litHit]
                              && (litHit + 1 >= (int) onsets.size() || sec < onsets[(size_t) litHit + 1]);
                g.setColour (lit ? theme::sig : theme::text3.withAlpha (0.7f));
                g.fillRect (area.getX() + (float) x, wave.getCentreY() - h, 1.0f, std::max (1.0f, h * 2.0f));
            }
            // hit starts, when zoomed in enough to see them
            if (viewLen < 8.0)
            {
                g.setColour (theme::text3.withAlpha (0.5f));
                for (auto o : onsets)
                    if (o >= viewStart && o <= viewEnd())
                        g.fillRect (xOf (l, o) - 0.5f, wave.getBottom() - 5.0f, 1.0f, 5.0f);
            }
        }
        g.setColour (theme::text3);
        g.setFont (theme::label (9.0f));
        g.drawText ("LOOP", l.labels.withHeight (wave.getHeight()).withY (wave.getY()), juce::Justification::centredLeft);

        // lanes
        if (! lanes.empty())
        {
            const float rowH = l.rowH;
            for (size_t li = 0; li < lanes.size(); ++li)
            {
                const float y = area.getY() + (float) li * rowH;
                g.setColour (li % 2 ? theme::bg1 : theme::bg2.withAlpha (0.5f));
                g.fillRect (area.getX(), y, area.getWidth(), rowH);
                g.setColour (theme::laneColour (lanes[li]));
                g.fillEllipse (l.labels.getX(), y + rowH * 0.5f - 3.0f, 6.0f, 6.0f);
                g.setColour (theme::text2);
                g.setFont (theme::font (juce::jmin (11.5f, rowH * 0.6f)));
                g.drawText (laneNames[li], juce::Rectangle<float> (l.labels.getX() + 10.0f, y, l.labels.getWidth() - 12.0f, rowH),
                            juce::Justification::centredLeft, true);
            }
            for (size_t i = 0; i < clip.notes.size(); ++i)
            {
                const auto& n = clip.notes[i];
                const auto it = std::find (lanes.begin(), lanes.end(), n.drum);
                if (it == lanes.end()) continue;
                const float y = area.getY() + (float) (it - lanes.begin()) * rowH;
                const float x = xOf (l, clip.beatToSeconds (n.beat));
                if (x < area.getX() - 2.0f || x > area.getRight() + 2.0f) continue;   // scrolled out of view
                const float h = std::max (3.0f, (rowH - 4.0f) * (float) n.velocity / 127.0f);
                // unsure hits are paler, so you know where to look
                const float alpha = n.manual ? 1.0f : 0.35f + 0.65f * juce::jlimit (0.0f, 1.0f, n.confidence);
                const auto r = juce::Rectangle<float> (x - 2.0f, y + rowH - 2.0f - h, 4.0f, h);
                g.setColour (theme::laneColour (n.drum).withAlpha (alpha));
                g.fillRoundedRectangle (r, 1.5f);
                if ((int) i == selected || (int) i == hoverNote || n.manual)
                {
                    g.setColour ((int) i == selected ? theme::text : theme::text2.withAlpha (n.manual && (int) i != hoverNote ? 0.5f : 0.9f));
                    g.drawRoundedRectangle (r.expanded (1.5f), 2.0f, 1.0f);
                }
            }
            if (juce::isPositiveAndBelow (selected, (int) clip.notes.size()))
            {
                const auto& n = clip.notes[(size_t) selected];
                g.setColour (theme::text);
                g.setFont (theme::font (11.0f, true));
                const float x = xOf (l, clip.beatToSeconds (n.beat));
                g.drawText (juce::String (n.velocity), juce::Rectangle<float> (x + 5.0f, area.getY() + (float) (std::find (lanes.begin(), lanes.end(), n.drum) - lanes.begin()) * rowH, 30.0f, rowH),
                            juce::Justification::centredLeft);
            }

            g.setColour (theme::text3);
            g.setFont (theme::font (10.5f));
            g.drawText ("Right-click the waveform: say what a sound is.  Drag across it: use only that section (double-click: whole loop).  Ctrl+wheel: zoom.  Double-click a lane: add/remove a hit.  "
                        "Drag a hit up/down: velocity.  Right-click: more.  Ctrl+Z: undo.  Pale = unsure.",
                        l.hint.withTrimmedLeft (l.labels.getWidth()), juce::Justification::centredLeft, true);
        }

        // section: everything outside it is dimmed
        {
            const bool dragSel = dragA >= 0.0 && dragB >= 0.0;
            const double a = dragSel ? std::min (dragA, dragB) : secA, e2 = dragSel ? std::max (dragA, dragB) : secB;
            if (e2 > a)
            {
                const float rawA = xOf (l, a), rawB = xOf (l, e2);
                const float xa = juce::jlimit (area.getX(), area.getRight(), rawA), xb = juce::jlimit (area.getX(), area.getRight(), rawB);
                const float top = wave.getY(), bottom = area.getBottom();
                g.setColour (theme::bg0.withAlpha (0.62f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (area.getX(), top, xa, bottom));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xb, top, area.getRight(), bottom));
                g.setColour (theme::sig);
                if (rawA == xa) g.drawLine (xa, top, xa, bottom, 1.5f);
                if (rawB == xb) g.drawLine (xb, top, xb, bottom, 1.5f);
                g.setFont (theme::font (10.5f, true));
                g.drawText (dragSel ? juce::String ("release to use this section") : juce::String ("SECTION"),
                            juce::Rectangle<float> (xa + 4.0f, wave.getBottom() - 14.0f, 160.0f, 12.0f), juce::Justification::centredLeft);
            }
        }

        if (playhead >= viewStart && playhead <= viewEnd())
        {
            const float x = xOf (l, playhead);
            g.setColour (playing ? theme::sig : theme::text);
            g.drawLine (x, wave.getY(), x, area.getBottom(), playing ? 1.5f : 1.0f);
            // a handle on top, so it reads as a playhead you can move
            juce::Path tri;
            tri.addTriangle (x - 5.0f, wave.getY(), x + 5.0f, wave.getY(), x, wave.getY() + 7.0f);
            g.fillPath (tri);
        }

        if (busy)
        {
            if (clip.notes.empty() && lanes.empty())
            {
                g.setColour (theme::bg0.withAlpha (0.6f));
                g.fillRoundedRectangle (b, 8.0f);
                g.setColour (theme::text);
                g.setFont (theme::font (14.0f, true));
                g.drawText (busyText, b, juce::Justification::centred);
            }
            else
            {
                // keep showing the last result; just say it's updating
                auto pill = juce::Rectangle<float> (b.getRight() - 128.0f, b.getY() + 8.0f, 118.0f, 20.0f);
                g.setColour (theme::bg3);
                g.fillRoundedRectangle (pill, 10.0f);
                g.setColour (theme::sig);
                g.setFont (theme::font (11.0f, true));
                g.drawText ("Updating...", pill, juce::Justification::centred);
            }
        }
    }
}
