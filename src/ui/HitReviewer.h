#pragma once
#include "Theme.h"

namespace ht
{
    // Steps through every hit one sample got, so you can say whether each one is right.
    // Opens in a pop-up from the drum panel's "Check" button.
    class HitReviewer final : public juce::Component
    {
    public:
        struct HitRef { double seconds; int velocity; };

        std::function<std::vector<HitRef>()> getHits;           // current hits of this sample, in time order
        std::function<void (double seconds)> onShow, onHearInLoop, onHearAlone;
        std::function<void (double seconds, int velocity)> onRemove;
        std::function<void (double seconds, int velocity, int newLane)> onMove;
        std::vector<std::pair<int, juce::String>> lanes;         // lanes you can move a hit to
        juce::String sampleName;

        HitReviewer()
        {
            for (auto* b : { &prev, &next, &hearLoop, &hearAlone, &right, &notHit, &itsA })
                addAndMakeVisible (b);
            prev.setButtonText (juce::String::fromUTF8 ("\xe2\x80\xb9 Back"));
            next.setButtonText (juce::String::fromUTF8 ("Next \xe2\x80\xba"));
            hearLoop.setButtonText (juce::String::fromUTF8 ("\xe2\x96\xb6 In loop"));
            hearAlone.setButtonText (juce::String::fromUTF8 ("\xe2\x96\xb6 Alone"));
            right.setButtonText (juce::String::fromUTF8 ("\xe2\x9c\x93 Right"));
            notHit.setButtonText (juce::String::fromUTF8 ("\xe2\x9c\x97 Not this"));
            itsA.setButtonText (juce::String::fromUTF8 ("It's a... \xe2\x96\xbe"));
            right.setColour (juce::TextButton::buttonColourId, theme::sigDim);
            right.setTooltip ("This hit is right. Go to the next one.");
            notHit.setTooltip ("Remove this hit from the MIDI.");
            itsA.setTooltip ("It's a different drum: move the hit there.");

            prev.onClick = [this] { go (index - 1); };
            next.onClick = [this] { go (index + 1); };
            right.onClick = [this] { ++checkedCount; go (index + 1); };
            hearLoop.onClick = [this] { if (auto h = current()) if (onHearInLoop) onHearInLoop (h->seconds); };
            hearAlone.onClick = [this] { if (auto h = current()) if (onHearAlone) onHearAlone (h->seconds); };
            notHit.onClick = [this]
            {
                if (auto h = current())
                {
                    const auto hit = *h;
                    if (onRemove) onRemove (hit.seconds, hit.velocity);
                    reload (hit.seconds);   // stays on the hit that is now in this place
                }
            };
            itsA.onClick = [this]
            {
                auto h = current();
                if (! h) return;
                const auto hit = *h;
                juce::PopupMenu m;
                juce::Component::SafePointer<HitReviewer> safe (this);
                for (auto& [lane, name] : lanes)
                    m.addItem (name, [safe, hit, lane = lane]
                    {
                        if (safe == nullptr) return;
                        if (safe->onMove) safe->onMove (hit.seconds, hit.velocity, lane);
                        safe->reload (hit.seconds);
                    });
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&itsA));
            };
            setSize (330, 128);
        }

        void start()
        {
            hits = getHits ? getHits() : std::vector<HitRef>{};
            go (0);
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().reduced (10, 8);
            auto top = r.removeFromTop (18);
            g.setColour (theme::text);
            g.setFont (theme::font (13.0f, true));
            g.drawText ("Checking: " + sampleName, top, juce::Justification::centredLeft, true);
            auto line = r.removeFromTop (18);
            g.setFont (theme::font (11.5f));
            g.setColour (theme::text2);
            if (hits.empty())
                g.drawText ("No hits left on this sample.", line, juce::Justification::centredLeft);
            else
                g.drawText ("Hit " + juce::String (index + 1) + " of " + juce::String ((int) hits.size()) + "  at "
                                + juce::String (hits[(size_t) index].seconds, 2) + " s,  velocity " + juce::String (hits[(size_t) index].velocity),
                            line, juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10, 8);
            r.removeFromTop (40);
            auto row1 = r.removeFromTop (26);
            const int w1 = (row1.getWidth() - 12) / 4;
            prev.setBounds (row1.removeFromLeft (w1));
            row1.removeFromLeft (4);
            hearLoop.setBounds (row1.removeFromLeft (w1));
            row1.removeFromLeft (4);
            hearAlone.setBounds (row1.removeFromLeft (w1));
            row1.removeFromLeft (4);
            next.setBounds (row1);
            r.removeFromTop (6);
            auto row2 = r.removeFromTop (26);
            const int w2 = (row2.getWidth() - 8) / 3;
            right.setBounds (row2.removeFromLeft (w2));
            row2.removeFromLeft (4);
            notHit.setBounds (row2.removeFromLeft (w2));
            row2.removeFromLeft (4);
            itsA.setBounds (row2);
        }

    private:
        const HitRef* current() const { return juce::isPositiveAndBelow (index, (int) hits.size()) ? &hits[(size_t) index] : nullptr; }

        void reload (double nearSeconds)
        {
            hits = getHits ? getHits() : std::vector<HitRef>{};
            int i = 0;
            while (i < (int) hits.size() && hits[(size_t) i].seconds < nearSeconds - 0.01) ++i;
            go (juce::jmin (i, (int) hits.size() - 1));
        }

        void go (int i)
        {
            index = hits.empty() ? 0 : juce::jlimit (0, (int) hits.size() - 1, i);
            const bool any = ! hits.empty();
            for (auto* b : { &hearLoop, &hearAlone, &right, &notHit, &itsA }) b->setEnabled (any);
            prev.setEnabled (any && index > 0);
            next.setEnabled (any && index + 1 < (int) hits.size());
            if (auto h = current())
            {
                if (onShow) onShow (h->seconds);
                if (onHearInLoop) onHearInLoop (h->seconds);
            }
            repaint();
        }

        std::vector<HitRef> hits;
        int index = 0, checkedCount = 0;
        juce::TextButton prev, next, hearLoop, hearAlone, right, notHit, itsA;
    };
}
