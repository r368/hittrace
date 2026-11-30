#include "Spectrogram.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>

namespace ht
{
    namespace
    {
        constexpr double lowHz = 30.0, highHz = 18000.0;

        double edgeHz (int i)   // numBands + 2 edges for triangular filters
        {
            return lowHz * std::pow (highHz / lowHz, (double) i / (numBands + 1));
        }

        struct FilterBank
        {
            // For each band: first bin and weights.
            std::vector<int> start;
            std::vector<std::vector<float>> w;

            FilterBank()
            {
                const double binHz = analysisRate / fftSize;
                start.resize (numBands);
                w.resize (numBands);
                for (int b = 0; b < numBands; ++b)
                {
                    const double lo = edgeHz (b), mid = edgeHz (b + 1), hi = edgeHz (b + 2);
                    int k0 = (int) std::floor (lo / binHz), k1 = (int) std::ceil (hi / binHz);
                    k0 = juce::jmax (1, k0);
                    k1 = juce::jmin (fftSize / 2, juce::jmax (k0 + 1, k1));
                    start[(size_t) b] = k0;
                    auto& ww = w[(size_t) b];
                    double sum = 0.0;
                    for (int k = k0; k < k1; ++k)
                    {
                        const double f = k * binHz;
                        double v = f < mid ? (f - lo) / (mid - lo) : (hi - f) / (hi - mid);
                        v = juce::jlimit (0.0, 1.0, v);
                        ww.push_back ((float) v);
                        sum += v;
                    }
                    // Narrow low bands may fall between bins: give them the nearest bin.
                    if (sum < 1.0e-6)
                    {
                        const int k = juce::jlimit (1, fftSize / 2 - 1, (int) std::lround (mid / binHz));
                        start[(size_t) b] = k;
                        ww.assign (1, 1.0f);
                    }
                }
            }
        };

        const FilterBank& filterBank()
        {
            static const FilterBank fb;
            return fb;
        }
    }

    float bandCentreHz (int band) { return (float) edgeHz (band + 1); }

    std::vector<float> toAnalysisMono (const juce::AudioBuffer<float>& audio, double sr, double maxSeconds)
    {
        const int chans = audio.getNumChannels();
        const int len = juce::jmin (audio.getNumSamples(), (int) (maxSeconds * sr));
        if (chans == 0 || len <= 0 || sr <= 0.0)
            return {};

        std::vector<float> mono ((size_t) len, 0.0f);
        for (int c = 0; c < chans; ++c)
        {
            const float* src = audio.getReadPointer (c);
            for (int i = 0; i < len; ++i) mono[(size_t) i] += src[i] / (float) chans;
        }

        if (std::abs (sr - analysisRate) < 0.5)
            return mono;

        const double ratio = sr / analysisRate;   // input samples per output sample
        const int outLen = (int) std::floor (len / ratio);
        std::vector<float> out ((size_t) juce::jmax (0, outLen), 0.0f);
        // Pad so the interpolator can read past the end.
        mono.resize (mono.size() + 16, 0.0f);
        juce::LagrangeInterpolator interp;
        interp.process (ratio, mono.data(), out.data(), outLen);
        return out;
    }

    Spectrogram Spectrogram::compute (const std::vector<float>& mono)
    {
        Spectrogram s;
        const int n = (int) mono.size();
        s.frames = n / hopSize + 1;
        s.mag.assign ((size_t) s.frames * numBands, 0.0f);

        juce::dsp::FFT fft (fftOrder);
        std::vector<float> window ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);
        // Scale so a full-scale sine reads about 1.0 in its band.
        const float norm = 2.0f / (0.5f * fftSize);

        std::vector<float> buf ((size_t) fftSize * 2);
        const auto& fb = filterBank();

        for (int t = 0; t < s.frames; ++t)
        {
            const int centre = t * hopSize;
            for (int i = 0; i < fftSize; ++i)
            {
                const int idx = centre - fftSize / 2 + i;
                buf[(size_t) i] = (idx >= 0 && idx < n) ? mono[(size_t) idx] * window[(size_t) i] : 0.0f;
            }
            std::fill (buf.begin() + fftSize, buf.end(), 0.0f);
            fft.performFrequencyOnlyForwardTransform (buf.data(), true);

            float* out = s.frame (t);
            for (int b = 0; b < numBands; ++b)
            {
                const auto& ww = fb.w[(size_t) b];
                const int k0 = fb.start[(size_t) b];
                double e = 0.0;
                for (size_t j = 0; j < ww.size(); ++j)
                {
                    const double m = buf[(size_t) k0 + j] * norm;
                    e += ww[j] * m * m;
                }
                out[b] = (float) std::sqrt (e);
            }
        }
        return s;
    }

    std::vector<float> Spectrogram::flux() const
    {
        std::vector<float> f ((size_t) frames, 0.0f);
        if (frames < 2) return f;

        float peak = 1.0e-9f;
        for (auto v : mag) peak = std::max (peak, v);
        const float gamma = 1000.0f / peak;   // compression relative to the loudest band

        for (int t = 1; t < frames; ++t)
        {
            double sum = 0.0;
            for (int b = 0; b < numBands; ++b)
            {
                const float prev = at (t - 1, b);
                const float d = std::log1p (gamma * at (t, b)) - std::log1p (gamma * prev);
                if (d > 0.0f) sum += d;
            }
            f[(size_t) t] = (float) (sum / numBands);
        }
        return f;
    }
}
