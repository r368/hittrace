#include "Clip.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace ht
{
    double estimateTempo (const std::vector<float>& odf, double fps, double duration, double hint)
    {
        // The DAW's tempo wins when the loop is a whole number of bars long at it (or at half/double it).
        if (hint > 20.0)
            for (double h : { hint, hint * 0.5, hint * 2.0 })
            {
                const double bars = duration * h / 240.0;
                if (h >= 50.0 && h <= 250.0 && bars >= 0.9 && std::abs (bars - std::round (bars)) < 0.02 * std::round (bars))
                    return h;
            }

        if (odf.size() < 16)
            return 120.0;

        std::vector<float> x = odf;
        const float mean = std::accumulate (x.begin(), x.end(), 0.0f) / (float) x.size();
        for (auto& v : x) v -= mean;

        auto ac = [&] (double lag)
        {
            // Autocorrelation at a fractional lag (linear interpolation), normalised by overlap.
            if (lag < 1.0 || lag >= (double) x.size() - 1) return 0.0;
            double s = 0.0;
            const int n = (int) x.size() - (int) std::ceil (lag) - 1;
            const int li = (int) lag;
            const double fr = lag - li;
            for (int i = 0; i < n; ++i)
                s += x[(size_t) i] * ((1.0 - fr) * x[(size_t) (i + li)] + fr * x[(size_t) (i + li + 1)]);
            return s / juce::jmax (1, n);
        };

        auto score = [&] (double bpm)
        {
            const double beat = 60.0 / bpm * fps;
            const double s = ac (beat) + 0.5 * ac (beat * 2.0) + 0.5 * ac (beat * 0.5) + 0.25 * ac (beat * 4.0);
            const double prior = 1.0 - 0.25 * std::abs (std::log2 (bpm / 115.0));   // most loops sit around 85-160
            return s * prior;
        };

        double best = 120.0, bestScore = -1.0e30;
        for (double bpm = 70.0; bpm <= 180.0; bpm += 0.5)
            if (const double s = score (bpm); s > bestScore) { bestScore = s; best = bpm; }

        // Loops are usually a whole number of bars long: if one of those tempos fits nearly as well, it's exact.
        double loopBest = 0.0, loopScore = -1.0e30;
        for (int bars : { 1, 2, 4, 8, 16, 32 })
        {
            const double bpm = bars * 4.0 * 60.0 / duration;
            if (bpm < 68.0 || bpm > 185.0) continue;
            if (const double s = score (bpm); s > loopScore) { loopScore = s; loopBest = bpm; }
        }
        if (loopBest > 0.0 && loopScore >= 0.5 * bestScore)
            best = loopBest;

        // Otherwise, of the detected tempo and its half/double, take the one nearest the hint.
        if (hint > 20.0 && std::abs (best - loopBest) > 1.0e-9)
        {
            double pick = best;
            for (double c : { best * 0.5, best * 2.0 })
                if (std::abs (std::log2 (c / hint)) < std::abs (std::log2 (pick / hint))) pick = c;
            best = pick;
        }
        return best;
    }

    Clip makeClip (const std::vector<HitDetector::Hit>& hits, const std::vector<float>& flux, double duration,
                   const ClipSettings& s)
    {
        Clip clip;
        clip.bpmDetected = s.bpm <= 0.0;
        clip.bpm = clip.bpmDetected ? estimateTempo (flux, framesPerSecond, duration, s.tempoHint) : s.bpm;
        const double beatSec = 60.0 / clip.bpm;

        double first = hits.empty() ? 0.0 : hits.front().seconds;
        for (auto& h : hits) first = std::min (first, h.seconds);
        clip.beatOffset = s.startBeatOffset;
        clip.startSeconds = (! s.startAtFirstHit || s.startBeatOffset != 0.0 || first < 0.02 || first > beatSec * 0.75) ? 0.0 : first;

        const double totalBeats = s.startBeatOffset + (duration - clip.startSeconds) / beatSec;
        const double barsExact = totalBeats / 4.0;
        clip.bars = juce::jmax (1, std::abs (barsExact - std::round (barsExact)) < 0.15 ? (int) std::lround (barsExact)
                                                                                         : (int) std::ceil (barsExact));
        const double loopBeats = clip.bars * 4.0;

        for (auto& h : hits)
        {
            ClipNote n;
            n.seconds = h.seconds;
            n.drum = h.drum;
            n.sample = h.sample;
            n.velocity = h.velocity;
            n.confidence = h.confidence;
            n.manual = h.manual;
            n.beat = s.startBeatOffset + (h.seconds - clip.startSeconds) / beatSec;
            if (s.grid > 0)
            {
                const double snapped = std::round (n.beat * s.grid) / s.grid;
                n.beat += (snapped - n.beat) * juce::jlimit (0.0f, 1.0f, s.strength);
            }
            if (n.beat < -0.13 || n.beat >= loopBeats - 1.0e-6) continue;
            n.beat = std::max (0.0, n.beat);

            // Two hits of one drum landing on the same step: keep the louder.
            bool dup = false;
            for (auto& o : clip.notes)
                if (o.drum == n.drum && std::abs (o.beat - n.beat) < (s.grid > 0 && s.strength >= 0.99f ? 1.0e-6 : 0.02))
                {
                    if (n.velocity > o.velocity) o = n;
                    dup = true;
                    break;
                }
            if (! dup) clip.notes.push_back (n);
        }
        std::sort (clip.notes.begin(), clip.notes.end(), [] (const ClipNote& a, const ClipNote& b) { return a.beat < b.beat; });
        return clip;
    }

    juce::MidiFile Clip::toMidiFile (const std::function<int (int)>& noteForDrum, int channel) const
    {
        constexpr int tpq = 960;
        juce::MidiMessageSequence seq;
        seq.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / bpm)), 0.0);
        seq.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4), 0.0);
        for (auto& n : notes)
        {
            const int note = noteForDrum ? noteForDrum (n.drum) : -1;
            if (note < 0 || note > 127) continue;
            const double on = std::round (n.beat * tpq);
            seq.addEvent (juce::MidiMessage::noteOn (channel, note, (juce::uint8) juce::jlimit (1, 127, n.velocity)), on);
            seq.addEvent (juce::MidiMessage::noteOff (channel, note), on + tpq / 8);
        }
        auto end = juce::MidiMessage::endOfTrack();
        end.setTimeStamp (bars * 4.0 * tpq);
        seq.addEvent (end);
        seq.sort();
        seq.updateMatchedPairs();
        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (tpq);
        mf.addTrack (seq);
        return mf;
    }
}
