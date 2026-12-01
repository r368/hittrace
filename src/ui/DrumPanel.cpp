#include "DrumPanel.h"

namespace ht
{
    class DrumPanel::Row final : public juce::Component
    {
    public:
        Row (DrumPanel& o, const SampleInfo& i, bool ranged, bool ignore) : owner (o), info (i), showRange (ranged), isIgnore (ignore)
        {
            for (auto* b : { &play, &remove, &inLoop, &prev, &next, &check })
                addAndMakeVisible (b);
            play.setButtonText (juce::String::fromUTF8 ("\xe2\x96\xb6"));
            play.setTooltip ("Hear this sample on its own (it plays twice).");
            remove.setButtonText (juce::String::fromUTF8 ("\xc3\x97"));
            remove.setTooltip ("Take this sample off the drum (it stays in the sample list).");
            inLoop.setButtonText ("In loop");
            inLoop.setTooltip ("Hear it in the loop, with whatever is playing around it.");
            prev.setButtonText (juce::String::fromUTF8 ("\xe2\x80\xb9"));
            next.setButtonText (juce::String::fromUTF8 ("\xe2\x80\xba"));
            prev.setTooltip ("Use another hit of this sound from the loop as the sample. Try a few to find the clearest.");
            next.setTooltip (prev.getTooltip());
            prev.setEnabled (info.examples > 1);
            next.setEnabled (info.examples > 1);
            inLoop.setEnabled (info.fromLoop || info.hits > 0);
            check.setButtonText ("Check " + juce::String (info.hits));
            check.setTooltip ("Go through every hit this sample got, one at a time: hear it, keep it, remove it, or say what it really is.");
            check.setEnabled (info.hits > 0 && ! isIgnore);
            play.onClick = [this] { if (owner.onPlay) owner.onPlay (info.index); };
            remove.onClick = [this] { if (owner.onUnassign) owner.onUnassign (info.index); };
            inLoop.onClick = [this] { if (owner.onPlayInLoop) owner.onPlayInLoop (info.index); };
            prev.onClick = [this] { if (owner.onStepExample) owner.onStepExample (info.index, -1); };
            next.onClick = [this] { if (owner.onStepExample) owner.onStepExample (info.index, 1); };
            check.onClick = [this] { if (owner.onCheckHits) owner.onCheckHits (info.index); };

            if (! isIgnore)
            {
                addAndMakeVisible (match);
                match.setSliderStyle (juce::Slider::LinearHorizontal);
                match.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                match.setRange (-50.0, 50.0, 1.0);
                match.setDoubleClickReturnValue (true, 0.0);
                match.getProperties().set ("bipolar", true);
                match.setValue (info.sensitivity * 100.0, juce::dontSendNotification);
                match.setTooltip ("How much a hit has to sound like this sample to count as it. Left: stricter, fewer hits. "
                                  "Right: looser, more hits. Double-click to reset.");
                match.onValueChange = [this] { info.sensitivity = (float) match.getValue() / 100.0f; repaint(); };
                match.onDragEnd = [this] { if (owner.onSampleSensitivity) owner.onSampleSensitivity (info.index, info.sensitivity); };
            }

            if (showRange)
            {
                addAndMakeVisible (range);
                range.setSliderStyle (juce::Slider::TwoValueHorizontal);
                range.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                range.setRange (1.0, 127.0, 1.0);
                range.setMinAndMaxValues (info.lo, info.hi, juce::dontSendNotification);
                range.setTooltip ("Velocity range for this sample. Hits that sound like it get velocities in this range: "
                                  "its loudest hit gets the top, quieter hits go lower.");
                range.onValueChange = [this]
                {
                    info.lo = (int) range.getMinValue();
                    info.hi = (int) range.getMaxValue();
                    repaint();
                };
                range.onDragEnd = [this] { if (owner.onRange) owner.onRange (info.index, info.lo, info.hi); };
            }
        }

        static int heightFor (bool ranged, bool ignore) { return 6 + 22 + 4 + 22 + (ignore ? 0 : 24) + (ranged ? 24 : 0) + 8; }

        void resized() override
        {
            auto b = getLocalBounds().reduced (8, 6);
            auto top = b.removeFromTop (22);
            play.setBounds (top.removeFromLeft (26));
            remove.setBounds (top.removeFromRight (24));
            b.removeFromTop (4);
            auto mid = b.removeFromTop (22);
            inLoop.setBounds (mid.removeFromLeft (58));
            mid.removeFromLeft (6);
            prev.setBounds (mid.removeFromLeft (22));
            exampleText = mid.removeFromLeft (44);
            next.setBounds (mid.removeFromLeft (22));
            mid.removeFromLeft (6);
            check.setBounds (mid);
            if (! isIgnore)
            {
                b.removeFromTop (4);
                auto m = b.removeFromTop (20);
                matchLabel = m.removeFromLeft (46);
                matchValue = m.removeFromRight (40);
                match.setBounds (m);
            }
            if (showRange)
            {
                b.removeFromTop (4);
                auto r = b.removeFromTop (20);
                rangeLabel = r.removeFromLeft (46);
                rangeValue = r.removeFromRight (40);
                range.setBounds (r);
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (theme::bg2);
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0, 2), 6.0f);
            auto b = getLocalBounds().reduced (8, 6);
            auto top = b.removeFromTop (22).withTrimmedLeft (32).withTrimmedRight (28);
            g.setColour (theme::text);
            g.setFont (theme::font (13.0f, true));
            g.drawText (info.name, top, juce::Justification::centredLeft, true);

            g.setFont (theme::font (11.5f));
            g.setColour (info.examples > 1 ? theme::text2 : theme::text3);
            g.drawText (info.examples > 1 ? juce::String (info.exampleIndex + 1) + "/" + juce::String (info.examples) : juce::String ("1/1"),
                        exampleText, juce::Justification::centred);

            g.setFont (theme::label (9.5f));
            g.setColour (theme::text3);
            if (! isIgnore)
            {
                g.drawText ("MATCH", matchLabel, juce::Justification::centredLeft);
                const int v = juce::roundToInt (info.sensitivity * 100.0f);
                g.setColour (v == 0 ? theme::text3 : theme::sig);
                g.setFont (theme::font (11.0f, true));
                g.drawText (v == 0 ? juce::String ("normal") : v < 0 ? "strict " + juce::String (-v) : "loose " + juce::String (v),
                            matchValue, juce::Justification::centredRight);
            }
            if (showRange)
            {
                g.setColour (theme::text3);
                g.setFont (theme::label (9.5f));
                g.drawText ("VELOCITY", rangeLabel, juce::Justification::centredLeft);
                g.setColour (theme::sig);
                g.setFont (theme::font (11.0f, true));
                g.drawText (juce::String (info.lo) + "-" + juce::String (info.hi), rangeValue, juce::Justification::centredRight);
            }
        }

        DrumPanel& owner;
        SampleInfo info;
        bool showRange, isIgnore;
        juce::TextButton play, remove, inLoop, prev, next, check;
        juce::Slider match, range;
        juce::Rectangle<int> exampleText, matchLabel, matchValue, rangeLabel, rangeValue;
    };

    DrumPanel::DrumPanel()
    {
        addChildComponent (sens);
        sens.setRange (-50.0, 50.0, 1.0);
        sens.setDoubleClickReturnValue (true, 0.0);
        sens.getProperties().set ("bipolar", true);
        sens.setTextValueSuffix ("");
        sens.textFromValueFunction = [] (double v) { return v == 0.0 ? juce::String ("same as main") : (v > 0 ? "+" : "") + juce::String ((int) v); };
        sens.valueFromTextFunction = [] (const juce::String& t) { return t.retainCharacters ("-0123456789").getDoubleValue(); };
        sens.setTooltip ("Sensitivity just for this drum, on top of the main Sensitivity. Up finds quieter hits of this drum, down drops more.");
        sens.onDragEnd = [this] { if (onLaneSensitivity && state.lane >= 0) onLaneSensitivity (state.lane, (float) sens.getValue() / 100.0f); };
        sens.onValueChange = [this] { if (! sens.isMouseButtonDown() && onLaneSensitivity && state.lane >= 0) onLaneSensitivity (state.lane, (float) sens.getValue() / 100.0f); };

        addAndMakeVisible (rowView);
        rowView.setViewedComponent (&rowHolder, false);
        rowView.setScrollBarsShown (true, false);
        rowView.setScrollBarThickness (8);

        addChildComponent (addButton);
        addButton.onClick = [this] { if (onAddToLane) onAddToLane (state.isIgnore ? -2 : state.lane); };
    }

    DrumPanel::~DrumPanel() { rows.clear(); }

    void DrumPanel::clear()
    {
        hasState = false;
        tabs.clear();
        rows.clear();
        sens.setVisible (false);
        addButton.setVisible (false);
        repaint();
    }

    void DrumPanel::show (const State& s)
    {
        state = s;
        hasState = true;

        tabs.clear();
        if (s.lanes.size() > 1)
            for (size_t i = 0; i < s.lanes.size(); ++i)
            {
                auto* t = tabs.add (new juce::TextButton (s.lanes[i].second + (s.laneCounts[i] > 0 ? " (" + juce::String (s.laneCounts[i]) + ")" : "")));
                t->setClickingTogglesState (false);
                t->setToggleState (s.lanes[i].first == s.lane, juce::dontSendNotification);
                const int lane = s.lanes[i].first;
                t->onClick = [this, lane] { if (onLaneTab) onLaneTab (lane); };
                addAndMakeVisible (t);
            }

        rows.clear();
        for (auto& info : s.samples)
            rowHolder.addAndMakeVisible (rows.add (new Row (*this, info, ! s.isIgnore && s.samples.size() > 1, s.isIgnore)));

        sens.setVisible (! s.isIgnore);
        sens.setValue (s.laneSensitivity * 100.0, juce::dontSendNotification);
        sens.updateText();
        addButton.setVisible (true);
        addButton.setButtonText (s.isIgnore ? "Add a sound to ignore" : "Add sample to this drum");
        resized();
        repaint();
    }

    void DrumPanel::resized()
    {
        auto b = getLocalBounds().reduced (12);
        b.removeFromTop (54);
        if (! tabs.isEmpty())
        {
            auto t = b.removeFromTop (tabs.size() > 2 ? 60 : 28);
            const int perRow = tabs.size() > 2 ? 2 : tabs.size();
            const int w = (t.getWidth() - 4 * (perRow - 1)) / perRow;
            for (int i = 0; i < tabs.size(); ++i)
                tabs[i]->setBounds (t.getX() + (i % perRow) * (w + 4), t.getY() + (i / perRow) * 32, w, 28);
            b.removeFromTop (10);
        }
        b.removeFromTop (18);
        // bottom: add button, then the drum's own sensitivity and info
        auto bottom = b.removeFromBottom (state.isIgnore ? 34 : 34 + 112);
        addButton.setBounds (bottom.removeFromTop (28));
        bottom.removeFromTop (12);
        infoY = bottom.getY();
        sens.setBounds (bottom.getX(), infoY + 16, 96, 84);

        const int rh = Row::heightFor (! state.isIgnore && rows.size() > 1, state.isIgnore);
        rowView.setBounds (b);
        const bool scroll = rows.size() * rh > b.getHeight();
        rowHolder.setSize (b.getWidth() - (scroll ? 10 : 0), rows.size() * rh);
        for (int i = 0; i < rows.size(); ++i)
            rows[i]->setBounds (0, i * rh, rowHolder.getWidth(), rh);
    }

    void DrumPanel::paint (juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (theme::bg1);
        g.fillRoundedRectangle (b, 8.0f);
        g.setColour (theme::line);
        g.drawRoundedRectangle (b.reduced (0.5f), 8.0f, 1.0f);

        auto r = getLocalBounds().reduced (12);
        g.setColour (theme::text3);
        g.setFont (theme::label());
        g.drawText ("DRUM", r.removeFromTop (16), juce::Justification::centredLeft);

        if (! hasState)
        {
            g.setColour (theme::text3);
            g.setFont (theme::font (12.5f));
            g.drawFittedText ("Click a drum on the kit to see its samples, velocity ranges and settings.",
                              r.withTrimmedTop (10), juce::Justification::centredTop, 6);
            return;
        }

        g.setColour (theme::text);
        g.setFont (theme::font (19.0f, true));
        g.drawText (state.title, r.removeFromTop (30), juce::Justification::centredLeft);

        auto list = getLocalBounds().reduced (12).withTrimmedTop (54 + (tabs.isEmpty() ? 0 : (tabs.size() > 2 ? 70 : 38)));
        g.setColour (theme::text3);
        g.setFont (theme::label());
        g.drawText (state.isIgnore ? "SOUNDS TO IGNORE" : (state.samples.size() > 1 ? "SAMPLES (SET EACH ONE'S VELOCITY RANGE)" : "SAMPLE"),
                    list.removeFromTop (16), juce::Justification::centredLeft);
        if (state.samples.empty())
        {
            g.setColour (theme::text3);
            g.setFont (theme::font (12.5f));
            g.drawFittedText (state.isIgnore ? "Drop sounds here that are in the loop but shouldn't become MIDI (bass notes, a vocal, a room tone). They help HitTrace tell them apart from your drums."
                                             : "No sample yet. Drag one from the list onto this drum.",
                              list.withTrimmedTop (6).removeFromTop (60), juce::Justification::topLeft, 4);
        }

        if (! state.isIgnore)
        {
            g.setColour (theme::text3);
            g.setFont (theme::label());
            g.drawText ("SENSITIVITY", juce::Rectangle<int> (12, infoY, 96, 14), juce::Justification::centred);
            auto info = juce::Rectangle<int> (124, infoY, getWidth() - 136, 96);
            g.setFont (theme::label());
            g.drawText ("MIDI NOTE", info.removeFromTop (14), juce::Justification::centredLeft);
            g.setColour (theme::text);
            g.setFont (theme::font (15.0f, true));
            g.drawText (state.noteText, info.removeFromTop (22), juce::Justification::centredLeft);
            info.removeFromTop (8);
            g.setColour (theme::text3);
            g.setFont (theme::label());
            g.drawText ("HITS FOUND", info.removeFromTop (14), juce::Justification::centredLeft);
            g.setColour (state.hits > 0 ? theme::sig : theme::text2);
            g.setFont (theme::font (15.0f, true));
            g.drawText (juce::String (state.hits), info.removeFromTop (22), juce::Justification::centredLeft);
        }
    }
}
