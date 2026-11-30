#include "DrumPanel.h"

namespace ht
{
    class DrumPanel::Row final : public juce::Component
    {
    public:
        Row (DrumPanel& o, const SampleInfo& i, bool ranged) : owner (o), info (i), showRange (ranged)
        {
            addAndMakeVisible (play);
            addAndMakeVisible (remove);
            play.setButtonText (juce::String::fromUTF8 ("\xe2\x96\xb6"));
            remove.setButtonText ("Remove");
            remove.setTooltip ("Take this sample off the drum (it stays in the sample list).");
            play.onClick = [this] { if (owner.onPlay) owner.onPlay (info.index); };
            remove.onClick = [this] { if (owner.onUnassign) owner.onUnassign (info.index); };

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

        void resized() override
        {
            auto b = getLocalBounds().reduced (8, 6);
            auto top = b.removeFromTop (22);
            play.setBounds (top.removeFromLeft (26));
            remove.setBounds (top.removeFromRight (64));
            if (showRange)
            {
                b.removeFromTop (18);
                range.setBounds (b.removeFromTop (20));
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (theme::bg2);
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0, 2), 6.0f);
            auto b = getLocalBounds().reduced (8, 6);
            auto top = b.removeFromTop (22).withTrimmedLeft (32).withTrimmedRight (70);
            g.setColour (theme::text);
            g.setFont (theme::font (13.0f, true));
            g.drawText (info.name, top, juce::Justification::centredLeft, true);
            if (showRange)
            {
                auto lab = b.removeFromTop (18);
                g.setColour (theme::text3);
                g.setFont (theme::label (9.5f));
                g.drawText ("VELOCITY RANGE", lab, juce::Justification::centredLeft);
                g.setColour (theme::sig);
                g.setFont (theme::font (12.0f, true));
                g.drawText (juce::String (info.lo) + " - " + juce::String (info.hi), lab, juce::Justification::centredRight);
            }
        }

        DrumPanel& owner;
        SampleInfo info;
        bool showRange;
        juce::TextButton play, remove;
        juce::Slider range;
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

        addChildComponent (addButton);
        addButton.onClick = [this] { if (onAddToLane) onAddToLane (state.isIgnore ? -2 : state.lane); };
    }

    DrumPanel::~DrumPanel() = default;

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
            addAndMakeVisible (rows.add (new Row (*this, info, ! s.isIgnore && s.samples.size() > 1)));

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
        const int rh = rows.size() > 1 ? 66 : 38;
        for (auto* r : rows)
            r->setBounds (b.removeFromTop (rh));
        b.removeFromTop (6);
        addButton.setBounds (b.removeFromTop (28));
        b.removeFromTop (14);
        infoY = b.getY();
        sens.setBounds (b.getX(), infoY + 16, 96, 84);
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
