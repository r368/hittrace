// HitTrace engine tests: renders drum loops from synthetic one-shots with known hits, runs the
// detector and scores it. Exit code 0 = all checks passed.

#include "../src/engine/HitDetector.h"
#include "../src/engine/Clip.h"
#include <juce_dsp/juce_dsp.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include <map>

using namespace ht;

namespace
{
    int failures = 0;
    void check (bool ok, const juce::String& what)
    {
        std::printf ("%s  %s\n", ok ? "  ok  " : "FAIL  ", what.toRawUTF8());
        if (! ok) ++failures;
    }

    constexpr double sr = 44100.0;
    enum Drum { Kick = 0, Snare = 1, HatC = 5, HatO = 7, Tom = 9, Crash = 13, Clap = 4 };

    struct Voice
    {
        float pitch = 1.0f, decay = 1.0f, bright = 1.0f;
        int seed = 1;
    };

    // ---- synthetic one-shots ---------------------------------------------------------
    std::vector<float> noise (int n, int seed)
    {
        juce::Random r (seed);
        std::vector<float> x ((size_t) n);
        for (auto& v : x) v = r.nextFloat() * 2.0f - 1.0f;
        return x;
    }

    void filter (std::vector<float>& x, juce::IIRCoefficients c, int passes = 1)
    {
        for (int p = 0; p < passes; ++p) { juce::IIRFilter f; f.setCoefficients (c); f.processSamples (x.data(), (int) x.size()); }
    }

    std::vector<float> makeDrum (int drum, Voice v = {})
    {
        const auto pi2 = juce::MathConstants<double>::twoPi;
        int n = (int) (sr * 0.5);
        std::vector<float> x;
        if (drum == Kick)
        {
            x.assign ((size_t) n, 0.0f);
            double ph = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                const double f = v.pitch * (48.0 + 110.0 * std::exp (-t * 30.0));
                ph += pi2 * f / sr;
                x[(size_t) i] = (float) (std::sin (ph) * std::exp (-t * 9.0 / v.decay));
            }
            auto click = noise (300, v.seed);
            filter (click, juce::IIRCoefficients::makeBandPass (sr, 3000.0 * v.bright, 1.0));
            for (int i = 0; i < 300; ++i) x[(size_t) i] += 0.5f * click[(size_t) i] * (float) std::exp (-i / 60.0);
        }
        else if (drum == Snare || drum == Clap)
        {
            x = noise (n, v.seed + 7);
            filter (x, juce::IIRCoefficients::makeHighPass (sr, drum == Clap ? 900.0 : 1500.0 * v.bright));
            if (drum == Clap) filter (x, juce::IIRCoefficients::makeLowPass (sr, 2500.0));
            else              filter (x, juce::IIRCoefficients::makeLowPass (sr, 9000.0 * v.bright));
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                double env = std::exp (-t * 22.0 / v.decay);
                if (drum == Clap) env = (t < 0.01 ? 1.0 : t < 0.02 ? 0.6 : t < 0.03 ? 1.0 : std::exp (-(t - 0.03) * 30.0));
                x[(size_t) i] = (float) (x[(size_t) i] * env * 1.3);
                if (drum == Snare)
                    x[(size_t) i] += (float) (0.7 * std::sin (pi2 * 185.0 * v.pitch * t) * std::exp (-t * 30.0 / v.decay));
            }
        }
        else if (drum == HatC || drum == HatO || drum == Crash)
        {
            if (drum == Crash) n = (int) (sr * 1.6);
            x = noise (n, v.seed + 13);
            const double hp = drum == Crash ? 3500.0 : 7000.0;
            filter (x, juce::IIRCoefficients::makeHighPass (sr, hp * v.bright), 2);
            const double rate = drum == HatC ? 70.0 : drum == HatO ? 7.0 : 2.2;
            for (int i = 0; i < n; ++i)
                x[(size_t) i] = (float) (x[(size_t) i] * std::exp (-(i / sr) * rate / v.decay) * (drum == Crash ? 0.9 : 0.8));
        }
        else if (drum == Tom)
        {
            x.assign ((size_t) n, 0.0f);
            double ph = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / sr;
                ph += pi2 * v.pitch * (105.0 + 30.0 * std::exp (-t * 20.0)) / sr;
                x[(size_t) i] = (float) (0.9 * std::sin (ph) * std::exp (-t * 7.0 / v.decay));
            }
            if (v.seed >= 40)   // real toms: the stick on the head makes a short click
            {
                auto click = noise (400, v.seed);
                filter (click, juce::IIRCoefficients::makeBandPass (sr, 1800.0, 0.8));
                for (int i = 0; i < 400; ++i) x[(size_t) i] += 0.35f * click[(size_t) i] * (float) std::exp (-i / 80.0);
            }
        }
        // short fade at the end, like any trimmed one-shot
        const int fade = juce::jmin ((int) x.size(), 441);
        for (int i = 0; i < fade; ++i) x[x.size() - 1 - (size_t) i] *= (float) i / (float) fade;
        return x;
    }

    void writeWav (const juce::File& f, const std::vector<float>& x)
    {
        juce::WavAudioFormat wav;
        juce::AudioBuffer<float> b (1, (int) x.size());
        b.copyFrom (0, 0, x.data(), (int) x.size());
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 1, 24, {}, 0));
        if (w != nullptr) { os.release(); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); }
    }

    // ---- loops ---------------------------------------------------------------------
    struct TruthHit { double seconds; int drum; int velocity; int variant; };

    std::vector<TruthHit> randomGroove (juce::Random& r, double bpm, int bars, bool toms, bool ghosts)
    {
        std::vector<TruthHit> h;
        const double step = 60.0 / bpm / 4.0;
        for (int s = 0; s < bars * 16; ++s)
        {
            const double t = std::max (0.0, s * step + (r.nextFloat() - 0.5f) * 0.006);   // a little human timing
            const int inBar = s % 16;
            auto vel = [&] (int lo, int hi) { return lo + r.nextInt (hi - lo + 1); };
            if (inBar == 0 || inBar == 10 || (inBar == 7 && r.nextBool()) || (inBar == 13 && r.nextFloat() < 0.3f))
                h.push_back ({ t, Kick, vel (65, 127), 0 });
            if (inBar == 4 || inBar == 12)
                h.push_back ({ t, Snare, vel (100, 127), 0 });
            else if (ghosts && (inBar == 6 || inBar == 15) && r.nextFloat() < 0.6f)
                h.push_back ({ t, Snare, vel (25, 50), 1 });
            if ((inBar % 2 == 0 || r.nextFloat() < 0.25f) && ! (s == 0 && bars > 1))   // the crash replaces the hat on beat 1
            {
                const bool open = inBar == 14 && r.nextBool();
                h.push_back ({ t, open ? HatO : HatC, vel (inBar % 4 == 0 ? 90 : 55, inBar % 4 == 0 ? 120 : 90), 0 });
            }
            if (toms && s >= bars * 16 - 4)
                h.push_back ({ t, Tom, vel (55, 127), 0 });
            if (s == 0 && bars > 1)
                h.push_back ({ t + 0.002, Crash, 110, 0 });
        }
        return h;
    }

    using Kit = std::map<int, std::vector<std::vector<float>>>;   // drum -> variants

    std::vector<float> render (const std::vector<TruthHit>& hits, const Kit& kit, double seconds)
    {
        std::vector<float> out ((size_t) (seconds * sr) + (size_t) sr * 2, 0.0f);
        for (auto& h : hits)
        {
            const auto& vars = kit.at (h.drum);
            const auto& smp = vars[(size_t) juce::jmin (h.variant, (int) vars.size() - 1)];
            const float g = std::pow ((float) h.velocity / 127.0f, 1.5f) * 0.5f;
            const auto at = (size_t) std::lround (h.seconds * sr);
            for (size_t i = 0; i < smp.size() && at + i < out.size(); ++i) out[at + i] += g * smp[i];
        }
        out.resize ((size_t) (seconds * sr));
        return out;
    }

    void addBackground (std::vector<float>& x, double bpm)
    {
        const auto pi2 = juce::MathConstants<double>::twoPi;
        const double notes[] = { 55.0, 55.0, 65.4, 49.0 };
        const double beat = 60.0 / bpm;
        double ph = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double t = i / sr;
            const int b = (int) (t / (beat * 2.0));
            const double f = notes[b % 4];
            ph += pi2 * f / sr;
            const double inNote = std::fmod (t, beat * 2.0);
            const double bass = 0.25 * std::sin (ph) * std::min (1.0, inNote * 40.0);
            const double pad = 0.05 * (std::sin (pi2 * 220.0 * t) + std::sin (pi2 * 277.2 * t) + std::sin (pi2 * 329.6 * t));
            x[i] += (float) (bass + pad);
        }
    }

    struct Score { int tp = 0, fp = 0, fn = 0; double f1() const { return tp == 0 ? 0.0 : 2.0 * tp / (2.0 * tp + fp + fn); } };

    std::map<int, Score> score (const std::vector<TruthHit>& truth, const std::vector<HitDetector::Hit>& got,
                                std::vector<std::pair<int,int>>* velPairs = nullptr, int* sampleRight = nullptr,
                                const std::map<int,int>* variantToSample = nullptr)
    {
        std::map<int, Score> s;
        std::vector<bool> used (got.size(), false);
        for (auto& t : truth)
        {
            int best = -1; double bestD = 0.03;
            for (size_t i = 0; i < got.size(); ++i)
                if (! used[i] && got[i].drum == t.drum && std::abs (got[i].seconds - t.seconds) < bestD)
                { bestD = std::abs (got[i].seconds - t.seconds); best = (int) i; }
            if (best >= 0)
            {
                used[(size_t) best] = true; ++s[t.drum].tp;
                if (velPairs) velPairs->push_back ({ t.velocity, got[(size_t) best].velocity });
                if (std::getenv ("HT_VEL")) std::printf ("V %d %d %d %.1f\n", t.drum, t.velocity, got[(size_t) best].velocity, got[(size_t) best].db);
                if (sampleRight && variantToSample && variantToSample->count (t.drum * 10 + t.variant)
                    && variantToSample->at (t.drum * 10 + t.variant) == got[(size_t) best].sample) ++*sampleRight;
            }
            else ++s[t.drum].fn;
        }
        for (size_t i = 0; i < got.size(); ++i) if (! used[i]) ++s[got[i].drum].fp;
        return s;
    }

    double correlation (const std::vector<std::pair<int,int>>& p)
    {
        if (p.size() < 3) return 0.0;
        double mx = 0, my = 0;
        for (auto& [a, b] : p) { mx += a; my += b; }
        mx /= (double) p.size(); my /= (double) p.size();
        double sxy = 0, sxx = 0, syy = 0;
        for (auto& [a, b] : p) { sxy += (a - mx) * (b - my); sxx += (a - mx) * (a - mx); syy += (b - my) * (b - my); }
        return sxy / std::sqrt (sxx * syy + 1e-12);
    }

    juce::String drumName (int d)
    {
        switch (d) { case Kick: return "kick"; case Snare: return "snare"; case HatC: return "hat"; case HatO: return "open hat";
                     case Tom: return "tom"; case Crash: return "crash"; case Clap: return "clap"; default: return juce::String (d); }
    }

    struct RunResult { std::map<int, Score> total; double velCorr = 0.0; int sampleRight = 0, sampleTotal = 0; double ms = 0; };

    RunResult runSuite (const char* title, int loops, const Kit& loopKit, const std::vector<HitDetector::Sample>& given,
                        bool background, bool toms, bool ghosts, float sens, const std::vector<int>& scoredDrums,
                        const std::map<int,int>* variantToSample = nullptr)
    {
        RunResult rr;
        juce::Random r (99);
        std::vector<std::pair<int,int>> vp;
        for (int l = 0; l < loops; ++l)
        {
            const double bpm = 85.0 + r.nextInt (60);
            const int bars = 2;
            auto truth = randomGroove (r, bpm, bars, toms, ghosts);
            const double len = bars * 4 * 60.0 / bpm;
            auto audio = render (truth, loopKit, len);
            if (background) addBackground (audio, bpm);

            HitDetector::Options opt;
            opt.otherInstruments = background;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const auto an = HitDetector::analyse (audio, given, opt);
            HitDetector::PickSettings ps;
            ps.sensitivity = sens;
            const auto hits = HitDetector::pick (an, ps);
            rr.ms += juce::Time::getMillisecondCounterHiRes() - t0;

            if (std::getenv ("HT_FP"))
                for (auto& h : hits)
                {
                    bool real = false; juce::String near;
                    for (auto& t : truth)
                    {
                        real = real || (h.drum == t.drum && std::abs (h.seconds - t.seconds) < 0.03);
                        if (std::abs (h.seconds - t.seconds) < 0.03) near << drumName (t.drum) << "(" << t.velocity << ") ";
                    }
                    if (! real)
                    {
                        std::printf ("FP loop %d %.3f %s vel %d | truth here: %s |", l, h.seconds, drumName (h.drum).toRawUTF8(), h.velocity, near.toRawUTF8());
                        for (auto& c : an.candidates)
                            if (std::abs (c.seconds - h.seconds) < 0.02)
                                for (auto& d : c.drums) std::printf (" [%s %.0fdB sh%.2f cov%.2f nov%.2f]", drumName (d.drum).toRawUTF8(), d.db, d.share, d.coverage, d.novelty);
                        std::printf ("\n");
                    }
                }
            std::vector<TruthHit> scoredTruth;
            for (auto& t : truth)
                if (std::find (scoredDrums.begin(), scoredDrums.end(), t.drum) != scoredDrums.end()) scoredTruth.push_back (t);
            int right = 0;
            for (auto& [d, s] : score (scoredTruth, hits, &vp, &right, variantToSample))
            { rr.total[d].tp += s.tp; rr.total[d].fp += s.fp; rr.total[d].fn += s.fn; }
            rr.sampleRight += right;
            if (variantToSample)
                for (auto& t : scoredTruth) if (variantToSample->count (t.drum * 10 + t.variant)) ++rr.sampleTotal;
        }
        rr.velCorr = correlation (vp);
        rr.ms /= loops;

        juce::String line = juce::String (title) + ":";
        for (auto& [d, s] : rr.total)
            line << "  " << drumName (d) << " " << juce::String (s.f1(), 2) << " (" << s.tp << "/" << s.fp << "fp/" << s.fn << "fn)";
        line << "  vel r=" << juce::String (rr.velCorr, 2) << "  " << juce::String (rr.ms, 0) << " ms/loop";
        if (variantToSample) line << "  sample right " << rr.sampleRight << "/" << rr.sampleTotal;
        std::printf ("%s\n", line.toRawUTF8());
        return rr;
    }

    HitDetector::Sample given (const std::vector<float>& x, int drum, int lo = 1, int hi = 127, const char* name = "")
    {
        HitDetector::Sample s;
        s.mono = x; s.drum = drum; s.velLo = lo; s.velHi = hi; s.name = name;
        s.group = (drum == HatC || drum == HatO) ? 1 : -1;
        return s;
    }

    double minF1 (const RunResult& r)
    {
        double m = 1.0;
        for (auto& [d, s] : r.total) m = std::min (m, s.f1());
        return m;
    }
}

int main (int argc, char** argv)
{
    const int loops = 16;
    if (argc > 2 && juce::String (argv[1]) == "wavs")
    {
        // Writes demo one-shots and a loop, for screenshots and manual tries.
        const juce::File dir { juce::String (argv[2]) };
        dir.createDirectory();
        juce::WavAudioFormat wav;
        auto write = [&] (const std::vector<float>& x, const juce::String& name)
        {
            juce::AudioBuffer<float> b (1, (int) x.size());
            b.copyFrom (0, 0, x.data(), (int) x.size());
            auto f = dir.getChildFile (name);
            f.deleteFile();
            std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 1, 24, {}, 0));
            if (w != nullptr) { os.release(); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); }
        };
        Kit k;
        for (int d : { (int) Kick, (int) Snare, (int) HatC, (int) HatO, (int) Tom, (int) Crash }) k[d] = { makeDrum (d) };
        k[Snare].push_back (makeDrum (Snare, { 1.0f, 0.8f, 0.45f, 5 }));
        write (k[Kick][0], "Kick.wav"); write (k[Snare][0], "Snare hard.wav"); write (k[Snare][1], "Snare soft.wav");
        write (k[HatC][0], "Hat closed.wav"); write (k[HatO][0], "Hat open.wav"); write (k[Tom][0], "Floor tom.wav");
        write (k[Crash][0], "Crash.wav");
        juce::Random r (11);
        auto truth = randomGroove (r, 96.0, 4, true, true);
        auto loop = render (truth, k, 16 * 60.0 / 96.0);
        for (auto& v : loop) v *= 1.4f;
        write (loop, "Loop 96bpm.wav");
        return 0;
    }
    if (argc > 1 && juce::String (argv[1]) == "sim")
    {
        std::vector<HitDetector::Sample> g;
        for (int d : { (int) Kick, (int) Snare, (int) HatC, (int) HatO, (int) Tom, (int) Crash }) g.push_back (given (makeDrum (d), d));
        std::vector<float> loop ((size_t) sr * 2, 0.0f);
        for (size_t i = 0; i < g.size(); ++i) { auto& x = g[i].mono; for (size_t j = 0; j < x.size() && j < loop.size(); ++j) loop[j + (size_t) (i * 0.3 * sr) % loop.size()] += 0.0f; }
        juce::ignoreUnused (loop);
        return 0;
    }
    if (argc > 1 && juce::String (argv[1]) == "features")
    {
        // Dumps every candidate's measurements with a true/false label, for tuning thresholds.
        Kit ex;
        for (int d : { (int) Kick, (int) Snare, (int) HatC, (int) HatO, (int) Tom, (int) Crash }) ex[d] = { makeDrum (d) };
        ex[Snare].push_back (makeDrum (Snare, { 1.0f, 0.8f, 0.45f, 5 }));
        Kit va;
        va[Kick]  = { makeDrum (Kick,  { 1.08f, 1.3f, 1.2f, 31 }) };
        va[Snare] = { makeDrum (Snare, { 0.93f, 1.2f, 0.85f, 32 }), makeDrum (Snare, { 0.9f, 0.8f, 0.5f, 37 }) };
        va[HatC]  = { makeDrum (HatC,  { 1.0f, 1.4f, 0.85f, 33 }) };
        va[HatO]  = { makeDrum (HatO,  { 1.0f, 0.8f, 1.1f, 34 }) };
        va[Tom]   = { makeDrum (Tom,   { 1.1f, 0.8f, 1.0f, 35 }) };
        va[Crash] = { makeDrum (Crash, { 1.0f, 0.7f, 0.9f, 36 }) };
        std::vector<HitDetector::Sample> g { given (ex[Kick][0], Kick), given (ex[Snare][0], Snare), given (ex[HatC][0], HatC),
                                             given (ex[HatO][0], HatO), given (ex[Tom][0], Tom), given (ex[Crash][0], Crash) };
        juce::Random r (4242);
        for (int cfg = 0; cfg < 5; ++cfg)
            for (int l = 0; l < 12; ++l)
            {
                const double bpm = 85.0 + r.nextInt (60);
                auto truth = randomGroove (r, bpm, 2, cfg != 3, cfg >= 3);
                const Kit& k = cfg == 1 || cfg == 4 ? va : ex;
                auto audio = render (truth, k, 8 * 60.0 / bpm);
                HitDetector::Options o;
                if (cfg == 2) { addBackground (audio, bpm); o.otherInstruments = true; }
                auto gg = g;
                if (cfg == 3) gg.resize (2);
                const auto an = HitDetector::analyse (audio, gg, o);
                std::map<int, float> top;
                for (auto& c : an.candidates) for (auto& d : c.drums) top[d.drum] = std::max (top.count (d.drum) ? top[d.drum] : -300.0f, d.db);
                for (auto& c : an.candidates)
                    for (auto& d : c.drums)
                    {
                        bool hit = false;
                        for (auto& t : truth) hit = hit || (t.drum == d.drum && std::abs (t.seconds - d.seconds) < 0.03);
                        std::printf ("%d %d %d %.4f %.4f %.4f %.2f %.4f\n", cfg, d.drum, hit ? 1 : 0, d.share, d.coverage, d.novelty, d.db - top[d.drum], c.flux);
                    }
            }
        return 0;
    }
    if (argc > 1 && juce::String (argv[1]) == "debug")
    {
        Kit k;
        for (int d : { (int) Kick, (int) Snare, (int) HatC, (int) HatO, (int) Tom, (int) Crash }) k[d] = { makeDrum (d) };
        std::vector<HitDetector::Sample> g { given (k[Kick][0], Kick), given (k[Snare][0], Snare), given (k[HatC][0], HatC),
                                             given (k[HatO][0], HatO), given (k[Tom][0], Tom), given (k[Crash][0], Crash) };
        juce::Random r (argc > 3 ? juce::String (argv[3]).getIntValue() : 99);
        const double bpm = 100.0;
        const juce::String mode0 = argc > 2 ? juce::String (argv[2]) : juce::String();
        k[Snare].push_back (makeDrum (Snare, { 1.0f, 0.8f, 0.45f, 5 }));
        auto truth = randomGroove (r, bpm, 2, mode0 != "two", mode0 == "two");
        Kit vk = k;
        vk[Kick]  = { makeDrum (Kick,  { 1.08f, 1.3f, 1.2f, 31 }) };
        vk[Snare] = { makeDrum (Snare, { 0.93f, 1.2f, 0.85f, 32 }) };
        vk[HatC]  = { makeDrum (HatC,  { 1.0f, 1.4f, 0.85f, 33 }) };
        vk[HatO]  = { makeDrum (HatO,  { 1.0f, 0.8f, 1.1f, 34 }) };
        if (mode0 == "lowtom") { k[Tom] = { makeDrum (Tom, { 0.68f, 1.4f, 1.0f, 41 }) }; g[4] = given (k[Tom][0], Tom); }
        auto audio = render (truth, mode0 == "sim" ? vk : k, 8 * 60.0 / bpm);
        const juce::String mode = argc > 2 ? juce::String (argv[2]) : juce::String();
        if (mode == "ks") g.resize (2);
        if (mode == "two") { g.resize (4); g.push_back (given (makeDrum (Snare, { 1.0f, 0.8f, 0.45f, 5 }), Snare, 1, 69)); g.erase (g.begin() + 4 - 2 + 0, g.begin() + 4 - 2 + 0); }
        HitDetector::Options o;
        if (mode == "bg") { addBackground (audio, bpm); o.otherInstruments = true; }
        const auto an = HitDetector::analyse (audio, g, o);
        HitDetector::PickSettings pks;
        const auto picked = HitDetector::pick (an, pks);
        for (auto& t : truth)
        {
            bool found = false;
            for (auto& h : picked) found = found || (h.drum == t.drum && std::abs (h.seconds - t.seconds) < 0.03);
            std::printf ("T %7.3f %s %d %s\n", t.seconds, drumName (t.drum).toRawUTF8(), t.velocity, found ? "" : "<<< MISSED");
        }
        for (auto& h : picked)
        {
            bool real = false;
            for (auto& t : truth) real = real || (h.drum == t.drum && std::abs (h.seconds - t.seconds) < 0.03);
            if (! real) std::printf ("F %7.3f %s vel %d  <<< FALSE\n", h.seconds, drumName (h.drum).toRawUTF8(), h.velocity);
        }
        for (auto& c : an.candidates)
        {
            std::printf ("C %7.3f flux %.3f:", c.seconds, c.flux);
            for (auto& d : c.drums) std::printf ("  [%s %.0fdB sh%.2f cov%.2f nov%.2f @%.3f]", drumName (d.drum).toRawUTF8(), d.db, d.share, d.coverage, d.novelty, d.seconds);
            std::printf ("\n");
        }
        return 0;
    }

    Kit exact;
    for (int d : { (int) Kick, (int) Snare, (int) HatC, (int) HatO, (int) Tom, (int) Crash, (int) Clap })
        exact[d] = { makeDrum (d) };
    // soft snare variant for ghost notes
    exact[Snare].push_back (makeDrum (Snare, { 1.0f, 0.8f, 0.45f, 5 }));

    std::vector<HitDetector::Sample> full {
        given (exact[Kick][0], Kick), given (exact[Snare][0], Snare), given (exact[HatC][0], HatC),
        given (exact[HatO][0], HatO), given (exact[Tom][0], Tom), given (exact[Crash][0], Crash) };
    const std::vector<int> all { Kick, Snare, HatC, HatO, Tom, Crash };

    std::printf ("--- detection ---\n");
    {
        auto r = runSuite ("same samples", loops, exact, full, false, true, false, 0.5f, all);
        check (minF1 (r) > 0.85, "same samples: every drum F1 > 0.85");
        check (r.velCorr > 0.7, "same samples: velocity follows loudness (r > 0.7)");
        check (r.ms < 1500, "same samples: under 1.5 s per 2-bar loop");
    }

    // The loop's drums differ from the one-shots (pitch, decay, tone, noise seed): real-world case.
    Kit varied;
    varied[Kick]  = { makeDrum (Kick,  { 1.08f, 1.3f, 1.2f, 31 }) };
    varied[Snare] = { makeDrum (Snare, { 0.93f, 1.2f, 0.85f, 32 }) };
    varied[HatC]  = { makeDrum (HatC,  { 1.0f, 1.4f, 0.85f, 33 }) };
    varied[HatO]  = { makeDrum (HatO,  { 1.0f, 0.8f, 1.1f, 34 }) };
    varied[Tom]   = { makeDrum (Tom,   { 1.1f, 0.8f, 1.0f, 35 }) };
    varied[Crash] = { makeDrum (Crash, { 1.0f, 0.7f, 0.9f, 36 }) };
    {
        auto r = runSuite ("similar samples", loops, varied, full, false, true, false, 0.5f, all);
        check (minF1 (r) > 0.8, "similar (not identical) samples: every drum F1 > 0.8");
    }

    {
        auto r = runSuite ("with bass + pad", loops, exact, full, true, true, false, 0.5f, all);
        check (r.total[Kick].f1() > 0.85 && r.total[Snare].f1() > 0.85 && r.total[HatC].f1() > 0.8,
               "loop with bass and pad: kick/snare F1 > 0.85, hats > 0.8");
    }

    // A low floor tom next to the kick: the two must not blend.
    {
        Kit lowTom = exact;
        lowTom[Tom] = { makeDrum (Tom, { 0.68f, 1.4f, 1.0f, 41 }) };   // ~70-90 Hz, rings longer
        std::vector<HitDetector::Sample> g { given (exact[Kick][0], Kick), given (exact[Snare][0], Snare), given (exact[HatC][0], HatC),
                                             given (exact[HatO][0], HatO), given (lowTom[Tom][0], Tom), given (exact[Crash][0], Crash) };
        auto r = runSuite ("low floor tom", loops, lowTom, g, false, true, false, 0.5f, all);
        check (r.total[Tom].f1() > 0.8 && r.total[Kick].f1() > 0.9, "low floor tom and kick told apart (tom F1 > 0.8, kick > 0.9)");
    }

    // Hats are in the loop but the user only gave kick and snare: no hats should turn into snares.
    {
        std::vector<HitDetector::Sample> ks { given (exact[Kick][0], Kick), given (exact[Snare][0], Snare) };
        auto r = runSuite ("kick+snare only given", loops, exact, ks, false, false, false, 0.5f, { Kick, Snare });
        check (r.total[Kick].f1() > 0.95 && r.total[Snare].f1() > 0.8, "unassigned hats mostly don't turn into kicks/snares");
    }

    // Two snare samples with velocity ranges: ghosts must match the soft one and land in its range.
    {
        std::vector<HitDetector::Sample> two { given (exact[Kick][0], Kick), given (exact[Snare][0], Snare, 70, 127, "hard"),
                                               given (exact[Snare][1], Snare, 1, 69, "soft"), given (exact[HatC][0], HatC),
                                               given (exact[HatO][0], HatO), given (exact[Crash][0], Crash) };
        std::map<int,int> v2s { { Snare * 10 + 0, 1 }, { Snare * 10 + 1, 2 } };
        auto r = runSuite ("two snares + ghosts", loops, exact, two, false, false, true, 0.6f, { Kick, Snare, HatC, HatO }, &v2s);
        check (r.total[Snare].f1() > 0.85, "snare with ghost notes F1 > 0.85");
        check (r.sampleTotal > 0 && r.sampleRight >= r.sampleTotal * 9 / 10, "right snare sample chosen for 90%+ of hits");
    }

    // Velocity ranges are respected.
    {
        juce::Random rr (5);
        auto truth = randomGroove (rr, 110.0, 2, false, true);
        auto audio = render (truth, exact, 8 * 60.0 / 110.0);
        std::vector<HitDetector::Sample> two { given (exact[Kick][0], Kick, 100, 110), given (exact[Snare][0], Snare, 70, 127),
                                               given (exact[Snare][1], Snare, 1, 69), given (exact[HatC][0], HatC, 40, 90) };
        const auto an = HitDetector::analyse (audio, two, {});
        HitDetector::PickSettings ps; ps.sensitivity = 0.6f;
        bool ok = true;
        for (auto& h : HitDetector::pick (an, ps))
        {
            const auto [lo, hi] = an.sampleRange[(size_t) h.sample];
            ok = ok && h.velocity >= lo && h.velocity <= hi;
        }
        check (ok, "every velocity sits inside its sample's range");
    }

    // Sensitivity: lower finds fewer, higher finds more.
    {
        juce::Random rr (6);
        auto truth = randomGroove (rr, 100.0, 2, false, true);
        auto audio = render (truth, exact, 8 * 60.0 / 100.0);
        const auto an = HitDetector::analyse (audio, full, {});
        size_t prev = 0; bool mono = true;
        juce::String counts;
        for (float s : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
        {
            HitDetector::PickSettings ps; ps.sensitivity = s;
            const auto n = HitDetector::pick (an, ps).size();
            counts << (int) n << " ";
            mono = mono && n >= prev; prev = n;
        }
        check (mono, "more sensitivity never finds fewer hits (" + counts.trim() + ")");
    }

    // Silence and an empty kit.
    {
        std::vector<float> quiet ((size_t) sr, 0.0f);
        check (HitDetector::pick (HitDetector::analyse (quiet, full, {}), {}).empty(), "silence gives no hits");
        juce::Random rr (7);
        auto audio = render (randomGroove (rr, 100.0, 1, false, false), exact, 2.4);
        check (HitDetector::pick (HitDetector::analyse (audio, {}, {}), {}).empty(), "no samples loaded gives no hits");
    }

    // Different sample rates line up.
    {
        juce::Random rr (8);
        auto truth = randomGroove (rr, 120.0, 1, false, false);
        auto audio44 = render (truth, exact, 2.0);
        juce::AudioBuffer<float> b (1, (int) audio44.size());
        b.copyFrom (0, 0, audio44.data(), (int) audio44.size());
        // resample to 48 k and back through the public helper
        std::vector<float> up ((size_t) (audio44.size() * 48000.0 / 44100.0));
        juce::LagrangeInterpolator li;
        auto src = audio44; src.resize (src.size() + 16, 0.0f);
        li.process (44100.0 / 48000.0, src.data(), up.data(), (int) up.size());
        juce::AudioBuffer<float> b48 (1, (int) up.size());
        b48.copyFrom (0, 0, up.data(), (int) up.size());
        const auto mono = toAnalysisMono (b48, 48000.0);
        const auto hits = HitDetector::pick (HitDetector::analyse (mono, full, {}), {});
        std::vector<TruthHit> kickSnare;
        for (auto& t : truth) if (t.drum == Kick || t.drum == Snare) kickSnare.push_back (t);
        std::vector<HitDetector::Hit> ks;
        for (auto& h : hits) if (h.drum == Kick || h.drum == Snare) ks.push_back (h);
        auto s = score (kickSnare, ks);
        check (s[Kick].f1() > 0.95 && s[Snare].f1() > 0.95, "48 kHz loop with 44.1 kHz samples: kick/snare found on time");
    }

    // Timing accuracy and the MIDI clip.
    {
        juce::Random rr (9);
        auto truth = randomGroove (rr, 100.0, 2, false, false);
        for (auto& t : truth) t.seconds = std::round (t.seconds / (0.15)) * 0.15;   // on the 16th grid exactly
        auto audio = render (truth, exact, 4.8);
        const auto an = HitDetector::analyse (audio, full, {});
        const auto hits = HitDetector::pick (an, {});
        double worst = 0.0;
        for (auto& h : hits)
        {
            double best = 1.0;
            for (auto& t : truth) if (t.drum == h.drum) best = std::min (best, std::abs (t.seconds - h.seconds));
            if (best < 0.05) worst = std::max (worst, best);
        }
        check (worst < 0.008, "hit times within 8 ms (worst " + juce::String (worst * 1000.0, 1) + " ms)");

        ClipSettings cs;
        cs.tempoHint = 100.0;
        const auto clip = makeClip (hits, an.flux, an.durationSeconds, cs);
        check (std::abs (clip.bpm - 100.0) < 0.6 && clip.bars == 2,
               "tempo " + juce::String (clip.bpm, 1) + ", " + juce::String (clip.bars) + " bars");
        bool onGrid = true;
        for (auto& n : clip.notes) onGrid = onGrid && std::abs (n.beat * 4.0 - std::round (n.beat * 4.0)) < 1e-6;
        check (onGrid, "quantised notes sit on 16ths");
        const auto mf = clip.toMidiFile ([] (int d) { return 36 + d; });
        int ons = 0;
        for (auto* ev : *mf.getTrack (0)) if (ev->message.isNoteOn()) ++ons;
        check (ons == (int) clip.notes.size() && ons > 10, "MIDI file has every note (" + juce::String (ons) + ")");
    }

    // Find sounds in the loop: no one-shots given, build the kit from the recording.
    std::printf ("--- find sounds in loop ---\n");
    {
        int kindsOk = 0, runs = 0; double f1k = 0, f1s = 0, f1h = 0;
        for (int seed = 40; seed < 46; ++seed)
        {
            juce::Random rr (seed);
            const double bpm = 90.0 + rr.nextInt (40);
            auto truth = randomGroove (rr, bpm, 4, false, false);
            auto audio = render (truth, exact, 16 * 60.0 / bpm);
            const auto found = HitDetector::findSounds (audio);
            bool k = false, sn = false, h = false;
            std::vector<HitDetector::Sample> kit;
            juce::String names;
            for (auto& f : found)
            {
                names << HitDetector::kindName (f.kind) << "(" << f.count << (f.primary ? "*" : "") << " bw" << f.bandwidth << ") ";
                int lane = -1;
                switch (f.kind)   // NOLINT
                {
                    case HitDetector::Kind::Kick:      k = true;  lane = Kick; break;
                    case HitDetector::Kind::Snare:     sn = true; lane = Snare; break;
                    case HitDetector::Kind::HatClosed: h = true;  lane = HatC; break;
                    case HitDetector::Kind::HatOpen:   lane = HatO; break;
                    case HitDetector::Kind::Cymbal:    lane = Crash; break;
                    case HitDetector::Kind::Tom:       lane = Tom; break;
                    case HitDetector::Kind::Other:     break;
                }
                if (lane >= 0 && ! std::any_of (kit.begin(), kit.end(), [&] (auto& x) { return x.drum == lane; }))
                    kit.push_back (given (f.mono, lane));
            }
            if (std::getenv ("HT_FIND")) std::printf ("  seed %d: %s\n", seed, names.toRawUTF8());
            kindsOk += (k && sn && h) ? 1 : 0;
            ++runs;
            HitDetector::PickSettings ps; ps.sensitivity = 0.5f;
            const auto foundHits = HitDetector::pick (HitDetector::analyse (audio, kit, {}), ps);
            auto sc = score (truth, foundHits);
            f1k += sc[Kick].f1(); f1s += sc[Snare].f1(); f1h += sc[HatC].f1();
            if (std::getenv ("HT_FIND"))
            {
                std::vector<HitDetector::Sample> ref { given (exact[Kick][0], Kick), given (exact[Snare][0], Snare), given (exact[HatC][0], HatC), given (exact[HatO][0], HatO), given (exact[Crash][0], Crash) };
                auto s2 = score (truth, HitDetector::pick (HitDetector::analyse (audio, ref, {}), ps));
                std::printf ("    with the real one-shots: hatC tp %d fp %d fn %d\n", s2[HatC].tp, s2[HatC].fp, s2[HatC].fn);
            }
            if (std::getenv ("HT_FIND")) std::printf ("    hatC tp %d fp %d fn %d  kick tp %d fp %d fn %d\n", sc[HatC].tp, sc[HatC].fp, sc[HatC].fn, sc[Kick].tp, sc[Kick].fp, sc[Kick].fn);
        }
        std::printf ("  kick %.2f  snare %.2f  hat %.2f (F1 using only sounds found in the loop)\n", f1k / runs, f1s / runs, f1h / runs);
        check (kindsOk >= runs - 1, "kick, snare and hat found and named in the loop (" + juce::String (kindsOk) + "/" + juce::String (runs) + ")");
        check (f1k / runs > 0.85 && f1s / runs > 0.85 && f1h / runs > 0.75, "detection with the found kit: kick/snare F1 > 0.85, hat > 0.75");
    }

    // Find sounds with toms in the loop: toms must come out as toms, not as more kicks.
    {
        int tomsFound = 0, runs = 0;
        Kit k2 = exact;
        k2[Tom] = { makeDrum (Tom, { 0.85f, 1.2f, 1.0f, 42 }) };
        for (int seed = 60; seed < 66; ++seed)
        {
            juce::Random rr (seed);
            const double bpm = 90.0 + rr.nextInt (30);
            std::vector<TruthHit> truth;
            for (int bar = 0; bar < 4; ++bar)   // a groove with a tom fill at the end of every bar
            {
                auto g = randomGroove (rr, bpm, 1, true, false);
                for (auto& t : g) { t.seconds += bar * 4 * 60.0 / bpm; truth.push_back (t); }
            }
            auto audio = render (truth, k2, 16 * 60.0 / bpm);
            const auto found = HitDetector::findSounds (audio);
            juce::String names;
            bool tom = false;
            for (auto& f : found) { tom = tom || f.kind == HitDetector::Kind::Tom; names << HitDetector::kindName (f.kind) << "(" << f.count << ", " << (int) f.pitchHz << " Hz) "; }
            if (std::getenv ("HT_FIND")) std::printf ("  toms seed %d: %s\n", seed, names.toRawUTF8());
            tomsFound += tom ? 1 : 0;
            ++runs;
        }
        check (tomsFound >= runs - 1, "find sounds names the tom a tom (" + juce::String (tomsFound) + "/" + juce::String (runs) + ")");
    }

    std::printf (failures == 0 ? "\nALL PASSED\n" : "\n%d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
