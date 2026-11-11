#include "AnalysisFreshness.h"

#include <cstring>

FreshnessAction DecideFreshness(FreshnessClock& clock, const FreshnessObservation& observation) {
    // A stop, pause, end of file, mic stop, source switch, or successful load
    // wins over samples that were already sitting in the ring.
    if (observation.stopGeneration != clock.lastStopGeneration) {
        clock.lastStopGeneration = observation.stopGeneration;
        clock.lastProduced = observation.produced;
        clock.secondsWithoutSamples = 0.0f;
        return FreshnessAction::Silence;
    }

    if (observation.produced != clock.lastProduced && observation.haveFullWindow) {
        clock.lastProduced = observation.produced;
        clock.secondsWithoutSamples = 0.0f;
        clock.haveAnalysis = true;
        return FreshnessAction::Analyse;
    }

    // Not live: one analysis call with nothing new is enough. The call itself
    // is the interval, so pause and stop go quiet on the next ProcessAudio.
    if (!observation.sourceLive) {
        clock.lastProduced = observation.produced;
        clock.secondsWithoutSamples = 0.0f;
        return FreshnessAction::Silence;
    }

    float dt = observation.frameSeconds;
    if (!std::isfinite(dt) || dt < 0.0f) {
        dt = 0.0f;
    }
    clock.secondsWithoutSamples += dt;
    if (clock.secondsWithoutSamples >= kPlayingStaleSeconds) {
        clock.lastProduced = observation.produced;
        return FreshnessAction::Silence;
    }
    return FreshnessAction::Hold;
}

void ResetSpectrumHistory(float* levels, float* peaks, float* peakVelocity, float* peakHold, int count) {
    if (count <= 0) {
        return;
    }
    const size_t bytes = static_cast<size_t>(count) * sizeof(float);
    if (levels != nullptr) {
        std::memset(levels, 0, bytes);
    }
    if (peaks != nullptr) {
        std::memset(peaks, 0, bytes);
    }
    if (peakVelocity != nullptr) {
        std::memset(peakVelocity, 0, bytes);
    }
    if (peakHold != nullptr) {
        std::memset(peakHold, 0, bytes);
    }
}

bool VisualGenerationChanged(uint64_t previous, uint64_t current) {
    return previous != current;
}
