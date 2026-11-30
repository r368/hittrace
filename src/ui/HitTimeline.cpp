#include "HitTimeline.h"
#include <set>

namespace ht
{
    void HitTimeline::setAudio (const std::vector<float>* mono, double seconds)
    {
        peaks.clear();
        duration = seconds;
        if (mono != nullptr && ! mono->empty())
        {
            constexpr int cols = 2400;
            peaks.assign (cols, 0.0f);
            const double per = (double) mono->size() / cols;
            for (int c = 0; c < cols; ++c)
            {
                const auto a = (size_t) (c * per), b = std::min (mono->size(), (size_t) ((c + 1) * per) + 1);
                float m = 0.0f;
                for (size_t i = a; i < b; ++i) m = std::max (m, std::abs ((*mono)[i]));
                peaks[(size_t) c] = m;
            }
            const float top = *std::max_element (peaks.begin(), peaks.end());
            if (top > 0.0f) for (auto& p : peaks) p /= top;
        }
        repaint();
    }

    void HitTimeline::setClip (const Clip& c, std::function<juce::String (int)> laneName)
    {
        clip = c;
        std::set<int> used;
        for (auto& n : clip.notes) used.insert (n.drum);
        lanes.assign (used.begin(), used.end());
        laneNames.clear();
        for (int l : lanes) laneNames.push_back (laneName (l));
        repaint();
    }

    void HitTimeline::paint (juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (theme::bg1);
        g.fillRoundedRectangle (b, 8.0f);
        g.setColour (fileHover ? theme::sig : theme::line);
        g.drawRoundedRectangle (b.reduced (0.5f), 8.0f, fileHover ? 2.0f : 1.0f);

        if (peaks.empty() || duration <= 0.0)
        {
            g.setColour (fileHover ? theme::sig : theme::text3);
            g.setFont (theme::font (14.0f, true));
            g.drawText (emptyText, b, juce::Justification::centred);
            return;
        }

        auto area = b.reduced (8.0f);
        auto labels = area.removeFromLeft (96.0f);
        auto wave = area.removeFromTop (juce::jmax (40.0f, area.getHeight() * (lanes.empty() ? 1.0f : 0.34f)));
        area.removeFromTop (4.0f);

        auto xOf = [&] (double sec) { return area.getX() + (float) (sec / duration) * area.getWidth(); };

        // beat grid
        if (clip.bpm > 0.0)
        {
            const double totalBeats = clip.secondsToBeat (duration);
            for (int beat = 0; beat <= (int) std::ceil (totalBeats); ++beat)
            {
                const float x = xOf (clip.beatToSeconds (beat));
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

        // waveform
        g.setColour (theme::text3.withAlpha (0.7f));
        const int cols = (int) wave.getWidth();
        for (int x = 0; x < cols; ++x)
        {
            const auto i0 = (size_t) ((double) x / cols * peaks.size());
            const auto i1 = std::max (i0 + 1, (size_t) ((double) (x + 1) / cols * peaks.size()));
            float m = 0.0f;
            for (size_t i = i0; i < i1 && i < peaks.size(); ++i) m = std::max (m, peaks[i]);
            const float h = m * wave.getHeight() * 0.48f;
            g.fillRect (wave.getX() + (float) x, wave.getCentreY() - h, 1.0f, std::max (1.0f, h * 2.0f));
        }
        g.setColour (theme::text3);
        g.setFont (theme::label (9.0f));
        g.drawText ("LOOP", labels.withHeight (wave.getHeight()), juce::Justification::centredLeft);

        // lanes
        if (! lanes.empty())
        {
            const float rowH = std::min (22.0f, area.getHeight() / (float) lanes.size());
            for (size_t li = 0; li < lanes.size(); ++li)
            {
                const float y = area.getY() + (float) li * rowH;
                g.setColour (li % 2 ? theme::bg1 : theme::bg2.withAlpha (0.5f));
                g.fillRect (area.getX(), y, area.getWidth(), rowH);
                g.setColour (theme::laneColour (lanes[li]));
                g.fillEllipse (labels.getX(), y + rowH * 0.5f - 3.0f, 6.0f, 6.0f);
                g.setColour (theme::text2);
                g.setFont (theme::font (juce::jmin (11.5f, rowH * 0.6f)));
                g.drawText (laneNames[li], juce::Rectangle<float> (labels.getX() + 10.0f, y, labels.getWidth() - 12.0f, rowH),
                            juce::Justification::centredLeft, true);
            }
            for (auto& n : clip.notes)
            {
                const auto it = std::find (lanes.begin(), lanes.end(), n.drum);
                if (it == lanes.end()) continue;
                const float y = area.getY() + (float) (it - lanes.begin()) * rowH;
                const float x = xOf (clip.beatToSeconds (n.beat));
                const float h = std::max (3.0f, (rowH - 4.0f) * (float) n.velocity / 127.0f);
                g.setColour (theme::laneColour (n.drum));
                g.fillRoundedRectangle (x - 2.0f, y + rowH - 2.0f - h, 4.0f, h, 1.5f);
            }
        }

        if (playhead >= 0.0)
        {
            g.setColour (theme::sig);
            const float x = xOf (playhead);
            g.drawLine (x, wave.getY(), x, area.getBottom(), 1.5f);
        }

        if (busy)
        {
            g.setColour (theme::bg0.withAlpha (0.6f));
            g.fillRoundedRectangle (b, 8.0f);
            g.setColour (theme::text);
            g.setFont (theme::font (14.0f, true));
            g.drawText (busyText, b, juce::Justification::centred);
        }
    }
}
