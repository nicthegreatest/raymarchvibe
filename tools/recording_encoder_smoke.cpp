// One second of synthetic pictures and a sample-zero click, through VideoRecorder,
// with no GL context. Built only on request. Not part of RaymarchVibeTests.

#include "VideoRecorder.h"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <unistd.h>
#include <vector>

int main() {
    const std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("raymarchvibe-smoke-" + std::to_string(static_cast<long long>(::getpid())));
    std::error_code removeError;
    std::filesystem::remove_all(root, removeError);
    std::filesystem::create_directories(root);
    const std::filesystem::path file = root / "smoke.mp4";

    const int width = 64;
    const int height = 64;
    const int fps = 60;
    const int rate = 48000;
    const int frames = fps;
    const int blockFrames = rate / fps;

    VideoRecorder recorder;
    const bool started = recorder.start_recording(
        file.string(), width, height, fps, "mp4", true, rate, 1, true,
        VideoRecorder::VideoQuality::High, VideoRecorder::AudioBitrate::Kbps192,
        true, RecordingSession::SourceKind::AudioFile, 1, false, std::string(), false);
    if (!started) {
        std::cerr << recorder.get_last_error() << "\n";
        return 1;
    }

    std::vector<uint8_t> rgba(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
    std::vector<float> block(static_cast<size_t>(blockFrames), 0.f);
    for (int tick = 0; tick < frames; ++tick) {
        rgba[0] = static_cast<uint8_t>(tick);
        recorder.queue_rgba_frame(rgba.data(), rgba.size(), tick);
        block[0] = (tick == 0) ? 1.f : 0.f;
        recorder.add_audio_frame(block.data(), blockFrames, 1, rate, block.size());
    }

    const VideoRecorder::StopReport report = recorder.stop_recording();
    std::cout << report.message << "\n";
    if (!report.ok || !report.published) {
        std::cerr << "smoke did not publish\n";
        return 1;
    }
    std::cout << file.string() << "\n";
    return 0;
}
