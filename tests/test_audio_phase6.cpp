#include "check.h"

#include "AnalysisFreshness.h"
#include "AudioDownmix.h"
#include "AudioSystem.h"
#include "CaptureDeviceList.h"
#include "LoadedMediaView.h"
#include "RecordingSession.h"
#include "TransportSequence.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

void writeLe16(std::ostream& out, unsigned value) {
    const unsigned char bytes[2] = {
        static_cast<unsigned char>(value & 0xffu),
        static_cast<unsigned char>((value >> 8) & 0xffu)
    };
    out.write(reinterpret_cast<const char*>(bytes), 2);
}

void writeLe32(std::ostream& out, unsigned value) {
    const unsigned char bytes[4] = {
        static_cast<unsigned char>(value & 0xffu),
        static_cast<unsigned char>((value >> 8) & 0xffu),
        static_cast<unsigned char>((value >> 16) & 0xffu),
        static_cast<unsigned char>((value >> 24) & 0xffu)
    };
    out.write(reinterpret_cast<const char*>(bytes), 4);
}

std::string writePcm16Wav(const std::filesystem::path& path, int sampleRate, int channels, int frames,
                          const int16_t* interleaved) {
    std::ofstream out(path, std::ios::binary);
    CHECK(out.good());
    const unsigned dataBytes = static_cast<unsigned>(frames) * static_cast<unsigned>(channels) * 2u;
    out.write("RIFF", 4);
    writeLe32(out, 36u + dataBytes);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    writeLe32(out, 16u);
    writeLe16(out, 1u);
    writeLe16(out, static_cast<unsigned>(channels));
    writeLe32(out, static_cast<unsigned>(sampleRate));
    writeLe32(out, static_cast<unsigned>(sampleRate) * static_cast<unsigned>(channels) * 2u);
    writeLe16(out, static_cast<unsigned>(channels) * 2u);
    writeLe16(out, 16u);
    out.write("data", 4);
    writeLe32(out, dataBytes);
    if (interleaved != nullptr) {
        for (unsigned i = 0; i < dataBytes / 2u; ++i) {
            writeLe16(out, static_cast<unsigned>(static_cast<uint16_t>(interleaved[i])));
        }
    }
    CHECK(out.good());
    return path.string();
}

void fillIsolated(std::vector<float>& interleaved, int channels, int hotChannel, float value) {
    const size_t frames = interleaved.size() / static_cast<size_t>(channels);
    for (size_t frame = 0; frame < frames; ++frame) {
        for (int channel = 0; channel < channels; ++channel) {
            interleaved[frame * static_cast<size_t>(channels) + static_cast<size_t>(channel)] =
                (channel == hotChannel) ? value : 0.0f;
        }
    }
}

bool sameFloats(const float* a, const float* b, size_t count) {
    return std::memcmp(a, b, count * sizeof(float)) == 0;
}

void testDownmixRules() {
    const float signal = 0.5f;
    const int frames = 8;
    const int channelCounts[] = {1, 2, 4, 8};
    for (int channels : channelCounts) {
        std::vector<float> interleaved(static_cast<size_t>(frames) * static_cast<size_t>(channels), 0.0f);
        std::vector<float> mixed(static_cast<size_t>(frames), -1.0f);

        fillIsolated(interleaved, channels, 0, signal);
        DownmixInterleaved(interleaved.data(), static_cast<size_t>(frames), channels, mixed.data());
        const float expect0 = (channels == 1) ? signal : (signal + 0.0f) * 0.5f;
        for (int i = 0; i < frames; ++i) {
            CHECK(mixed[static_cast<size_t>(i)] == expect0);
        }

        if (channels >= 2) {
            fillIsolated(interleaved, channels, 1, signal);
            DownmixInterleaved(interleaved.data(), static_cast<size_t>(frames), channels, mixed.data());
            const float expect1 = (0.0f + signal) * 0.5f;
            for (int i = 0; i < frames; ++i) {
                CHECK(mixed[static_cast<size_t>(i)] == expect1);
            }
        }

        if (channels > 2) {
            fillIsolated(interleaved, channels, 3, signal);
            DownmixInterleaved(interleaved.data(), static_cast<size_t>(frames), channels, mixed.data());
            for (int i = 0; i < frames; ++i) {
                CHECK(mixed[static_cast<size_t>(i)] == 0.0f);
            }
        }
    }

    std::vector<float> stereo(static_cast<size_t>(frames) * 2u);
    for (int i = 0; i < frames; ++i) {
        stereo[static_cast<size_t>(i) * 2u] = 0.25f * static_cast<float>(i + 1);
        stereo[static_cast<size_t>(i) * 2u + 1u] = -0.125f * static_cast<float>(i + 3);
    }
    std::vector<float> got(static_cast<size_t>(frames), 0.0f);
    std::vector<float> oldLoop(static_cast<size_t>(frames), 0.0f);
    DownmixInterleaved(stereo.data(), static_cast<size_t>(frames), 2, got.data());
    for (int i = 0; i < frames; ++i) {
        const float* s = stereo.data();
        oldLoop[static_cast<size_t>(i)] = (s[i * 2] + s[i * 2 + 1]) * 0.5f;
    }
    CHECK(sameFloats(got.data(), oldLoop.data(), static_cast<size_t>(frames)));

    std::vector<float> mono = {0.1f, -0.2f, 0.3f, 0.0f};
    std::vector<float> monoOut(mono.size(), 1.0f);
    DownmixInterleaved(mono.data(), mono.size(), 1, monoOut.data());
    CHECK(sameFloats(monoOut.data(), mono.data(), mono.size()));
}

void testFreshnessRules() {
    FreshnessClock clock;
    FreshnessObservation obs;
    obs.produced = 1;
    obs.stopGeneration = 0;
    obs.sourceLive = true;
    obs.frameSeconds = 1.0f / 60.0f;
    obs.haveFullWindow = true;
    CHECK(DecideFreshness(clock, obs) == FreshnessAction::Analyse);
    CHECK(clock.haveAnalysis);

    obs.produced = 1;
    obs.frameSeconds = kPlayingStaleSeconds * 0.5f;
    CHECK(DecideFreshness(clock, obs) == FreshnessAction::Hold);
    obs.frameSeconds = kPlayingStaleSeconds * 0.5f;
    CHECK(DecideFreshness(clock, obs) == FreshnessAction::Silence);

    obs.produced = 2;
    obs.haveFullWindow = true;
    obs.sourceLive = true;
    CHECK(DecideFreshness(clock, obs) == FreshnessAction::Analyse);

    obs.stopGeneration = 1;
    CHECK(DecideFreshness(clock, obs) == FreshnessAction::Silence);

    obs.produced = 3;
    obs.haveFullWindow = true;
    CHECK(DecideFreshness(clock, obs) == FreshnessAction::Analyse);

    const float tau = AudioSystem::TAU_DECAY;
    float band = 0.8f;
    float previous = band;
    bool decreased = false;
    for (int i = 0; i < 30; ++i) {
        band = EnvelopeFollow(band, 0.0f, 1.0f / 60.0f, tau, AudioSystem::ENVELOPE_MIN_DT, AudioSystem::ENVELOPE_MAX_DT);
        CHECK(band <= previous);
        CHECK(band >= 0.0f);
        if (band < previous) {
            decreased = true;
        }
        previous = band;
    }
    CHECK(decreased);
    CHECK(band < 0.8f);

    const float literalDt = std::min(std::max(1.0f / 60.0f, AudioSystem::ENVELOPE_MIN_DT), AudioSystem::ENVELOPE_MAX_DT);
    const float literalK = 1.0f - std::exp(-literalDt / tau);
    const float current = 0.4f;
    const float target = 0.1f;
    const float literal = (target >= current) ? target : current + (target - current) * literalK;
    CHECK(EnvelopeFollow(current, target, 1.0f / 60.0f, tau, AudioSystem::ENVELOPE_MIN_DT, AudioSystem::ENVELOPE_MAX_DT) == literal);
    const float attack = 0.9f;
    CHECK(EnvelopeFollow(current, attack, 1.0f / 60.0f, tau, AudioSystem::ENVELOPE_MIN_DT, AudioSystem::ENVELOPE_MAX_DT) == attack);
}

void testTransportSequenceRules() {
    std::atomic<uint64_t> word{PackTransport(0, TransportPhase::Stopped)};
    const uint64_t playing = PublishTransport(word, TransportPhase::Playing);
    const uint64_t captured = playing;
    PublishTransport(word, TransportPhase::Playing);
    CHECK(!TryApplyEndOfFile(word, captured));
    CHECK(TransportPhaseOf(LoadTransportWord(word)) == TransportPhase::Playing);

    const uint64_t again = PublishTransport(word, TransportPhase::Playing);
    CHECK(TryApplyEndOfFile(word, again));
    CHECK(TransportPhaseOf(LoadTransportWord(word)) == TransportPhase::Stopped);
    CHECK(TransportSequenceOf(LoadTransportWord(word)) == TransportSequenceOf(again));

    const uint64_t seek = BumpTransportSequence(word);
    CHECK(TransportPhaseOf(seek) == TransportPhase::Stopped);
    CHECK(TransportSequenceOf(seek) == TransportSequenceOf(again) + 1u);
    CHECK(!TryApplyEndOfFile(word, again));
}

void testCaptureDeviceEntries() {
    const std::vector<std::string> names = {"Mic", "Mic", "Line"};
    const std::vector<uint64_t> hashes = {10, 20, 10};
    const std::vector<CaptureDeviceEntry> entries = BuildCaptureDeviceEntries(names, hashes);
    CHECK(entries.size() == 3u);
    CHECK(entries[0].display == "Mic");
    CHECK(entries[1].display == "Mic (2)");
    CHECK(entries[0].selectable != entries[1].selectable);
    CHECK(entries[0].selectable == "Mic##0");
    CHECK(entries[1].selectable == "Mic (2)##1");
    CHECK(entries[0].idHash == 10u);
    CHECK(entries[1].idHash == 20u);
    CHECK(entries[0].idHash != entries[1].idHash);
    CHECK(CaptureDeviceIndexForRow(1, static_cast<int>(entries.size())) == 1);
    CHECK(CaptureDeviceIndexForRow(0, static_cast<int>(entries.size())) == 0);
    CHECK(CaptureDeviceIndexForRow(3, static_cast<int>(entries.size())) == -1);
    CHECK(names[0] == names[1]);

    unsigned char idA[4] = {1, 2, 3, 4};
    unsigned char idB[4] = {1, 2, 3, 5};
    CHECK(HashDeviceId(idA, 4) != HashDeviceId(idB, 4));
    CHECK(HashDeviceId(idA, 4) == HashDeviceId(idA, 4));
}

void testNowPlayingText() {
    LoadedMediaView media;
    media.loaded = true;
    media.path = "/tmp/song-a.wav";
    media.displayName = AudioDisplayName(media.path);
    CHECK(media.displayName == "song-a.wav");
    const NowPlayingText typed = DescribeNowPlaying(media, "/tmp/song-b.wav");
    CHECK(typed.hasTitle);
    CHECK(typed.title == "song-a.wav");
    CHECK(typed.draftDiffers);
    const NowPlayingText same = DescribeNowPlaying(media, media.path.c_str());
    CHECK(!same.draftDiffers);
    CHECK(same.title == media.displayName);

    LoadedMediaView empty;
    const NowPlayingText none = DescribeNowPlaying(empty, "draft.wav");
    CHECK(!none.hasTitle);
    CHECK(none.title == "No file");
    CHECK(!none.draftDiffers);
}

void testSpectrumHistoryReset() {
    float levels[4] = {0.2f, 0.4f, 0.6f, 0.8f};
    float peaks[4] = {0.3f, 0.5f, 0.7f, 0.9f};
    float velocity[4] = {1.0f, 2.0f, 3.0f, 4.0f};
    float hold[4] = {0.4f, 0.4f, 0.4f, 0.4f};
    CHECK(!VisualGenerationChanged(3, 3));
    CHECK(VisualGenerationChanged(3, 4));
    ResetSpectrumHistory(levels, peaks, velocity, hold, 4);
    for (int i = 0; i < 4; ++i) {
        CHECK(levels[i] == 0.0f);
        CHECK(peaks[i] == 0.0f);
        CHECK(velocity[i] == 0.0f);
        CHECK(hold[i] == 0.0f);
    }
}

void testFailedReplacementWitness() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "raymarchvibe-phase6-load";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    CHECK(std::filesystem::is_directory(dir));

    const int frames = 64;
    std::vector<int16_t> pcm(static_cast<size_t>(frames) * 2u, 1000);
    const std::string pathA = writePcm16Wav(dir / "a.wav", 8000, 2, frames, pcm.data());
    const std::string missing = (dir / "missing-b.wav").string();
    const std::string corrupt = (dir / "corrupt-b.wav").string();
    {
        std::ofstream junk(corrupt, std::ios::binary);
        junk << "this is not audio";
    }
    const std::string emptyFrames = writePcm16Wav(dir / "empty-b.wav", 8000, 2, 0, nullptr);

    AudioSystem audio;
    audio.LoadWavFile(pathA.c_str());
    CHECK(audio.IsAudioFileLoaded());
    int rate = 0;
    int channels = 0;
    CHECK(audio.ReadLoadedFileFormat(rate, channels));
    CHECK(rate == 8000);
    CHECK(channels == 2);
    const uint64_t generation = audio.FileGeneration();
    audio.SetPlaybackProgress(0.5f);
    const float progress = audio.GetPlaybackProgress();
    CHECK(progress > 0.0f);
    const auto transport = audio.GetTransportState();

    audio.ClearLastError();
    audio.LoadWavFile(missing.c_str());
    CHECK(audio.IsAudioFileLoaded());
    CHECK(audio.FileGeneration() == generation);
    CHECK(audio.GetPlaybackProgress() == progress);
    CHECK(audio.GetTransportState() == transport);
    CHECK(audio.ReadLoadedFileFormat(rate, channels));
    CHECK(rate == 8000);
    CHECK(channels == 2);
    CHECK(audio.GetLastError().find(missing) != std::string::npos);

    audio.ClearLastError();
    audio.LoadWavFile(corrupt.c_str());
    CHECK(audio.IsAudioFileLoaded());
    CHECK(audio.FileGeneration() == generation);
    CHECK(audio.GetPlaybackProgress() == progress);
    CHECK(audio.GetLastError().find(corrupt) != std::string::npos);

    audio.ClearLastError();
    audio.LoadWavFile(emptyFrames.c_str());
    CHECK(audio.IsAudioFileLoaded());
    CHECK(audio.FileGeneration() == generation);
    CHECK(audio.GetLastError().find(emptyFrames) != std::string::npos);

    audio.ClearLastError();
    audio.LoadWavFile("");
    CHECK(audio.IsAudioFileLoaded());
    CHECK(audio.FileGeneration() == generation);
    CHECK(!audio.GetLastError().empty());

    AudioSystem bare;
    const uint64_t bareGeneration = bare.FileGeneration();
    bare.LoadWavFile(missing.c_str());
    CHECK(!bare.IsAudioFileLoaded());
    CHECK(bare.GetTransportState() == AudioSystem::TransportState::Stopped);
    CHECK(bare.FileGeneration() == bareGeneration);
    CHECK(bare.GetLastError().find(missing) != std::string::npos);

    std::filesystem::remove_all(dir, ec);
}

void testStrideWitness() {
    const int frames = 16;
    const float signal = 0.75f;
    for (int channels : {4, 8}) {
        std::vector<float> interleaved(static_cast<size_t>(frames) * static_cast<size_t>(channels), 0.0f);
        fillIsolated(interleaved, channels, 3, signal);
        std::vector<float> expect(static_cast<size_t>(frames), 1.0f);
        DownmixInterleaved(interleaved.data(), static_cast<size_t>(frames), channels, expect.data());
        for (float sample : expect) {
            CHECK(sample == 0.0f);
        }

        AudioSystem fileAudio;
        fileAudio.PushFileSamplesForTest(interleaved.data(), static_cast<size_t>(frames), static_cast<size_t>(channels));
        std::vector<float> got(static_cast<size_t>(frames), 1.0f);
        CHECK(fileAudio.CopyLatestFileWindowForTest(got.data(), got.size()));
        CHECK(sameFloats(got.data(), expect.data(), got.size()));

        AudioSystem micAudio;
        micAudio.PushMicSamplesForTest(interleaved.data(), static_cast<size_t>(frames), static_cast<size_t>(channels));
        std::vector<float> micGot(static_cast<size_t>(frames), 1.0f);
        CHECK(micAudio.CopyLatestMicWindowForTest(micGot.data(), micGot.size()));
        CHECK(sameFloats(micGot.data(), expect.data(), micGot.size()));
    }
}

void testStereoMonoRingMatchesOldLoop() {
    const int frames = 32;
    std::vector<float> stereo(static_cast<size_t>(frames) * 2u);
    for (int i = 0; i < frames; ++i) {
        stereo[static_cast<size_t>(i) * 2u] = 0.2f * static_cast<float>(i);
        stereo[static_cast<size_t>(i) * 2u + 1u] = -0.05f * static_cast<float>(i + 1);
    }
    std::vector<float> oldLoop(static_cast<size_t>(frames), 0.0f);
    for (int i = 0; i < frames; ++i) {
        const float* s = stereo.data();
        oldLoop[static_cast<size_t>(i)] = (s[i * 2] + s[i * 2 + 1]) * 0.5f;
    }
    AudioSystem audio;
    audio.PushFileSamplesForTest(stereo.data(), static_cast<size_t>(frames), 2);
    std::vector<float> got(static_cast<size_t>(frames), 0.0f);
    CHECK(audio.CopyLatestFileWindowForTest(got.data(), got.size()));
    CHECK(sameFloats(got.data(), oldLoop.data(), got.size()));

    std::vector<float> mono(static_cast<size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        mono[static_cast<size_t>(i)] = 0.01f * static_cast<float>(i) - 0.1f;
    }
    AudioSystem monoAudio;
    monoAudio.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    std::vector<float> monoGot(mono.size(), 0.0f);
    CHECK(monoAudio.CopyLatestFileWindowForTest(monoGot.data(), monoGot.size()));
    CHECK(sameFloats(monoGot.data(), mono.data(), mono.size()));

    AudioSystem micMono;
    micMono.PushMicSamplesForTest(mono.data(), mono.size(), 1);
    std::vector<float> micGot(mono.size(), 0.0f);
    CHECK(micMono.CopyLatestMicWindowForTest(micGot.data(), micGot.size()));
    CHECK(sameFloats(micGot.data(), mono.data(), mono.size()));
}

bool anyNonZero(const std::vector<float>& values) {
    for (float value : values) {
        if (value != 0.0f) {
            return true;
        }
    }
    return false;
}

void testFftStaysHotAfterStopWitness() {
    std::vector<float> mono(static_cast<size_t>(AudioSystem::FFT_SIZE));
    const float pi = 3.14159265358979323846f;
    for (int i = 0; i < AudioSystem::FFT_SIZE; ++i) {
        mono[static_cast<size_t>(i)] = std::sin(2.0f * pi * 4.0f * static_cast<float>(i) / static_cast<float>(AudioSystem::FFT_SIZE));
    }
    AudioSystem audio;
    audio.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    audio.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    audio.ProcessAudio(1.0f / 60.0f);
    const std::vector<float> hot = audio.GetFFTData();
    const float hotBass = audio.GetAudioBands()[0];
    CHECK(anyNonZero(hot));
    CHECK(hotBass > 0.0f);

    audio.Stop();
    audio.ProcessAudio(1.0f / 60.0f);
    const std::vector<float> after = audio.GetFFTData();
    CHECK(!anyNonZero(after));
    CHECK(audio.GetAudioBands()[0] < hotBass);
    CHECK(audio.GetAudioBands()[0] >= 0.0f);
}

float pcm16ToFloat(int16_t sample) {
    return static_cast<float>(sample) / 32768.0f;
}

bool nearPcm16(float value, int16_t sample) {
    return std::fabs(value - pcm16ToFloat(sample)) < (2.0f / 32768.0f);
}

std::vector<float> sineWindow() {
    std::vector<float> mono(static_cast<size_t>(AudioSystem::FFT_SIZE));
    const float pi = 3.14159265358979323846f;
    for (int i = 0; i < AudioSystem::FFT_SIZE; ++i) {
        mono[static_cast<size_t>(i)] = std::sin(2.0f * pi * 4.0f * static_cast<float>(i) / static_cast<float>(AudioSystem::FFT_SIZE));
    }
    return mono;
}

void analyseHot(AudioSystem& audio, const std::vector<float>& mono, bool microphone) {
    audio.SetSourceForTest(microphone ? AudioSystem::AudioSource::Microphone : AudioSystem::AudioSource::AudioFile);
    if (microphone) {
        audio.PushMicSamplesForTest(mono.data(), mono.size(), 1);
    } else {
        audio.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    }
    audio.ProcessAudio(1.0f / 60.0f);
}

bool fftSilent(const AudioSystem& audio) {
    return !anyNonZero(audio.GetFFTData());
}

struct StartCtl {
    bool succeed = false;
    int calls = 0;
};

bool playbackStartHook(void* ctx) {
    auto* ctl = static_cast<StartCtl*>(ctx);
    ++ctl->calls;
    return ctl->succeed;
}

struct CaptureSeen {
    int index = -1;
    uint64_t hash = 0;
    int calls = 0;
};

bool captureOpenHook(int index, uint64_t hash, void* ctx) {
    auto* seen = static_cast<CaptureSeen*>(ctx);
    seen->index = index;
    seen->hash = hash;
    ++seen->calls;
    return true;
}

struct EofGate {
    std::atomic<int>* phase = nullptr;
};

void eofBarrier(void* ctx) {
    auto* gate = static_cast<EofGate*>(ctx);
    gate->phase->store(1, std::memory_order_release);
    while (gate->phase->load(std::memory_order_acquire) < 2) {
        std::this_thread::yield();
    }
}

void testRingIsolatedChannels() {
    const int frames = 8;
    const float signal = 0.5f;
    for (int channels : {1, 2, 4, 8}) {
        std::vector<float> interleaved(static_cast<size_t>(frames) * static_cast<size_t>(channels), 0.0f);
        const int hotChannels[] = {0, 1, 3};
        for (int hot : hotChannels) {
            if (hot >= channels) continue;
            fillIsolated(interleaved, channels, hot, signal);
            std::vector<float> expect(static_cast<size_t>(frames), 0.0f);
            DownmixInterleaved(interleaved.data(), static_cast<size_t>(frames), channels, expect.data());

            AudioSystem fileAudio;
            fileAudio.PushFileSamplesForTest(interleaved.data(), static_cast<size_t>(frames), static_cast<size_t>(channels));
            std::vector<float> got(static_cast<size_t>(frames), 1.0f);
            CHECK(fileAudio.CopyLatestFileWindowForTest(got.data(), got.size()));
            CHECK(sameFloats(got.data(), expect.data(), got.size()));

            AudioSystem micAudio;
            micAudio.PushMicSamplesForTest(interleaved.data(), static_cast<size_t>(frames), static_cast<size_t>(channels));
            std::vector<float> micGot(static_cast<size_t>(frames), 1.0f);
            CHECK(micAudio.CopyLatestMicWindowForTest(micGot.data(), micGot.size()));
            CHECK(sameFloats(micGot.data(), expect.data(), micGot.size()));
        }
    }
}

void testMicStereoUsesFileDownmix() {
    const int frames = 16;
    std::vector<float> stereo(static_cast<size_t>(frames) * 2u);
    for (int i = 0; i < frames; ++i) {
        stereo[static_cast<size_t>(i) * 2u] = 0.3f * static_cast<float>(i + 1);
        stereo[static_cast<size_t>(i) * 2u + 1u] = -0.1f * static_cast<float>(i + 2);
    }
    std::vector<float> mixed(static_cast<size_t>(frames), 0.0f);
    DownmixInterleaved(stereo.data(), static_cast<size_t>(frames), 2, mixed.data());
    std::vector<float> oldLoop(static_cast<size_t>(frames), 0.0f);
    for (int i = 0; i < frames; ++i) {
        oldLoop[static_cast<size_t>(i)] = (stereo[static_cast<size_t>(i) * 2u] + stereo[static_cast<size_t>(i) * 2u + 1u]) * 0.5f;
    }
    CHECK(sameFloats(mixed.data(), oldLoop.data(), mixed.size()));
    bool differsFromRaw = false;
    for (int i = 0; i < frames; ++i) {
        if (mixed[static_cast<size_t>(i)] != stereo[static_cast<size_t>(i) * 2u]) differsFromRaw = true;
    }
    CHECK(differsFromRaw);

    AudioSystem mic;
    mic.PushMicSamplesForTest(stereo.data(), static_cast<size_t>(frames), 2);
    std::vector<float> got(static_cast<size_t>(frames), 0.0f);
    CHECK(mic.CopyLatestMicWindowForTest(got.data(), got.size()));
    CHECK(sameFloats(got.data(), oldLoop.data(), got.size()));
}

void testBandsDecayAndResume() {
    const std::vector<float> mono = sineWindow();
    const float frame = 1.0f / 60.0f;

    AudioSystem paused;
    analyseHot(paused, mono, false);
    const float hotBass = paused.GetAudioBands()[0];
    const float hotAtt = paused.GetAudioBandsAtt()[0];
    CHECK(hotBass > 0.0f);
    paused.Pause();
    float expectBass = hotBass;
    float expectAtt = hotAtt;
    for (int i = 0; i < 8; ++i) {
        paused.ProcessAudio(frame);
        expectBass = EnvelopeFollow(expectBass, 0.0f, frame, AudioSystem::TAU_DECAY, AudioSystem::ENVELOPE_MIN_DT, AudioSystem::ENVELOPE_MAX_DT);
        expectAtt = EnvelopeFollow(expectAtt, 0.0f, frame, AudioSystem::TAU_DECAY, AudioSystem::ENVELOPE_MIN_DT, AudioSystem::ENVELOPE_MAX_DT);
        CHECK(fftSilent(paused));
        CHECK(paused.GetAudioBands()[0] == expectBass);
        CHECK(paused.GetAudioBandsAtt()[0] == expectAtt);
    }
    CHECK(paused.GetAudioBands()[0] < hotBass);

    StartCtl start;
    start.succeed = true;
    AudioSystem resumed;
    resumed.SetPlaybackStartOverrideForTest(playbackStartHook, &start);
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "raymarchvibe-phase6-resume";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    std::vector<int16_t> pcm(64, 1000);
    const std::string path = writePcm16Wav(dir / "resume.wav", 8000, 1, 64, pcm.data());
    resumed.LoadWavFile(path.c_str());
    resumed.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    resumed.Play();
    CHECK(resumed.GetTransportState() == AudioSystem::TransportState::Playing);
    analyseHot(resumed, mono, false);
    resumed.Stop();
    resumed.ProcessAudio(frame);
    CHECK(fftSilent(resumed));
    resumed.Play();
    CHECK(resumed.GetTransportState() == AudioSystem::TransportState::Playing);
    resumed.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    resumed.ProcessAudio(frame);
    CHECK(anyNonZero(resumed.GetFFTData()));
    CHECK(resumed.GetAudioBands()[0] > 0.0f);
    std::filesystem::remove_all(dir, ec);

    AudioSystem mic;
    CaptureSeen seen;
    mic.InstallCaptureListForTest({"Mic"}, {7});
    mic.SetCaptureOpenOverrideForTest(captureOpenHook, &seen);
    CHECK(mic.InitializeAndStartSelectedCaptureDevice());
    analyseHot(mic, mono, true);
    const float micBass = mic.GetAudioBands()[0];
    CHECK(micBass > 0.0f);
    mic.Stop();
    mic.ProcessAudio(frame);
    CHECK(fftSilent(mic));
    CHECK(mic.GetAudioBands()[0] < micBass);
    CHECK(mic.GetAudioBands()[0] >= 0.0f);
}

void testPlayingHoldThenStale() {
    StartCtl start;
    start.succeed = true;
    AudioSystem audio;
    audio.SetPlaybackStartOverrideForTest(playbackStartHook, &start);
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "raymarchvibe-phase6-hold";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    std::vector<int16_t> pcm(32, 500);
    const std::string path = writePcm16Wav(dir / "hold.wav", 8000, 1, 32, pcm.data());
    audio.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    audio.LoadWavFile(path.c_str());
    CHECK(audio.GetTransportState() == AudioSystem::TransportState::Playing);
    audio.ProcessAudio(0.04f);
    const std::vector<float> mono = sineWindow();
    audio.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    audio.ProcessAudio(0.04f);
    const std::vector<float> hot = audio.GetFFTData();
    CHECK(anyNonZero(hot));
    audio.ProcessAudio(0.04f);
    CHECK(sameFloats(audio.GetFFTData().data(), hot.data(), hot.size()));
    audio.ProcessAudio(0.07f);
    CHECK(fftSilent(audio));
    std::filesystem::remove_all(dir, ec);
}

void testEqualizerLeavesPushedSamplesAlone() {
    const std::vector<float> mono = sineWindow();
    AudioSystem plain;
    AudioSystem shaped;
    shaped.SetEqualizerEnabled(true);
    shaped.SetEqualizerPreampDb(6.0f);
    shaped.SetEqualizerBandDb(0, 12.0f);
    shaped.SetEqualizerBandDb(3, -12.0f);
    plain.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    shaped.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    plain.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    shaped.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    plain.ProcessAudio(1.0f / 60.0f);
    shaped.ProcessAudio(1.0f / 60.0f);
    CHECK(sameFloats(plain.GetFFTData().data(), shaped.GetFFTData().data(), plain.GetFFTData().size()));
    CHECK(plain.GetAudioBands() == shaped.GetAudioBands());
    CHECK(plain.GetAudioBandsAtt() == shaped.GetAudioBandsAtt());

    AudioSystem plainOff;
    plainOff.SetEqualizerEnabled(false);
    plainOff.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    plainOff.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    plainOff.ProcessAudio(1.0f / 60.0f);
    CHECK(sameFloats(plain.GetFFTData().data(), plainOff.GetFFTData().data(), plain.GetFFTData().size()));
}

void testDeviceStartGatesPlaying() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "raymarchvibe-phase6-device";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    std::vector<int16_t> pcm(48, 1000);
    const std::string path = writePcm16Wav(dir / "play.wav", 8000, 1, 48, pcm.data());

    StartCtl onLoad;
    onLoad.succeed = false;
    AudioSystem loaded;
    loaded.SetPlaybackStartOverrideForTest(playbackStartHook, &onLoad);
    loaded.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    loaded.LoadWavFile(path.c_str());
    CHECK(loaded.IsAudioFileLoaded());
    CHECK(loaded.GetTransportState() == AudioSystem::TransportState::Stopped);
    CHECK(loaded.GetLastError().find("the playback device did not start") != std::string::npos);
    CHECK(onLoad.calls == 1);
    onLoad.succeed = true;
    loaded.Play();
    CHECK(loaded.GetTransportState() == AudioSystem::TransportState::Playing);
    CHECK(loaded.GetLastError().empty());
    CHECK(onLoad.calls == 2);

    StartCtl onPlay;
    onPlay.succeed = false;
    AudioSystem played;
    played.LoadWavFile(path.c_str());
    CHECK(played.IsAudioFileLoaded());
    CHECK(played.GetTransportState() == AudioSystem::TransportState::Stopped);
    played.SetPlaybackStartOverrideForTest(playbackStartHook, &onPlay);
    played.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    played.Play();
    CHECK(played.IsAudioFileLoaded());
    CHECK(played.GetTransportState() == AudioSystem::TransportState::Stopped);
    CHECK(played.GetLastError().find("the playback device did not start") != std::string::npos);
    onPlay.succeed = true;
    played.Play();
    CHECK(played.GetTransportState() == AudioSystem::TransportState::Playing);
    CHECK(played.GetLastError().empty());

    AudioSystem empty;
    empty.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    empty.Play();
    CHECK(empty.GetTransportState() == AudioSystem::TransportState::Stopped);
    CHECK(empty.GetLastError().find("no audio file is loaded") != std::string::npos);
    std::filesystem::remove_all(dir, ec);
}

void testStaleEndOfFile() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "raymarchvibe-phase6-eof";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const int frames = 64;
    std::vector<int16_t> pcm(static_cast<size_t>(frames), 1000);
    const std::string path = writePcm16Wav(dir / "short.wav", 8000, 1, frames, pcm.data());

    StartCtl start;
    start.succeed = true;
    AudioSystem raced;
    raced.SetPlaybackStartOverrideForTest(playbackStartHook, &start);
    raced.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    raced.LoadWavFile(path.c_str());
    CHECK(raced.GetTransportState() == AudioSystem::TransportState::Playing);
    raced.SeekToPcmFrame(60);
    std::atomic<int> phase{0};
    EofGate gate;
    gate.phase = &phase;
    raced.SetTransportEofBarrierForTest(eofBarrier, &gate);
    std::vector<float> output(32, 0.0f);
    std::thread worker([&raced, &output]() {
        raced.RunPlaybackCallbackForTest(output.data(), nullptr, 32);
    });
    for (int i = 0; i < 1000000 && phase.load(std::memory_order_acquire) < 1; ++i) {
        std::this_thread::yield();
    }
    CHECK(phase.load(std::memory_order_acquire) == 1);
    if (phase.load(std::memory_order_acquire) < 1) phase.store(2, std::memory_order_release);
    raced.SetPlaybackProgress(0.5f);
    const float seekProgress = raced.GetPlaybackProgress();
    CHECK(seekProgress > 0.0f);
    phase.store(2, std::memory_order_release);
    worker.join();
    raced.SetTransportEofBarrierForTest(nullptr, nullptr);
    CHECK(raced.GetTransportState() == AudioSystem::TransportState::Playing);
    CHECK(raced.GetPlaybackProgress() == seekProgress);

    AudioSystem plain;
    plain.SetPlaybackStartOverrideForTest(playbackStartHook, &start);
    plain.SetSourceForTest(AudioSystem::AudioSource::AudioFile);
    plain.LoadWavFile(path.c_str());
    plain.ProcessAudio(1.0f / 60.0f);
    const std::vector<float> mono = sineWindow();
    plain.PushFileSamplesForTest(mono.data(), mono.size(), 1);
    plain.ProcessAudio(1.0f / 60.0f);
    const float hotBass = plain.GetAudioBands()[0];
    CHECK(hotBass > 0.0f);
    plain.SeekToPcmFrame(60);
    plain.RunPlaybackCallbackForTest(output.data(), nullptr, 32);
    CHECK(plain.GetTransportState() == AudioSystem::TransportState::Stopped);
    CHECK(plain.GetPlaybackProgress() == 0.0f);
    plain.ProcessAudio(1.0f / 60.0f);
    CHECK(fftSilent(plain));
    CHECK(plain.GetAudioBands()[0] < hotBass);
    std::filesystem::remove_all(dir, ec);
}

void testLoadedMediaAndSwap() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "raymarchvibe-phase6-media";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const int frames = 32;
    std::vector<int16_t> pcmA(static_cast<size_t>(frames) * 2u, 1000);
    std::vector<int16_t> pcmC(static_cast<size_t>(frames), 4000);
    const std::string pathA = writePcm16Wav(dir / "song-a.wav", 8000, 2, frames, pcmA.data());
    const std::string pathB = (dir / "song-b.wav").string();
    const std::string pathC = writePcm16Wav(dir / "song-c.wav", 16000, 1, frames, pcmC.data());

    AudioSystem audio;
    audio.LoadWavFile(pathA.c_str());
    audio.SetAudioFilePath(pathB.c_str());
    const LoadedMediaView media = audio.GetLoadedMedia();
    CHECK(media.loaded);
    CHECK(media.path == pathA);
    CHECK(media.displayName == "song-a.wav");
    CHECK(media.sampleRate == 8000);
    CHECK(media.channels == 2);
    const NowPlayingText title = DescribeNowPlaying(media, audio.GetAudioFilePathBuffer());
    CHECK(title.title == "song-a.wav");
    CHECK(title.draftDiffers);
    CHECK(audio.BeginRecordPull());
    std::vector<float> pulled(2, 0.0f);
    CHECK(audio.ReadRecordPull(pulled.data(), 1, 8000, 2) == 1);
    CHECK(nearPcm16(pulled[0], 1000));
    audio.EndRecordPull();

    std::vector<float> decoded(4, 0.0f);
    CHECK(audio.ReadOfflineAudio(decoded.data(), 1, 8000, 2) == 1);
    CHECK(nearPcm16(decoded[0], 1000));

    const uint64_t generationA = audio.FileGeneration();
    const uint64_t visualA = audio.VisualGeneration();
    audio.LoadWavFile((dir / "missing-c.wav").string().c_str());
    CHECK(audio.IsAudioFileLoaded());
    CHECK(audio.FileGeneration() == generationA);
    audio.LoadWavFile(pathC.c_str());
    CHECK(audio.IsAudioFileLoaded());
    CHECK(audio.GetLastError().empty());
    CHECK(audio.FileGeneration() != generationA);
    CHECK(audio.VisualGeneration() != visualA);
    CHECK(audio.GetLoadedMedia().path == pathC);
    std::vector<float> decodedC(2, 0.0f);
    CHECK(audio.ReadOfflineAudio(decodedC.data(), 1, 16000, 1) == 1);
    CHECK(nearPcm16(decodedC[0], 4000));

    const uint64_t visualBeforeSource = audio.VisualGeneration();
    StartCtl start;
    start.succeed = true;
    audio.SetPlaybackStartOverrideForTest(playbackStartHook, &start);
    audio.SetCurrentAudioSource(AudioSystem::AudioSource::AudioFile);
    CHECK(audio.VisualGeneration() != visualBeforeSource);
    std::filesystem::remove_all(dir, ec);
}

void testCaptureSelectionUsesIndex() {
    AudioSystem audio;
    CaptureSeen seen;
    audio.InstallCaptureListForTest({"Mic", "Mic", "Line"}, {10, 20, 10});
    const auto& names = audio.GetCaptureDeviceGUINames();
    const auto& labels = audio.GetCaptureDeviceSelectableLabels();
    CHECK(names.size() == 3);
    CHECK(labels.size() == 3);
    CHECK(std::string(names[0]) == "Mic");
    CHECK(std::string(names[1]) == "Mic (2)");
    CHECK(std::string(names[2]) == "Line");
    CHECK(std::string(labels[0]) == "Mic##0");
    CHECK(std::string(labels[1]) == "Mic (2)##1");
    CHECK(std::string(labels[0]) != std::string(labels[1]));
    audio.SetCaptureOpenOverrideForTest(captureOpenHook, &seen);
    audio.SetSelectedCaptureDeviceIndex(1);
    CHECK(audio.InitializeAndStartSelectedCaptureDevice());
    CHECK(seen.calls == 1);
    CHECK(seen.index == 1);
    CHECK(seen.hash == 20);
    CHECK(CaptureDeviceIndexForRow(1, 3) == 1);
}

}  // namespace

void TestAudioPhase6() {
    testDownmixRules();
    testFreshnessRules();
    testTransportSequenceRules();
    testCaptureDeviceEntries();
    testNowPlayingText();
    testSpectrumHistoryReset();
    testFailedReplacementWitness();
    testStrideWitness();
    testStereoMonoRingMatchesOldLoop();
    testFftStaysHotAfterStopWitness();
    testRingIsolatedChannels();
    testMicStereoUsesFileDownmix();
    testBandsDecayAndResume();
    testPlayingHoldThenStale();
    testEqualizerLeavesPushedSamplesAlone();
    testDeviceStartGatesPlaying();
    testStaleEndOfFile();
    testLoadedMediaAndSwap();
    testCaptureSelectionUsesIndex();
}
