#include "HitDetector.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <cstdio>
#include <cstdlib>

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
        std::vector<std::vector<float>> contribK ((size_t) K);   // each sample's part around the candidate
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
                contribK[(size_t) k].clear();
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

                contribK[(size_t) k] = contrib;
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

            // Two similar drums both claiming one hit (a low tom read partly as a kick): see whether
            // one of them alone explains what's there as well as both together. If so it was one
            // drum, split in two by the fit; the one that fits better gets it all.
            {
                const int duelFrames = 24;   // ~140 ms from the attack
                auto partOf = [&] (int drum, std::vector<float>& out)
                {
                    out.assign ((size_t) duelFrames * numBands, 0.0f);
                    for (int k : byDrum[drum])
                    {
                        const auto& ck = contribK[(size_t) k];
                        if (ck.empty()) continue;
                        for (int rel = 0; rel < duelFrames; ++rel)
                            for (int b = 0; b < numBands; ++b)
                                out[(size_t) rel * numBands + (size_t) b] += ck[(size_t) (rel + 2) * numBands + (size_t) b];
                    }
                };
                std::vector<float> ca, cb;
                // only for low drums (kick, toms): that's where one sound gets split between two
                auto isLow = [&] (int k)
                {
                    const auto& w = fps[(size_t) k].w;
                    double lo = 0.0, all = 0.0;
                    for (int t = 0; t < juce::jmin (8, fps[(size_t) k].frames); ++t)
                        for (int b = 0; b < numBands; ++b)
                        {
                            const double v = w[(size_t) t * numBands + (size_t) b];
                            all += v;
                            if (bandCentreHz (b) < 700.0f) lo += v;
                        }
                    return lo > 0.6 * all;
                };
                for (size_t i = 0; i < cand.drums.size(); ++i)
                    for (size_t j = i + 1; j < cand.drums.size(); ++j)
                    {
                        auto& a = cand.drums[i];
                        auto& b = cand.drums[j];
                        if (a.share < 0.08f || b.share < 0.08f) continue;
                        const int ga = samples[(size_t) a.sample].group;
                        if (ga >= 0 && ga == samples[(size_t) b.sample].group) continue;
                        const int ka = fpOfSample[(size_t) a.sample], kb = fpOfSample[(size_t) b.sample];
                        if (sim[(size_t) ka * K + (size_t) kb] < 0.5f || ! isLow (ka) || ! isLow (kb)) continue;

                        partOf (a.drum, ca);
                        partOf (b.drum, cb);
                        // what's there for these two once every other drum takes its part (sqrt domain)
                        double xa = 0, xb = 0, aa = 0, bb2 = 0, ab = 0, rr = 0;
                        for (int rel = 0; rel < duelFrames; ++rel)
                        {
                            const int t = w0 + 2 + rel;
                            if (t < 0 || t >= N) continue;
                            for (int bnd = 0; bnd < numBands; ++bnd)
                            {
                                const size_t q = (size_t) rel * numBands + (size_t) bnd;
                                const float model = L[(size_t) t * numBands + (size_t) bnd];
                                const double r = std::sqrt (std::max (0.0f, V.at (t, bnd) - (model - ca[q] - cb[q])));
                                const double pa = std::sqrt (ca[q]), pb = std::sqrt (cb[q]);
                                xa += r * pa; xb += r * pb; aa += pa * pa; bb2 += pb * pb; ab += pa * pb; rr += r * r;
                            }
                        }
                        if (aa <= 0.0 || bb2 <= 0.0 || rr <= 0.0) continue;
                        const double ea = rr - xa * xa / aa, eb = rr - xb * xb / bb2;
                        double ePair = std::min (ea, eb);
                        const double det = aa * bb2 - ab * ab;
                        if (det > 1.0e-12)
                        {
                            const double x = (xa * bb2 - xb * ab) / det, y = (xb * aa - xa * ab) / det;
                            if (x > 0.0 && y > 0.0)
                                ePair = rr - 2 * x * xa - 2 * y * xb + x * x * aa + y * y * bb2 + 2 * x * y * ab;
                        }
                        const double single = std::min (ea, eb);
                        // both needed: together they explain clearly more than either alone
                        if (single - ePair > 0.25 * single) continue;

                        const bool aWins = ea <= eb;
                        auto& keep = aWins ? a : b;
                        auto& lose = aWins ? b : a;
                        keep.share += lose.share;
                        keep.db += toDb (std::sqrt ((keep.weight + lose.weight) / std::max (keep.weight, 1.0e-12)));
                        keep.weight += lose.weight;
                        lose.share = 0.0f;   // removed below
                    }
                cand.drums.erase (std::remove_if (cand.drums.begin(), cand.drums.end(), [] (const Candidate::PerDrum& d) { return d.share <= 0.0f; }),
                                  cand.drums.end());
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

        auto sensFor = [&] (int drum, int sample)
        {
            float off = juce::isPositiveAndBelow (drum, (int) s.drumSensitivity.size()) ? s.drumSensitivity[(size_t) drum] : 0.0f;
            if (juce::isPositiveAndBelow (sample, (int) s.sampleSensitivity.size())) off += s.sampleSensitivity[(size_t) sample];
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
                const float sv = sensFor (d.drum, d.sample);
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

// ============================================================================ find sounds
namespace ht
{

    namespace
    {
        // A sound cut short by the next hit (a kick with a hat a 16th later) would teach the
        // detector a kick with no tail, and the tail then looks like a new hit. So when the cut
        // sound is still ringing, carry it on: repeat its last bit back and forth (no clicks,
        // same tone) and keep fading at the rate it was already fading.
        void extendTail (std::vector<float>& x)
        {
            constexpr int block = 256;
            const int nb = (int) x.size() / block;
            if (nb < 6) return;
            std::vector<double> db ((size_t) nb);
            for (int b = 0; b < nb; ++b)
            {
                double e = 0.0;
                for (int i = 0; i < block; ++i) { const double v = x[(size_t) (b * block + i)]; e += v * v; }
                db[(size_t) b] = 10.0 * std::log10 (e / block + 1.0e-12);
            }
            const int pk = (int) (std::max_element (db.begin(), db.end()) - db.begin());
            const double endDb = db[(size_t) nb - 1];
            if (endDb < db[(size_t) pk] - 40.0 || nb - pk < 4) return;

            // slope (dB per block) over the part after the peak
            const int a = pk + 1, n = nb - a;
            double sx = 0, sy = 0, sxx = 0, sxy = 0;
            for (int b = a; b < nb; ++b) { sx += b; sy += db[(size_t) b]; sxx += (double) b * b; sxy += b * db[(size_t) b]; }
            double slope = (n * sxy - sx * sy) / (n * sxx - sx * sx + 1.0e-12);
            slope = juce::jlimit (-6.0, -0.15, slope);

            const int seg = juce::jmin ((int) x.size() / 3, (int) (0.03 * analysisRate));
            const std::vector<float> tail (x.end() - seg, x.end());
            const double needDb = endDb - (db[(size_t) pk] - 60.0);
            const int extra = juce::jmin ((int) (1.5 * analysisRate), (int) (needDb / -slope * block));
            const double perSample = std::pow (10.0, slope / block / 20.0);
            double g = 1.0;
            x.reserve (x.size() + (size_t) extra);
            for (int i = 0; i < extra; ++i)
            {
                const int k = i % (2 * seg);
                const float v = k < seg ? tail[(size_t) (seg - 1 - k)] : tail[(size_t) (k - seg)];
                g *= perSample;
                x.push_back ((float) (v * g));
            }
        }
    }
    juce::String HitDetector::kindName (Kind k)
    {
        switch (k)
        {
            case Kind::Kick:      return "kick";
            case Kind::Snare:     return "snare";
            case Kind::HatClosed: return "closed hat";
            case Kind::HatOpen:   return "open hat";
            case Kind::Tom:       return "tom";
            case Kind::Cymbal:    return "cymbal";
            case Kind::Other:     break;
        }
        return "sound";
    }

    std::vector<HitDetector::FoundSound> HitDetector::findSounds (const std::vector<float>& loopMono, int maxSounds)
    {
        std::vector<FoundSound> out;
        if (loopMono.size() < (size_t) analysisRate / 4)
            return out;

        const auto x = padded (loopMono);
        const auto V = Spectrogram::compute (x);
        const auto flux = V.flux();
        const auto cands = findCandidates (flux);
        if (cands.empty()) return out;

        float maxF = 0.0f;
        for (int c : cands) maxF = std::max (maxF, flux[(size_t) c]);

        struct Seg
        {
            int frame = 0, start = 0, end = 0;     // samples in x
            std::vector<double> feat;               // level-free spectral shape
            std::vector<double> attack;             // linear attack spectrum
            double loud = 0.0, gap = 0.0;
            double bleed = 0.0;                     // how much of something else is still ringing under it
            int bandwidth = 0;                      // bands within 30 dB of its loudest (more = something else hit too)
            float lowPitch = 0.0f;                  // strongest band under 400 Hz once the attack has passed
        };
        std::vector<Seg> segs;
        const int n = (int) x.size();

        for (size_t ci = 0; ci < cands.size(); ++ci)
        {
            const int c = cands[ci];
            if (flux[(size_t) c] < 0.08f * maxF) continue;

            // Precise start: the biggest jump in short-term level near the onset frame. A jump
            // (not a level) so the tail of whatever played before doesn't fool it.
            constexpr int blk = 64;
            const int w0 = juce::jmax (padSamples, c * hopSize - 3 * fftSize / 4), w1 = juce::jmin (n - blk, c * hopSize + hopSize);
            if (w1 - w0 < 4 * blk) continue;
            std::vector<double> e;
            double eMax = 0.0;
            for (int i = w0; i + blk <= w1 + blk; i += blk / 2)
            {
                double v = 0.0;
                for (int k = 0; k < blk; ++k) { const double q = x[(size_t) (i + k)]; v += q * q; }
                e.push_back (v);
                eMax = std::max (eMax, v);
            }
            int jumpAt = 0;
            double bestJump = 0.0;
            for (size_t k = 2; k < e.size(); ++k)
            {
                if (e[k] < 0.02 * eMax) continue;
                const double jump = e[k] / (e[k - 2] + 1.0e-4 * eMax);
                if (jump > bestJump) { bestJump = jump; jumpAt = (int) k; }
            }
            int start = juce::jmax (padSamples, w0 + (jumpAt - 2) * (blk / 2));
            int end = juce::jmin (n - fftSize, start + (int) (0.8 * analysisRate));
            if (ci + 1 < cands.size())
                end = juce::jmin (end, (cands[ci + 1] - 2) * hopSize);
            if (end - start < (int) (0.05 * analysisRate)) continue;

            Seg s;
            s.frame = c;
            s.start = start;
            s.end = end;
            s.gap = (end - start) / analysisRate;
            s.attack.assign (numBands, 0.0);
            std::vector<double> body (numBands, 0.0);
            for (int t = c - 1; t <= c + 2 && t < V.frames; ++t)
                for (int b = 0; b < numBands; ++b) s.attack[(size_t) b] += V.at (t, b);
            for (int t = c + 3; t <= c + 10 && t < V.frames; ++t)
                for (int b = 0; b < numBands; ++b) body[(size_t) b] += V.at (t, b);
            // Only what is new: take away what was already ringing (a kick's tail under a hat
            // would otherwise make the hat look like a kick).
            for (int b = 0; b < numBands; ++b)
            {
                double pre = 0.0;
                for (int t = juce::jmax (0, c - 6); t <= c - 4; ++t) pre = std::max (pre, (double) V.at (t, b));
                s.attack[(size_t) b] = std::max (0.0, s.attack[(size_t) b] - 4.0 * pre);
                body[(size_t) b] = std::max (0.0, body[(size_t) b] - 8.0 * 0.7 * pre);
            }
            for (int b = 0; b < numBands; ++b) s.loud += s.attack[(size_t) b];
            {
                double mx = 0.0;
                for (auto v : s.attack) mx = std::max (mx, v);
                for (auto v : s.attack) if (v > 0.0316 * mx) ++s.bandwidth;
            }
            {
                // pitch of the body (60-140 ms in): a kick has settled low by then, a tom rings higher
                std::vector<double> lowBody (numBands, 0.0);
                const int t1 = juce::jmin (V.frames - 1, juce::jmin (c + 24, end / hopSize));
                for (int t = c + 8; t <= t1; ++t)
                    for (int b = 0; b < numBands && bandCentreHz (b) < 400.0f; ++b)
                    {
                        double pre = 0.0;
                        for (int q = juce::jmax (0, c - 6); q <= c - 4; ++q) pre = std::max (pre, (double) V.at (q, b));
                        lowBody[(size_t) b] += std::max (0.0, (double) V.at (t, b) - pre);
                    }
                const auto it = std::max_element (lowBody.begin(), lowBody.end());
                if (*it > 0.0) s.lowPitch = bandCentreHz ((int) (it - lowBody.begin()));
            }
            {
                // Sound already there just before this hit, per band, relative to the hit itself.
                double pre = 0.0, worst = 0.0;
                for (int b = 0; b < numBands; ++b)
                {
                    double p = 0.0;
                    for (int t = juce::jmax (0, c - 6); t <= c - 4; ++t) p = std::max (p, (double) V.at (t, b));
                    const double hit = s.attack[(size_t) b] / 4.0 + 1.0e-9;
                    pre += p;
                    worst = std::max (worst, std::min (1.0, p / hit) * (p / (s.loud / 4.0 + 1.0e-9)));
                }
                s.bleed = pre / (s.loud / 4.0 + 1.0e-9) + 4.0 * worst;
            }

            auto shape = [] (const std::vector<double>& v)
            {
                std::vector<double> l (v.size());
                double mean = 0.0, mx = 0.0;
                for (auto e : v) mx = std::max (mx, e);
                const double fl = 0.003 * mx + 1.0e-9;   // bands 50 dB down all count as "nothing"
                for (size_t i = 0; i < v.size(); ++i) { l[i] = std::log (v[i] + fl); mean += l[i]; }
                mean /= (double) v.size();
                for (auto& e : l) e -= mean;
                return l;
            };
            s.feat = shape (s.attack);
            const auto bs = shape (body);
            for (auto v : bs) s.feat.push_back (0.5 * v);
            {
                // Low drums at different pitches (kick vs floor tom) can look alike in rough spectral
                // shape, so pitch counts extra, as much as the sound is low.
                double lowE = 0.0, allE = 0.0;
                for (int b = 0; b < numBands; ++b) { allE += body[(size_t) b]; if (bandCentreHz (b) < 400.0f) lowE += body[(size_t) b]; }
                const double lowFrac = allE > 0.0 ? lowE / allE : 0.0;
                const double pitchFeat = s.lowPitch > 0.0f ? std::log (s.lowPitch / 60.0) : 0.0;
                for (int r = 0; r < 10; ++r) s.feat.push_back (5.0 * lowFrac * pitchFeat);
            }
            segs.push_back (std::move (s));
        }
        if (segs.empty()) return out;

        // Average-linkage clustering on spectral shape.
        const int S = (int) segs.size();
        auto dist = [&] (const Seg& a, const Seg& b)
        {
            double d = 0.0;
            for (size_t i = 0; i < a.feat.size(); ++i) { const double e = a.feat[i] - b.feat[i]; d += e * e; }
            return std::sqrt (d / (double) a.feat.size());
        };
        std::vector<std::vector<double>> D ((size_t) S, std::vector<double> ((size_t) S, 0.0));
        for (int i = 0; i < S; ++i)
            for (int j = i + 1; j < S; ++j)
                D[(size_t) i][(size_t) j] = D[(size_t) j][(size_t) i] = dist (segs[(size_t) i], segs[(size_t) j]);

        std::vector<std::vector<int>> clusters;
        for (int i = 0; i < S; ++i) clusters.push_back ({ i });
        const double threshold = 0.9;
        for (;;)
        {
            double best = 1.0e9;
            int bi = -1, bj = -1;
            for (size_t i = 0; i < clusters.size(); ++i)
                for (size_t j = i + 1; j < clusters.size(); ++j)
                {
                    double sum = 0.0;
                    for (int a : clusters[i]) for (int b : clusters[j]) sum += D[(size_t) a][(size_t) b];
                    const double avg = sum / (double) (clusters[i].size() * clusters[j].size());
                    if (avg < best) { best = avg; bi = (int) i; bj = (int) j; }
                }
            if (bi < 0 || best > threshold) break;
            auto& A = clusters[(size_t) bi];
            A.insert (A.end(), clusters[(size_t) bj].begin(), clusters[(size_t) bj].end());
            clusters.erase (clusters.begin() + bj);
        }

        // Mean attack spectrum per cluster (level-normalised).
        auto meanAttack = [&] (const std::vector<int>& cl)
        {
            std::vector<double> m (numBands, 0.0);
            for (int i : cl)
            {
                const auto& a = segs[(size_t) i].attack;
                double s = 0.0;
                for (auto v : a) s += v;
                for (int b = 0; b < numBands; ++b) m[(size_t) b] += a[(size_t) b] / (s + 1.0e-12);
            }
            return m;
        };
        // Keep groups seen at least twice (or loud one-offs like a crash).
        double loudest = 0.0;
        for (auto& s : segs) loudest = std::max (loudest, s.loud);
        std::vector<std::vector<int>> keep;
        for (auto& cl : clusters)
        {
            double l = 0.0;
            for (int i : cl) l = std::max (l, segs[(size_t) i].loud);
            if (cl.size() >= 2 || l > 0.5 * loudest) keep.push_back (cl);
        }
        std::sort (keep.begin(), keep.end(), [] (const auto& a, const auto& b) { return a.size() > b.size(); });

        // Drop groups that are two other groups played together (kick + hat).
        std::vector<std::vector<double>> spec;
        for (auto& cl : keep) spec.push_back (meanAttack (cl));
        std::vector<bool> combo (keep.size(), false);
        for (size_t i = 0; i < keep.size(); ++i)
            for (size_t j = 0; j < keep.size() && ! combo[i]; ++j)
                for (size_t k = j + 1; k < keep.size() && ! combo[i]; ++k)
                {
                    if (j == i || k == i || combo[j] || combo[k]) continue;
                    // Fit Si ~ a*Sj + b*Sk band by band in relative terms (a quiet hat on top of a
                    // kick only shows in the top bands, so plain least squares would never see it).
                    const auto& si = spec[i]; const auto& sj = spec[j]; const auto& sk = spec[k];
                    double mx = 0.0;
                    for (auto v : si) mx = std::max (mx, v);
                    double jj = 0, kk = 0, jk = 0, ij = 0, ik = 0;
                    std::vector<double> w (numBands);
                    for (int b = 0; b < numBands; ++b)
                    {
                        const double wb = 1.0 / (si[(size_t) b] + 1.0e-3 * mx);
                        w[(size_t) b] = wb;
                        const double xj = sj[(size_t) b] * wb, xk = sk[(size_t) b] * wb, y = si[(size_t) b] * wb;
                        jj += xj * xj; kk += xk * xk; jk += xj * xk; ij += y * xj; ik += y * xk;
                    }
                    const double det = jj * kk - jk * jk;
                    if (det <= 1.0e-12) continue;
                    const double a = (ij * kk - ik * jk) / det, bb = (ik * jj - ij * jk) / det;
                    if (a <= 0.0 || bb <= 0.0) continue;
                    auto relRes = [&] (double ca, double cb)
                    {
                        double r = 0.0;
                        for (int b = 0; b < numBands; ++b)
                        {
                            const double e = (ca * sj[(size_t) b] + cb * sk[(size_t) b] - si[(size_t) b]) * w[(size_t) b];
                            r += e * e;
                        }
                        return std::sqrt (r / numBands);
                    };
                    const double pair = relRes (a, bb);
                    const double single = std::min (relRes (ij / jj, 0.0), relRes (0.0, ik / kk));
                    int jBands = 0, kBands = 0;
                    for (int b = 0; b < numBands; ++b)
                    {
                        const double pj = a * sj[(size_t) b], pk = bb * sk[(size_t) b];
                        if (pj > 1.5 * pk) ++jBands;
                        if (pk > 1.5 * pj) ++kBands;
                    }
                    if (pair < 0.3 && pair < 0.5 * single && jBands >= 3 && kBands >= 3)
                        combo[i] = true;
                }

        // Representative of each group: loud and with room after it.
        const auto centre = [] (int band) { return bandCentreHz (band); };
        for (size_t ci = 0; ci < keep.size() && (int) out.size() < maxSounds; ++ci)
        {
            if (combo[ci]) continue;
            const auto& cl = keep[ci];
            int rep = cl.front();
            double best = -1.0;
            int narrowest = numBands;
            for (int i : cl) narrowest = std::min (narrowest, segs[(size_t) i].bandwidth);
            for (int i : cl)
            {
                const auto& s = segs[(size_t) i];
                // loud, room after it, nothing ringing under it, nothing else hit with it
                const double score = std::sqrt (s.loud) * std::min (s.gap, 0.4) / (1.0 + 20.0 * s.bleed)
                                   * std::pow (0.8, s.bandwidth - narrowest);
                if (score > best) { best = score; rep = i; }
            }
            const auto& s = segs[(size_t) rep];

            FoundSound f;
            f.count = (int) cl.size();
            {
                std::vector<std::pair<double, double>> ranked;   // score, seconds
                for (int i : cl)
                {
                    const auto& m = segs[(size_t) i];
                    const double sc = std::sqrt (m.loud) * std::min (m.gap, 0.4) / (1.0 + 20.0 * m.bleed) * std::pow (0.8, m.bandwidth - narrowest);
                    ranked.push_back ({ i == rep ? 1.0e30 : sc, (m.start - padSamples) / analysisRate });
                }
                std::sort (ranked.begin(), ranked.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
                for (auto& r : ranked) f.examples.push_back (r.second);
            }
            f.mono.assign (x.begin() + s.start, x.begin() + s.end);
            extendTail (f.mono);
            const int fade = juce::jmin ((int) f.mono.size() / 4, (int) (0.006 * analysisRate));
            for (int i = 0; i < fade; ++i) f.mono[f.mono.size() - 1 - (size_t) i] *= (float) i / (float) fade;

            // What is it? Energy split by frequency, and how long it rings.
            const auto& m = spec[ci];
            double low = 0, lowMid = 0, mid = 0, high = 0, lowPeak = 0;
            for (int b = 0; b < numBands; ++b)
            {
                const double hz = centre (b), v = m[(size_t) b];
                if (hz < 150.0) { low += v; if (v > lowPeak) { lowPeak = v; f.pitchHz = (float) hz; } }
                else if (hz < 500.0) lowMid += v;
                else if (hz < 5000.0) mid += v;
                else high += v;
            }
            {
                double mxb = 0.0;
                for (auto v : m) mxb = std::max (mxb, v);
                for (auto v : m) if (v > 0.0316 * mxb) ++f.bandwidth;
            }
            const double tot = low + lowMid + mid + high + 1.0e-12;
            low /= tot; lowMid /= tot; mid /= tot; high /= tot;

            // Ring time, per hit of this group (median): how long its new sound stays within
            // 20 dB of its peak. Hats are timed on the top bands only, so a kick ringing
            // underneath doesn't make a closed hat look open.
            auto ringOf = [&] (const Seg& sg, bool topOnly)
            {
                int b0 = 0;
                if (topOnly) while (b0 < numBands - 1 && centre (b0) < 4000.0) ++b0;
                std::vector<double> pre ((size_t) numBands, 0.0);
                for (int b = b0; b < numBands; ++b)
                    for (int t = juce::jmax (0, sg.frame - 6); t <= sg.frame - 4; ++t) pre[(size_t) b] = std::max (pre[(size_t) b], (double) V.at (t, b));
                const int a0 = sg.frame - 1, a1 = juce::jmin (V.frames, sg.end / hopSize);
                double pkE = 0.0; int r = 0;
                std::vector<double> e ((size_t) juce::jmax (0, a1 - a0), 0.0);
                for (int t = a0; t < a1; ++t)
                {
                    double v = 0.0;
                    for (int b = b0; b < numBands; ++b) v += std::max (0.0, (double) V.at (t, b) - pre[(size_t) b]);
                    e[(size_t) (t - a0)] = v;
                    pkE = std::max (pkE, v);
                }
                for (size_t t = 0; t < e.size(); ++t) if (e[t] > pkE * 0.1) r = (int) t;
                return r / framesPerSecond;
            };
            auto medianRing = [&] (bool topOnly)
            {
                std::vector<double> r;
                for (int i : cl) r.push_back (ringOf (segs[(size_t) i], topOnly));
                std::nth_element (r.begin(), r.begin() + (long) r.size() / 2, r.end());
                return r[r.size() / 2];
            };
            const double ringSec = medianRing (high > 0.5);

            {
                std::vector<float> lp;
                for (int i : cl) if (segs[(size_t) i].lowPitch > 0.0f) lp.push_back (segs[(size_t) i].lowPitch);
                if (! lp.empty())
                {
                    std::nth_element (lp.begin(), lp.begin() + (long) lp.size() / 2, lp.end());
                    f.pitchHz = lp[lp.size() / 2];
                }
            }

            if (high > 0.5)
                f.kind = ringSec < 0.1 ? Kind::HatClosed : (ringSec < 0.5 && s.gap < 0.7 ? Kind::HatOpen : Kind::Cymbal);
            else if (low > 0.4 && low > lowMid)
                f.kind = Kind::Kick;
            else if (low + lowMid > 0.55 && mid + high < 0.35)
                f.kind = Kind::Tom;
            else
                f.kind = Kind::Snare;
            out.push_back (std::move (f));
        }

        // Low drums: the one heard most is the kick; low drums ringing at a clearly different
        // (higher) pitch are toms, not more kicks.
        {
            int kick = -1;
            for (size_t i = 0; i < out.size(); ++i)
                if ((out[i].kind == Kind::Kick || out[i].kind == Kind::Tom) && (kick < 0 || out[i].count > out[(size_t) kick].count))
                    kick = (int) i;
            if (kick >= 0)
            {
                const float kp = out[(size_t) kick].pitchHz;
                out[(size_t) kick].kind = Kind::Kick;
                for (size_t i = 0; i < out.size(); ++i)
                {
                    if ((int) i == kick || (out[i].kind != Kind::Kick && out[i].kind != Kind::Tom)) continue;
                    const float p = out[i].pitchHz;
                    if (kp > 0.0f && p > 0.0f)
                        out[i].kind = p > kp * 1.25f ? Kind::Tom : Kind::Kick;
                }
            }
        }

        // Cleanest of each kind first: a kick with a hat on top covers more bands than a kick alone.
        std::stable_sort (out.begin(), out.end(), [] (const FoundSound& a, const FoundSound& b)
        {
            if (a.kind != b.kind) return (int) a.kind < (int) b.kind;
            // narrower is cleaner, but a sound heard many times beats a one-off
            return a.bandwidth - 4.0 * std::log2 ((double) a.count) < b.bandwidth - 4.0 * std::log2 ((double) b.count);
        });
        for (size_t i = 0; i < out.size(); ++i)
            out[i].primary = i == 0 || out[i].kind != out[i - 1].kind;
        return out;
    }
}

namespace ht
{
    std::vector<double> HitDetector::onsets (const std::vector<float>& loopMono)
    {
        std::vector<double> out;
        if (loopMono.empty()) return out;
        const auto x = padded (loopMono);
        const auto flux = Spectrogram::compute (x).flux();
        float maxF = 0.0f;
        for (auto v : flux) maxF = std::max (maxF, v);
        for (int c : findCandidates (flux))
            if (flux[(size_t) c] >= 0.04f * maxF)
                out.push_back (std::max (0.0, ((double) c * hopSize - padSamples) / analysisRate));
        return out;
    }

    std::vector<float> HitDetector::cutSoundAt (const std::vector<float>& loopMono, double seconds, double* startOut)
    {
        const int total = (int) loopMono.size();
        const int from = juce::jlimit (0, total, (int) ((seconds - 0.15) * analysisRate));
        const int to = juce::jlimit (from, total, (int) ((seconds + 1.6) * analysisRate));
        if (to - from < (int) (0.1 * analysisRate)) return {};

        const std::vector<float> part (loopMono.begin() + from, loopMono.begin() + to);
        const auto x = padded (part);
        const int n = (int) x.size();
        const auto flux = Spectrogram::compute (x).flux();
        const auto cands = findCandidates (flux);
        if (cands.empty()) return {};
        float maxF = 0.0f;
        for (auto v : flux) maxF = std::max (maxF, v);

        // the hit nearest to where you clicked
        const double want = (seconds - from / analysisRate) * analysisRate + padSamples;
        size_t ci = 0;
        double bestD = 1.0e30;
        for (size_t i = 0; i < cands.size(); ++i)
        {
            const double d = std::abs ((double) cands[i] * hopSize - want);
            if (d < bestD && flux[(size_t) cands[i]] >= 0.04f * maxF) { bestD = d; ci = i; }
        }
        if (bestD > 0.12 * analysisRate) return {};
        const int c = cands[ci];

        constexpr int blk = 64;
        const int w0 = juce::jmax (padSamples, c * hopSize - 3 * fftSize / 4), w1 = juce::jmin (n - blk, c * hopSize + hopSize);
        int start = juce::jmax (padSamples, c * hopSize - fftSize / 2);
        if (w1 - w0 >= 4 * blk)
        {
            std::vector<double> e;
            double eMax = 0.0;
            for (int i = w0; i + blk <= w1 + blk; i += blk / 2)
            {
                double v = 0.0;
                for (int k = 0; k < blk; ++k) { const double q = x[(size_t) (i + k)]; v += q * q; }
                e.push_back (v);
                eMax = std::max (eMax, v);
            }
            int jumpAt = 2;
            double bestJump = 0.0;
            for (size_t k = 2; k < e.size(); ++k)
            {
                if (e[k] < 0.02 * eMax) continue;
                const double jump = e[k] / (e[k - 2] + 1.0e-4 * eMax);
                if (jump > bestJump) { bestJump = jump; jumpAt = (int) k; }
            }
            start = juce::jmax (padSamples, w0 + (jumpAt - 2) * (blk / 2));
        }
        int end = juce::jmin (n - fftSize, start + (int) (1.5 * analysisRate));
        for (size_t k = ci + 1; k < cands.size(); ++k)
            if (flux[(size_t) cands[k]] >= 0.08f * maxF) { end = juce::jmin (end, (cands[k] - 2) * hopSize); break; }
        if (end - start < (int) (0.03 * analysisRate)) return {};

        std::vector<float> out (x.begin() + start, x.begin() + end);
        extendTail (out);
        const int fade = juce::jmin ((int) out.size() / 4, (int) (0.006 * analysisRate));
        for (int i = 0; i < fade; ++i) out[out.size() - 1 - (size_t) i] *= (float) i / (float) fade;
        if (startOut != nullptr) *startOut = (from + start - padSamples) / analysisRate;
        return out;
    }
}
