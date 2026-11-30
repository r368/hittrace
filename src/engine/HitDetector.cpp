#include "HitDetector.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace ht
{
    namespace
    {
        // Silence put in front of every signal, so a hit at sample 0 still shows its rise
        // and one-shots (which start at 0) look exactly like a hit inside a loop.
        constexpr int padSamples = fftSize / 2 + 2 * hopSize;
        constexpr float eps = 1.0e-9f;

        std::vector<float> padded (const std::vector<float>& x)
        {
            std::vector<float> out ((size_t) padSamples, 0.0f);
            out.insert (out.end(), x.begin(), x.end());
            out.resize (out.size() + (size_t) fftSize, 0.0f);
            return out;
        }

        float toDb (double lin) { return (float) (20.0 * std::log10 (std::max (lin, 1.0e-10))); }

        std::vector<int> findCandidates (const std::vector<float>& flux)
        {
            const int n = (int) flux.size();
            float maxF = 0.0f;
            for (auto v : flux) maxF = std::max (maxF, v);
            if (maxF <= 0.0f) return {};

            const float absFloor = 0.015f * maxF;
            const int half = (int) std::lround (0.1 * framesPerSecond);

            // running mean for the adaptive threshold
            std::vector<double> cum ((size_t) n + 1, 0.0);
            for (int i = 0; i < n; ++i) cum[(size_t) i + 1] = cum[(size_t) i] + flux[(size_t) i];

            std::vector<int> c;
            for (int t = 1; t < n - 1; ++t)
            {
                const float v = flux[(size_t) t];
                if (v < absFloor) continue;
                bool isMax = true;
                for (int k = -2; k <= 2 && isMax; ++k)
                {
                    if (k == 0 || t + k < 0 || t + k >= n) continue;
                    const float o = flux[(size_t) (t + k)];
                    isMax = k < 0 ? o < v : o <= v;
                }
                if (! isMax) continue;
                const int a = juce::jmax (0, t - half), b = juce::jmin (n, t + half + 1);
                const double mean = (cum[(size_t) b] - cum[(size_t) a]) / (b - a);
                if (v < 1.15 * mean) continue;

                if (! c.empty() && t - c.back() < 3)
                {
                    if (v > flux[(size_t) c.back()]) c.back() = t;
                    continue;
                }
                c.push_back (t);
            }
            return c;
        }
    }

    HitDetector::Fingerprint HitDetector::makeFingerprint (const std::vector<float>& mono)
    {
        Fingerprint fp;
        float peak = 0.0f;
        for (auto v : mono) peak = std::max (peak, std::abs (v));
        if (mono.size() < 64 || peak < 1.0e-4f)
            return fp;

        const auto x = padded (mono);
        const auto spec = Spectrogram::compute (x);
        const auto flux = spec.flux();

        // Where the sound starts: the first sample above 5 % of the peak.
        int onsetSample = padSamples;
        for (size_t i = 0; i < mono.size(); ++i)
            if (std::abs (mono[i]) > 0.05f * peak) { onsetSample = padSamples + (int) i; break; }

        // The flux peak belonging to that start.
        const int searchFrom = juce::jmax (1, onsetSample / hopSize - 4);
        const int searchTo   = juce::jmin (spec.frames - 1, onsetSample / hopSize + 6);
        int best = searchFrom;
        for (int t = searchFrom; t <= searchTo; ++t)
            if (flux[(size_t) t] > flux[(size_t) best]) best = t;

        const int start = juce::jmax (0, best - 1);

        // Length: until the sound has died away 40 dB below its loudest frame.
        auto frameSum = [&] (int t) { double e = 0.0; for (int b = 0; b < numBands; ++b) e += spec.at (t, b); return e; };
        double peakFrame = 0.0;
        for (int t = start; t < spec.frames; ++t) peakFrame = std::max (peakFrame, frameSum (t));
        int len = minTemplateFrames;
        for (int t = start; t < spec.frames && t - start < maxTemplateFrames; ++t)
            if (frameSum (t) > peakFrame * 0.01) len = juce::jmax (len, t - start + 1);
        fp.frames = juce::jlimit (minTemplateFrames, maxTemplateFrames, len);

        fp.w.assign ((size_t) fp.frames * numBands, 0.0f);
        for (int tau = 0; tau < fp.frames && start + tau < spec.frames; ++tau)
            for (int b = 0; b < numBands; ++b)
                fp.w[(size_t) tau * numBands + (size_t) b] = spec.at (start + tau, b);

        fp.energy = std::accumulate (fp.w.begin(), fp.w.end(), 0.0f);
        fp.attackEnergy = std::accumulate (fp.w.begin(), fp.w.begin() + 4 * numBands, 0.0f);
        fp.levelDb = toDb (peak);
        fp.startOffsetSamples = onsetSample - start * hopSize;
        fp.valid = fp.energy > 1.0e-6f;
        return fp;
    }

    HitDetector::Analysis HitDetector::analyse (const std::vector<float>& loopMono, const std::vector<Sample>& samples,
                                                const Options& opt, const std::function<bool()>& shouldStop)
    {
        Analysis res;
        res.durationSeconds = (double) loopMono.size() / analysisRate;
        for (auto& s : samples)
        {
            res.sampleDrum.push_back (s.drum);
            res.sampleRange.push_back ({ s.velLo, s.velHi });
            res.sampleName.push_back (s.name);
        }
        if (loopMono.size() < (size_t) hopSize * 8)
            return res;

        const auto x = padded (loopMono);
        const auto V = Spectrogram::compute (x);
        const int N = V.frames;
        const auto fluxAll = V.flux();

        // Flux without the front padding, for the tempo finder.
        const int padFrames = padSamples / hopSize;
        res.flux.assign (fluxAll.begin() + juce::jmin ((int) fluxAll.size(), padFrames), fluxAll.end());

        // Fingerprints.
        std::vector<Fingerprint> fps;
        std::vector<int> ks;   // sample index of each fingerprint
        for (size_t i = 0; i < samples.size(); ++i)
        {
            auto fp = makeFingerprint (samples[i].mono);
            if (! fp.valid) continue;
            // The same drum often rings shorter or longer in the loop than in the one-shot (a
            // choked hat, a gated room): add a shorter and a longer copy and let the fit choose.
            if (opt.decayVariants)
                for (float stretch : { 0.6f, 1.6f })
                {
                    Fingerprint v = fp;
                    v.frames = juce::jlimit (minTemplateFrames, maxTemplateFrames, (int) std::lround (2 + (fp.frames - 2) * stretch));
                    v.w.assign ((size_t) v.frames * numBands, 0.0f);
                    for (int tau = 0; tau < v.frames; ++tau)
                    {
                        const double src = tau < 2 ? tau : 2.0 + (tau - 2) / stretch;
                        const int i0 = (int) src;
                        const double fr = src - i0;
                        if (i0 >= fp.frames) break;
                        for (int b = 0; b < numBands; ++b)
                        {
                            const float a = fp.w[(size_t) i0 * numBands + (size_t) b];
                            const float c = i0 + 1 < fp.frames ? fp.w[(size_t) (i0 + 1) * numBands + (size_t) b] : 0.0f;
                            v.w[(size_t) tau * numBands + (size_t) b] = (float) (a + (c - a) * fr);
                        }
                    }
                    v.energy = std::accumulate (v.w.begin(), v.w.end(), 0.0f);
                    v.attackEnergy = std::accumulate (v.w.begin(), v.w.begin() + 4 * numBands, 0.0f);
                    fps.push_back (std::move (v));
                    ks.push_back ((int) i);
                }
            fps.push_back (std::move (fp));
            ks.push_back ((int) i);
        }
        const int K = (int) fps.size();

        // How alike two fingerprints sound (cosine of their overall spectra, 0..1).
        std::vector<float> sim ((size_t) K * K, 0.0f);
        {
            std::vector<std::vector<double>> spec ((size_t) K, std::vector<double> ((size_t) numBands, 0.0));
            for (int k = 0; k < K; ++k)
                for (int tau = 0; tau < fps[(size_t) k].frames; ++tau)
                    for (int b = 0; b < numBands; ++b) spec[(size_t) k][(size_t) b] += fps[(size_t) k].w[(size_t) tau * numBands + (size_t) b];
            for (int i = 0; i < K; ++i)
                for (int j = 0; j < K; ++j)
                {
                    double xy = 0, xx = 0, yy = 0;
                    for (int b = 0; b < numBands; ++b)
                    {
                        const double x = std::sqrt (spec[(size_t) i][(size_t) b]), y = std::sqrt (spec[(size_t) j][(size_t) b]);
                        xy += x * y; xx += x * x; yy += y * y;
                    }
                    sim[(size_t) i * K + (size_t) j] = (float) (xy / std::sqrt (xx * yy + 1.0e-20));
                }
        }
        std::vector<int> fpOfSample (samples.size(), -1);
        for (int k = 0; k < K; ++k) fpOfSample[(size_t) ks[(size_t) k]] = k;

        const auto cands = findCandidates (fluxAll);
        res.valid = true;
        if (K == 0 || cands.empty())
            return res;

        // Frames where fingerprints may start: a little around each candidate.
        std::vector<int> owner ((size_t) N, -1);
        std::vector<int> active;
        for (int ci = 0; ci < (int) cands.size(); ++ci)
            for (int t = cands[(size_t) ci] - 3; t <= cands[(size_t) ci] + 1; ++t)
            {
                if (t < 0 || t >= N) continue;
                if (owner[(size_t) t] < 0) { owner[(size_t) t] = ci; active.push_back (t); }
                else if (std::abs (t - cands[(size_t) ci] + 1) < std::abs (t - cands[(size_t) owner[(size_t) t]] + 1))
                    owner[(size_t) t] = ci;
            }
        std::sort (active.begin(), active.end());
        const int A = (int) active.size();

        // Activations, started at a rough guess of the right size.
        std::vector<float> H ((size_t) K * A);
        for (int k = 0; k < K; ++k)
            for (int i = 0; i < A; ++i)
            {
                const int t = active[(size_t) i];
                double vSum = 0.0, wSum = 0.0;
                for (int tau = 0; tau < 4 && t + tau < N; ++tau)
                    for (int b = 0; b < numBands; ++b)
                    {
                        vSum += V.at (t + tau, b);
                        wSum += fps[(size_t) k].w[(size_t) tau * numBands + (size_t) b];
                    }
                H[(size_t) k * A + (size_t) i] = (float) (0.2 * vSum / (wSum + 1.0e-9) / K);
            }

        // Denominators: how much of each fingerprint fits before the end.
        std::vector<float> den ((size_t) K * A);
        for (int k = 0; k < K; ++k)
            for (int i = 0; i < A; ++i)
            {
                double d = 0.0;
                const int t = active[(size_t) i];
                for (int tau = 0; tau < fps[(size_t) k].frames && t + tau < N; ++tau)
                    for (int b = 0; b < numBands; ++b)
                        d += fps[(size_t) k].w[(size_t) tau * numBands + (size_t) b];
                den[(size_t) k * A + (size_t) i] = (float) d + eps;
            }

        // Optional free components for anything that isn't a drum (bass, pads, vocals).
        // They're kept smooth in time, so they can't take over short drum attacks.
        const int F = opt.otherInstruments ? 6 : 0;
        std::vector<float> Wf ((size_t) F * numBands), Hf ((size_t) F * N);
        if (F > 0)
        {
            std::vector<double> mean ((size_t) numBands, 0.0);
            for (int t = 0; t < N; ++t)
                for (int b = 0; b < numBands; ++b) mean[(size_t) b] += V.at (t, b) / N;
            juce::Random rng (1234);
            for (int f = 0; f < F; ++f)
            {
                double sum = 0.0;
                for (int b = 0; b < numBands; ++b)
                {
                    // each component leans towards a different part of the spectrum
                    const double centre = (f + 0.5) * numBands / F;
                    const double lean = std::exp (-std::pow ((b - centre) / (numBands / (double) F), 2.0));
                    const float v = (float) (mean[(size_t) b] * (0.2 + lean) * (0.8 + 0.4 * rng.nextFloat()) + 1.0e-6);
                    Wf[(size_t) f * numBands + (size_t) b] = v;
                    sum += v;
                }
                for (int b = 0; b < numBands; ++b) Wf[(size_t) f * numBands + (size_t) b] /= (float) sum;
            }
            for (int f = 0; f < F; ++f)
                for (int t = 0; t < N; ++t)
                {
                    double e = 0.0;
                    for (int b = 0; b < numBands; ++b) e += V.at (t, b);
                    Hf[(size_t) f * N + (size_t) t] = (float) (0.3 * e / F);
                }
        }

        std::vector<float> L ((size_t) N * numBands);
        auto rebuild = [&]
        {
            std::fill (L.begin(), L.end(), eps);
            for (int k = 0; k < K; ++k)
            {
                const auto& w = fps[(size_t) k].w;
                for (int i = 0; i < A; ++i)
                {
                    const float h = H[(size_t) k * A + (size_t) i];
                    if (h <= 0.0f) continue;
                    const int t = active[(size_t) i];
                    for (int tau = 0; tau < fps[(size_t) k].frames && t + tau < N; ++tau)
                    {
                        float* l = L.data() + (size_t) (t + tau) * numBands;
                        const float* ww = w.data() + (size_t) tau * numBands;
                        for (int b = 0; b < numBands; ++b) l[b] += h * ww[b];
                    }
                }
            }
            for (int f = 0; f < F; ++f)
                for (int t = 0; t < N; ++t)
                {
                    const float h = Hf[(size_t) f * N + (size_t) t];
                    float* l = L.data() + (size_t) t * numBands;
                    for (int b = 0; b < numBands; ++b) l[b] += h * Wf[(size_t) f * numBands + (size_t) b];
                }
        };

        std::vector<float> R ((size_t) N * numBands);
        const int iterations = opt.otherInstruments ? opt.iterations * 3 / 2 : opt.iterations;
        for (int it = 0; it < iterations; ++it)
        {
            if (shouldStop && shouldStop())
                return {};

            rebuild();
            for (size_t j = 0; j < R.size(); ++j) R[j] = V.mag[j] / L[j];

            for (int k = 0; k < K; ++k)
            {
                const auto& w = fps[(size_t) k].w;
                for (int i = 0; i < A; ++i)
                {
                    float& h = H[(size_t) k * A + (size_t) i];
                    if (h <= 0.0f) continue;
                    const int t = active[(size_t) i];
                    double num = 0.0;
                    for (int tau = 0; tau < fps[(size_t) k].frames && t + tau < N; ++tau)
                    {
                        const float* r = R.data() + (size_t) (t + tau) * numBands;
                        const float* ww = w.data() + (size_t) tau * numBands;
                        for (int b = 0; b < numBands; ++b) num += ww[b] * r[b];
                    }
                    h *= (float) (num / den[(size_t) k * A + (size_t) i]);
                    if (h < 1.0e-7f) h = 0.0f;   // gone for good: skip it from now on
                }
            }

            if (F > 0)
            {
                std::vector<float> hNew ((size_t) N);
                for (int f = 0; f < F; ++f)
                {
                    const float* wf = Wf.data() + (size_t) f * numBands;
                    double wSum = 0.0;
                    for (int b = 0; b < numBands; ++b) wSum += wf[b];
                    for (int t = 0; t < N; ++t)
                    {
                        double num = 0.0;
                        const float* r = R.data() + (size_t) t * numBands;
                        for (int b = 0; b < numBands; ++b) num += wf[b] * r[b];
                        hNew[(size_t) t] = Hf[(size_t) f * N + (size_t) t] * (float) (num / (wSum + eps));
                    }
                    // Smooth over ~100 ms: a background part can follow a held note, not a drum hit.
                    const int half = 9;
                    double run = 0.0; int cnt = 0;
                    for (int t = 0; t < juce::jmin (N, half); ++t) { run += hNew[(size_t) t]; ++cnt; }
                    for (int t = 0; t < N; ++t)
                    {
                        if (t + half < N) { run += hNew[(size_t) (t + half)]; ++cnt; }
                        if (t - half - 1 >= 0) { run -= hNew[(size_t) (t - half - 1)]; --cnt; }
                        Hf[(size_t) f * N + (size_t) t] = (float) std::max (0.0, run / juce::jmax (1, cnt));
                    }
                    // Spectral shape update.
                    double hSum = 0.0;
                    for (int t = 0; t < N; ++t) hSum += Hf[(size_t) f * N + (size_t) t];
                    float* wfw = Wf.data() + (size_t) f * numBands;
                    for (int b = 0; b < numBands; ++b)
                    {
                        double num = 0.0;
                        for (int t = 0; t < N; ++t) num += Hf[(size_t) f * N + (size_t) t] * R[(size_t) t * numBands + (size_t) b];
                        wfw[b] *= (float) (num / (hSum + eps));
                    }
                    double s = 0.0;
                    for (int b = 0; b < numBands; ++b) s += wfw[b];
                    for (int b = 0; b < numBands; ++b) wfw[b] = (float) (wfw[b] / (s + eps));
                    for (int t = 0; t < N; ++t) Hf[(size_t) f * N + (size_t) t] *= (float) s;
                }
            }
        }
        rebuild();

        // Read off each candidate.
        const int C = (int) cands.size();
        std::vector<std::vector<double>> aSum ((size_t) C, std::vector<double> ((size_t) K, 0.0));
        std::vector<std::vector<double>> aT   ((size_t) C, std::vector<double> ((size_t) K, 0.0));
        for (int i = 0; i < A; ++i)
        {
            const int t = active[(size_t) i];
            const int ci = owner[(size_t) t];
            for (int k = 0; k < K; ++k)
            {
                const float h = H[(size_t) k * A + (size_t) i];
                aSum[(size_t) ci][(size_t) k] += h;
                aT[(size_t) ci][(size_t) k] += h * t;
            }
        }

        constexpr int win = maxTemplateFrames + 4;
        std::vector<float> prevL ((size_t) 4 * numBands);
        std::vector<float> contrib ((size_t) win * numBands);
        for (int ci = 0; ci < C; ++ci)
        {
            const int c = cands[(size_t) ci];
            Candidate cand;
            cand.frame = c;
            cand.flux = fluxAll[(size_t) c];
            cand.seconds = ((double) c * hopSize - padSamples) / analysisRate;

            const int w0 = c - 3;   // window start: first frame a fingerprint could start
            struct PerSample { float a = 0.0f, share = 0.0f, cov = 0.0f, nov = 0.0f; double t = 0.0; };
            std::vector<PerSample> ps ((size_t) K);

            // What was already sounding at frames c-1..c+2: the full fit minus everything that
            // starts in this candidate's window or later.
            for (int j = 0; j < 4; ++j)
            {
                const int t = c - 1 + j;
                float* pl = prevL.data() + (size_t) j * numBands;
                for (int b = 0; b < numBands; ++b) pl[b] = (t >= 0 && t < N) ? L[(size_t) t * numBands + (size_t) b] : 0.0f;
            }
            for (int i = 0; i < A; ++i)
            {
                const int ti = active[(size_t) i];
                if (ti < w0 || ti > c + 2) continue;
                for (int k = 0; k < K; ++k)
                {
                    const float h = H[(size_t) k * A + (size_t) i];
                    if (h <= 0.0f) continue;
                    for (int j = 0; j < 4; ++j)
                    {
                        const int tau = c - 1 + j - ti;
                        if (tau < 0 || tau >= fps[(size_t) k].frames) continue;
                        float* pl = prevL.data() + (size_t) j * numBands;
                        const float* ww = fps[(size_t) k].w.data() + (size_t) tau * numBands;
                        for (int b = 0; b < numBands; ++b) pl[b] -= h * ww[b];
                    }
                }
            }
            for (auto& v : prevL) v = std::max (0.0f, v);

            for (int k = 0; k < K; ++k)
            {
                const double a = aSum[(size_t) ci][(size_t) k];
                if (a <= 1.0e-7) continue;
                auto& p = ps[(size_t) k];
                p.a = (float) a;
                p.t = aT[(size_t) ci][(size_t) k] / a;

                // This sample's part of the sound around the candidate.
                std::fill (contrib.begin(), contrib.end(), 0.0f);
                const auto& w = fps[(size_t) k].w;
                for (int i = 0; i < A; ++i)
                {
                    const int t = active[(size_t) i];
                    if (owner[(size_t) t] != ci) continue;
                    const float h = H[(size_t) k * A + (size_t) i];
                    for (int tau = 0; tau < fps[(size_t) k].frames; ++tau)
                    {
                        const int rel = t + tau - w0;
                        if (rel < 0 || rel >= win) continue;
                        for (int b = 0; b < numBands; ++b)
                            contrib[(size_t) rel * numBands + (size_t) b] += h * w[(size_t) tau * numBands + (size_t) b];
                    }
                }

                double shareNum = 0.0, shareDen = 0.0, covNum = 0.0, covDen = 0.0;
                for (int rel = 0; rel < win; ++rel)
                {
                    const int t = w0 + rel;
                    if (t < 0 || t >= N) continue;
                    const bool attack = rel >= 2 && rel <= 8;
                    for (int b = 0; b < numBands; ++b)
                    {
                        const float cv = contrib[(size_t) rel * numBands + (size_t) b];
                        const float v = V.at (t, b);
                        // Coverage: is what this sound predicts really there, once the other sounds have
                        // taken their part? Square-root weighting so its quieter bands count too: a snare
                        // fitted onto a hat predicts body and crack the hat doesn't have.
                        if (rel >= 2 && rel < 20 && cv > 0.0f)
                        {
                            const float others = L[(size_t) t * numBands + (size_t) b] - cv;
                            const float resid = std::max (0.0f, v - others);
                            const double wgt = std::sqrt ((double) cv);
                            covNum += wgt * std::min (cv, resid) / cv;
                            covDen += wgt;
                        }
                        // Share: in the bins this sound lives in, how much of what's there is it?
                        // Weighted by its own energy, so a quiet hat under a loud kick still owns the top end.
                        if (attack) { shareNum += (double) cv * cv / std::max (v, L[(size_t) t * numBands + (size_t) b]); shareDen += cv; }
                    }
                }
                p.share = (float) (shareNum / (shareDen + eps));
                p.cov   = (float) (covNum / (covDen + eps));

                // Novelty: in this sound's attack bands, how much of what's there now was NOT already
                // there from earlier hits still ringing (the fit knows their tails)?
                {
                    const auto& wk = fps[(size_t) k].w;
                    double num = 0.0, denom = 0.0;
                    for (int t = c - 1; t <= c + 2; ++t)
                    {
                        if (t < 0 || t >= N) continue;
                        const float* prev = prevL.data() + (size_t) (t - (c - 1)) * numBands;
                        for (int b = 0; b < numBands; ++b)
                        {
                            const double pb = wk[(size_t) b] + wk[(size_t) numBands + (size_t) b] + wk[(size_t) 2 * numBands + (size_t) b];
                            const float v = V.at (t, b);
                            num += pb * std::max (0.0f, v - prev[b]);
                            denom += pb * v;
                        }
                    }
                    p.nov = (float) (num / (denom + eps));
                }
            }

            // Combine the samples of each drum.
            std::map<int, std::vector<int>> byDrum;
            for (int k = 0; k < K; ++k)
                if (ps[(size_t) k].a > 0.0f) byDrum[samples[(size_t) ks[(size_t) k]].drum].push_back (k);

            for (auto& [drum, list] : byDrum)
            {
                Candidate::PerDrum pd;
                pd.drum = drum;
                double E = 0.0, best = -1.0, covW = 0.0, novW = 0.0;
                int bestK = list.front();
                for (int k : list)
                {
                    // Compared by attack, so a long open-hat fingerprint doesn't outweigh a closed hat.
                    const double e = ps[(size_t) k].a * fps[(size_t) k].attackEnergy;
                    E += e;
                    covW += e * ps[(size_t) k].cov;
                    novW += e * ps[(size_t) k].nov;
                    pd.share += ps[(size_t) k].share;
                    if (e > best) { best = e; bestK = k; }
                }
                if (E <= 0.0) continue;
                pd.sample = ks[(size_t) bestK];
                pd.coverage = (float) (covW / E);
                pd.novelty = (float) (novW / E);
                pd.db = toDb (E / fps[(size_t) bestK].attackEnergy) + fps[(size_t) bestK].levelDb;
                pd.seconds = (ps[(size_t) bestK].t * hopSize + fps[(size_t) bestK].startOffsetSamples - padSamples) / analysisRate;
                pd.weight = E;
                if (pd.share > 0.005f)
                    cand.drums.push_back (pd);
            }

            // Exclusive groups (closed / open hat...): fold the weaker ones into the strongest.
            auto groupOf = [&] (int drum)
            {
                for (auto& smp : samples) if (smp.drum == drum) return smp.group;
                return -1;
            };
            for (size_t i = 0; i < cand.drums.size(); ++i)
            {
                const int g = groupOf (cand.drums[i].drum);
                if (g < 0) continue;
                for (size_t j = i + 1; j < cand.drums.size();)
                {
                    if (groupOf (cand.drums[j].drum) != g) { ++j; continue; }
                    auto& a = cand.drums[i];
                    auto b = cand.drums[j];
                    auto& keep = a.weight >= b.weight ? a : b;
                    const auto& other = a.weight >= b.weight ? b : a;
                    Candidate::PerDrum merged = keep;
                    merged.share = a.share + b.share;
                    merged.db = keep.db + toDb (std::sqrt ((keep.weight + other.weight) / std::max (keep.weight, 1.0e-12)));
                    merged.weight = a.weight + b.weight;
                    a = merged;
                    cand.drums.erase (cand.drums.begin() + (long) j);
                }
            }

            // A weak part of a similar-sounding, much stronger drum is the fit splitting one sound
            // in two (a crash read partly as an open hat): give it to the stronger one.
            for (size_t i = 0; i < cand.drums.size();)
            {
                bool masked = false;
                for (size_t j = 0; j < cand.drums.size() && ! masked; ++j)
                {
                    if (i == j) continue;
                    const auto& a = cand.drums[i];
                    const auto& b = cand.drums[j];
                    const int ka = fpOfSample[(size_t) a.sample], kb = fpOfSample[(size_t) b.sample];
                    const float similarity = sim[(size_t) ka * K + (size_t) kb];
                    masked = similarity > 0.8f && b.weight > a.weight && a.share < 0.6f * b.share;
                }
                if (masked) cand.drums.erase (cand.drums.begin() + (long) i);
                else ++i;
            }

            if (! cand.drums.empty())
                res.candidates.push_back (std::move (cand));
        }
        return res;
    }

    std::vector<HitDetector::Hit> HitDetector::pick (const Analysis& a, const PickSettings& s)
    {
        std::vector<Hit> hits;
        if (! a.valid) return hits;

        auto sensFor = [&] (int drum)
        {
            const float off = juce::isPositiveAndBelow (drum, (int) s.drumSensitivity.size()) ? s.drumSensitivity[(size_t) drum] : 0.0f;
            return juce::jlimit (0.0f, 1.0f, s.sensitivity + off);
        };

        // Loudest clear hit of each drum: the reference for "how quiet is too quiet".
        std::map<int, float> ref, refAny;
        for (auto& c : a.candidates)
            for (auto& d : c.drums)
            {
                auto& r = refAny[d.drum];
                r = std::max (refAny.count (d.drum) ? r : -300.0f, d.db);
                if (d.share >= 0.35f && d.coverage >= 0.5f)
                    ref[d.drum] = std::max (ref.count (d.drum) ? ref[d.drum] : -300.0f, d.db);
            }

        for (auto& c : a.candidates)
            for (auto& d : c.drums)
            {
                const float sv = sensFor (d.drum);
                const float shareMin = 0.32f - 0.26f * sv;
                const float covMin   = 0.60f - 0.35f * sv;
                const float floorDb  = -(8.0f + 40.0f * sv);
                const float r = ref.count (d.drum) ? ref[d.drum] : refAny[d.drum];
                const float novMin   = 0.35f - 0.25f * sv;
                if (d.share < shareMin || d.coverage < covMin || d.novelty < novMin || d.db < r + floorDb)
                    continue;

                Hit h;
                h.seconds = std::max (0.0, d.seconds);
                h.drum = d.drum;
                h.sample = d.sample;
                h.db = d.db;
                h.confidence = juce::jlimit (0.0f, 1.0f, d.share * 1.5f) * juce::jlimit (0.0f, 1.0f, d.coverage * 1.2f);
                hits.push_back (h);
            }

        // One hit per drum within 30 ms: keep the louder.
        std::sort (hits.begin(), hits.end(), [] (const Hit& x, const Hit& y) { return x.seconds < y.seconds; });
        std::vector<Hit> out;
        for (auto& h : hits)
        {
            bool merged = false;
            for (auto it = out.rbegin(); it != out.rend() && h.seconds - it->seconds < 0.03; ++it)
                if (it->drum == h.drum)
                {
                    if (h.db > it->db) *it = h;
                    merged = true;
                    break;
                }
            if (! merged) out.push_back (h);
        }

        // Velocity: each sample's loudest hit gets the top of its range, and the range spans dynamicsDb.
        std::map<int, float> sampleRef;
        for (auto& h : out)
            sampleRef[h.sample] = std::max (sampleRef.count (h.sample) ? sampleRef[h.sample] : -300.0f, h.db);
        const float dyn = std::max (1.0f, s.dynamicsDb);
        for (auto& h : out)
        {
            int lo = 1, hi = 127;
            if (juce::isPositiveAndBelow (h.sample, (int) a.sampleRange.size()))
            {
                lo = juce::jlimit (1, 127, a.sampleRange[(size_t) h.sample].first);
                hi = juce::jlimit (lo, 127, a.sampleRange[(size_t) h.sample].second);
            }
            const float below = sampleRef[h.sample] - h.db;
            const float v = (float) hi - below / dyn * (float) (hi - lo);
            h.velocity = juce::jlimit (lo, hi, (int) std::lround (v));
        }
        return out;
    }
}
