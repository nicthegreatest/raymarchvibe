#pragma once

#include <cstddef>
#include <cstring>

// Mono sample for one interleaved frame, used by the file and microphone FFT rings.
//   1 channel: the sample itself.
//   2 or more: (first + second) * 0.5, stride = channels. Later channels are ignored.
// Stereo is the same expression the file ring used to apply with a hard-coded stride of 2.
inline float DownmixFrame(const float* frame, int channels) {
    if (frame == nullptr || channels <= 0) {
        return 0.0f;
    }
    if (channels == 1) {
        return frame[0];
    }
    return (frame[0] + frame[1]) * 0.5f;
}

// Writes one mono sample per frame into dst. dst must hold `frames` floats.
inline void DownmixInterleaved(const float* interleaved, size_t frames, int channels, float* dst) {
    if (dst == nullptr || frames == 0) {
        return;
    }
    if (interleaved == nullptr || channels <= 0) {
        std::memset(dst, 0, frames * sizeof(float));
        return;
    }
    if (channels == 1) {
        std::memcpy(dst, interleaved, frames * sizeof(float));
        return;
    }
    for (size_t i = 0; i < frames; ++i) {
        const float* frame = interleaved + i * static_cast<size_t>(channels);
        dst[i] = (frame[0] + frame[1]) * 0.5f;
    }
}
