#pragma once

#include <cstdint>
#include <string>

// What is actually open, as opposed to the path typed in the draft box.
struct LoadedMediaView {
    bool loaded = false;
    std::string path;
    std::string displayName;
    int sampleRate = 0;
    int channels = 0;
    uint64_t frameCount = 0;
    float durationSeconds = 0.0f;
};

struct NowPlayingText {
    std::string title;
    bool hasTitle = false;
    bool draftDiffers = false;
};

std::string AudioDisplayName(const std::string& path);
NowPlayingText DescribeNowPlaying(const LoadedMediaView& media, const char* draftPath);
