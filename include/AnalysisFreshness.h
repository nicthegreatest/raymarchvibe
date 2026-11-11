#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

// When the analysed sound stops, the spectrum must not keep painting the last
// block. ProcessAudio asks DecideFreshness what to do with the ring:
//
//   Analyse  A new full window arrived and the source was not just stopped.
//   Hold     The transport still says the source is live, but nothing new has
//            arrived yet. The previous spectrum stays until the gap reaches
//            kPlayingStaleSeconds (100 ms).
//   Silence  The source was stopped, or nothing new arrived for one analysis
//            call while it is not live, or the live gap reached 100 ms.
//            The caller zeroes the raw FFT, drops the ring, and lets the
//            bands decay with EnvelopeFollow toward 0. It does not snap them.
//
// "Live" is the file transport Playing, or a capture device that is running.
// A microphone does not use the file transport buttons.

inline constexpr float kPlayingStaleSeconds = 0.100f;

enum class FreshnessAction {
    Analyse,
    Hold,
    Silence
};

struct FreshnessClock {
    uint64_t lastProduced = 0;
    uint64_t lastStopGeneration = 0;
    float secondsWithoutSamples = 0.0f;
    bool haveAnalysis = false;
};

struct FreshnessObservation {
    uint64_t produced = 0;
    uint64_t stopGeneration = 0;
    bool sourceLive = false;
    float frameSeconds = 0.0f;
    bool haveFullWindow = false;
};

// Same step the band envelope already used: snap when the target is higher,
// otherwise move toward it by k = 1 - exp(-dt / tau), with dt clamped.
inline float EnvelopeFollow(float current, float target, float frameSeconds, float tau, float minDt, float maxDt) {
    const float dt = std::min(std::max(frameSeconds, minDt), maxDt);
    const float k = 1.0f - std::exp(-dt / tau);
    return (target >= current) ? target : current + (target - current) * k;
}

FreshnessAction DecideFreshness(FreshnessClock& clock, const FreshnessObservation& observation);

// Spectrum bar memory is keyed to VisualGeneration(). A change clears it.
void ResetSpectrumHistory(float* levels, float* peaks, float* peakVelocity, float* peakHold, int count);
bool VisualGenerationChanged(uint64_t previous, uint64_t current);
