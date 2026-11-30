#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace ht
{
    // Everything is analysed at one internal rate, so a one-shot and a loop recorded at
    // different sample rates still line up frame for frame.
    constexpr double analysisRate = 44100.0;
    constexpr int    fftOrder     = 10;            // 1024-point window (23 ms)
    constexpr int    fftSize      = 1 << fftOrder;
    constexpr int    hopSize      = 256;           // 5.8 ms per frame
    constexpr int    numBands     = 40;            // log-spaced, 30 Hz .. 18 kHz
    constexpr double framesPerSecond = analysisRate / hopSize;

    // Mixes to mono and resamples to analysisRate.
    std::vector<float> toAnalysisMono (const juce::AudioBuffer<float>& audio, double sampleRate, double maxSeconds = 600.0);

    // Magnitude per log band per frame. Frame t is centred on sample t * hopSize.
    struct Spectrogram
    {
        int frames = 0;
        std::vector<float> mag;   // frames * numBands, frame-major

        float*       frame (int t)       { return mag.data() + (size_t) t * numBands; }
        const float* frame (int t) const { return mag.data() + (size_t) t * numBands; }
        float at (int t, int b) const    { return mag[(size_t) t * numBands + (size_t) b]; }

        static Spectrogram compute (const std::vector<float>& mono);

        // Positive change of log-compressed band magnitude: peaks where something new starts.
        std::vector<float> flux() const;
    };

    // Centre frequency of each band (for drawing / tests).
    float bandCentreHz (int band);
}
