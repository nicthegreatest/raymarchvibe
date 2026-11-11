#include "check.h"

#include "AudioSystem.h"
#include "RecordingSession.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

struct HookLog {
    std::string order;
    const char* reason = nullptr;
};

bool hookDevice(void* context, RecordingSession::Request* request) {
    auto* log = static_cast<HookLog*>(context);
    log->order += "device ";
    request->sampleRate = 48000;
    request->channels = 1;
    request->captureReady = true;
    request->deviceGeneration = 4;
    return true;
}

bool hookFile(void* context, RecordingSession::Request*) {
    auto* log = static_cast<HookLog*>(context);
    log->order += "file ";
    return true;
}

bool hookFileFails(void* context, RecordingSession::Request*) {
    auto* log = static_cast<HookLog*>(context);
    log->order += "file ";
    log->reason = RecordingSession::kFileOpenFailed;
    return false;
}

bool hookEncoder(void* context, const RecordingSession::Request*) {
    auto* log = static_cast<HookLog*>(context);
    log->order += "encoder ";
    return true;
}

bool hookEncoderFails(void* context, const RecordingSession::Request*) {
    auto* log = static_cast<HookLog*>(context);
    log->order += "encoder ";
    log->reason = RecordingSession::kEncoderFailed;
    return false;
}

void hookTransport(void* context) {
    auto* log = static_cast<HookLog*>(context);
    log->order += "transport ";
}

void hookAbandon(void* context) {
    auto* log = static_cast<HookLog*>(context);
    log->order += "abandon ";
}

bool hookEncoderOnly(void*, const RecordingSession::Request*) {
    return true;
}

RecordingSession::StartHooks hooksFor(HookLog& log) {
    RecordingSession::StartHooks hooks;
    hooks.context = &log;
    hooks.failureReason = &log.reason;
    hooks.prepareMicrophone = hookDevice;
    hooks.openFilePull = hookFile;
    hooks.openEncoder = hookEncoder;
    hooks.pauseAndSeek = hookTransport;
    hooks.abandonFilePull = hookAbandon;
    return hooks;
}

RecordingSession::Request fileRequest(int rate, int channels, bool offline) {
    RecordingSession::Request request;
    request.source = RecordingSession::SourceKind::AudioFile;
    request.recordAudio = true;
    request.offline = offline;
    request.fileLoaded = true;
    request.sampleRate = rate;
    request.channels = channels;
    request.fileGeneration = 11;
    request.deviceGeneration = 3;
    return request;
}

bool sameFrozen(const RecordingSession::Frozen& a, const RecordingSession::Frozen& b) {
    return a.active == b.active
        && a.generation == b.generation
        && a.source == b.source
        && a.fileGeneration == b.fileGeneration
        && a.deviceGeneration == b.deviceGeneration
        && a.sampleRate == b.sampleRate
        && a.channels == b.channels
        && a.offline == b.offline
        && a.recordAudio == b.recordAudio
        && a.producer == b.producer;
}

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

struct WavFile {
    std::string path;
    int sampleRate = 0;
    int channels = 0;
    int frames = 0;
};

// 16-bit PCM. Left samples are 16384, and a second channel is -8192.
WavFile writeWav(const std::filesystem::path& path, int sampleRate, int channels, int frames) {
    WavFile info;
    info.path = path.string();
    info.sampleRate = sampleRate;
    info.channels = channels;
    info.frames = frames;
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
    for (int frame = 0; frame < frames; ++frame) {
        for (int channel = 0; channel < channels; ++channel) {
            const int16_t sample = (channel == 0) ? static_cast<int16_t>(16384) : static_cast<int16_t>(-8192);
            writeLe16(out, static_cast<unsigned>(static_cast<uint16_t>(sample)));
        }
    }
    CHECK(out.good());
    return info;
}

float pcmFloat(int16_t sample) {
    return static_cast<float>(sample) / 32768.0f;
}

bool nearPcm(float value, int16_t sample) {
    return std::fabs(value - pcmFloat(sample)) < (2.0f / 32768.0f);
}

void testOfflineMicrophoneRejected() {
    RecordingSession session;
    RecordingSession::TransportState transport;
    transport.paused = false;
    transport.seeked = false;
    transport.seekProgress = 0.35f;
    session.SetTransportState(transport);

    RecordingSession::Request request;
    request.source = RecordingSession::SourceKind::Microphone;
    request.recordAudio = true;
    request.offline = true;
    request.captureReady = true;
    request.sampleRate = 48000;
    request.channels = 1;
    request.deviceGeneration = 2;

    const RecordingSession::Decision preview = RecordingSession::EvaluateStart(request);
    CHECK(!preview.allowed);
    CHECK(preview.reason == RecordingSession::kOfflineMicrophoneRejected);

    HookLog log;
    RecordingSession::EffectCounts effects;
    const RecordingSession::Decision started = session.TryStart(request, hooksFor(log), &effects);
    CHECK(!started.allowed);
    CHECK(started.reason == RecordingSession::kOfflineMicrophoneRejected);
    CHECK(!session.active());
    CHECK(session.generation() == 0);
    CHECK(log.order.empty());
    CHECK(effects.deviceStarts == 0);
    CHECK(effects.fileOpens == 0);
    CHECK(effects.encoderStarts == 0);
    CHECK(effects.transportChanges == 0);
    CHECK(session.transportState().paused == false);
    CHECK(session.transportState().seeked == false);
    CHECK(session.transportState().seekProgress == 0.35f);
}

void testLegalPolicies() {
    RecordingSession::Request mic;
    mic.source = RecordingSession::SourceKind::Microphone;
    mic.recordAudio = true;
    mic.offline = false;
    mic.captureReady = false;
    CHECK(RecordingSession::EvaluateStart(mic).allowed);

    mic.captureReady = true;
    mic.sampleRate = 48000;
    mic.channels = 1;
    CHECK(RecordingSession::EvaluateStart(mic).allowed);

    RecordingSession::Request file = fileRequest(8000, 2, false);
    CHECK(RecordingSession::EvaluateStart(file).allowed);
    file.offline = true;
    CHECK(RecordingSession::EvaluateStart(file).allowed);

    RecordingSession::Request silent;
    silent.source = RecordingSession::SourceKind::Microphone;
    silent.recordAudio = false;
    silent.offline = true;
    CHECK(RecordingSession::EvaluateStart(silent).allowed);
    silent.source = RecordingSession::SourceKind::AudioFile;
    silent.fileLoaded = true;
    CHECK(RecordingSession::EvaluateStart(silent).allowed);

    RecordingSession::Request missing = fileRequest(8000, 2, true);
    missing.fileLoaded = false;
    const RecordingSession::Decision noFile = RecordingSession::EvaluateStart(missing);
    CHECK(!noFile.allowed);
    CHECK(noFile.reason == RecordingSession::kAudioFileRequired);

    RecordingSession::Request badRate = fileRequest(0, 2, false);
    const RecordingSession::Decision noRate = RecordingSession::EvaluateStart(badRate);
    CHECK(!noRate.allowed);
    CHECK(noRate.reason == RecordingSession::kNoUsableFormat);
}

void testFreezeAndChanges() {
    HookLog log;
    RecordingSession session;
    RecordingSession::EffectCounts effects;
    RecordingSession::Request request = fileRequest(8000, 2, true);
    const RecordingSession::Decision started = session.TryStart(request, hooksFor(log), &effects);
    CHECK(started.allowed);
    CHECK(session.active());
    CHECK(session.generation() == 1);
    CHECK(log.order == "encoder transport ");
    CHECK(effects.deviceStarts == 0);
    CHECK(effects.fileOpens == 0);
    CHECK(effects.encoderStarts == 1);
    CHECK(effects.transportChanges == 1);
    CHECK(session.transportState().paused);
    CHECK(session.transportState().seeked);

    const RecordingSession::Frozen frozen = session.frozen();
    CHECK(frozen.source == RecordingSession::SourceKind::AudioFile);
    CHECK(frozen.fileGeneration == 11);
    CHECK(frozen.deviceGeneration == 3);
    CHECK(frozen.sampleRate == 8000);
    CHECK(frozen.channels == 2);
    CHECK(frozen.offline);
    CHECK(frozen.recordAudio);
    CHECK(frozen.producer == RecordingSession::ProducerKind::OfflineFile);
    CHECK(frozen.generation == 1);

    const RecordingSession::ChangeKind kinds[] = {
        RecordingSession::ChangeKind::Source,
        RecordingSession::ChangeKind::File,
        RecordingSession::ChangeKind::Device,
        RecordingSession::ChangeKind::RecordAudio,
        RecordingSession::ChangeKind::OfflineMode
    };
    const char* reasons[] = {
        RecordingSession::kSourceLocked,
        RecordingSession::kFileLocked,
        RecordingSession::kDeviceLocked,
        RecordingSession::kRecordAudioLocked,
        RecordingSession::kOfflineLocked
    };
    for (int i = 0; i < 5; ++i) {
        const RecordingSession::Decision change = session.EvaluateChange(kinds[i]);
        CHECK(!change.allowed);
        CHECK(change.reason == reasons[i]);
        CHECK(sameFrozen(session.frozen(), frozen));
    }

    RecordingSession::NextTake next;
    next.filename = "later.mp4";
    next.quality = 3;
    next.bitrate = 2;
    session.SetNextTake(next);
    CHECK(session.nextTake().filename == "later.mp4");
    CHECK(session.nextTake().quality == 3);
    CHECK(session.nextTake().bitrate == 2);
    CHECK(sameFrozen(session.frozen(), frozen));
    CHECK(session.generation() == 1);

    HookLog again;
    RecordingSession::EffectCounts againEffects;
    const RecordingSession::Decision second = session.TryStart(fileRequest(48000, 1, false), hooksFor(again), &againEffects);
    CHECK(!second.allowed);
    CHECK(second.reason == RecordingSession::kAlreadyRecording);
    CHECK(again.order.empty());
    CHECK(againEffects.deviceStarts == 0);
    CHECK(againEffects.encoderStarts == 0);
    CHECK(sameFrozen(session.frozen(), frozen));

    session.Stop();
    CHECK(!session.active());
    CHECK(session.generation() == 1);
    CHECK(session.EvaluateChange(RecordingSession::ChangeKind::Source).allowed);
    CHECK(session.EvaluateChange(RecordingSession::ChangeKind::File).allowed);

    HookLog restart;
    RecordingSession::Request mono = fileRequest(48000, 1, false);
    mono.fileGeneration = 12;
    const RecordingSession::Decision restarted = session.TryStart(mono, hooksFor(restart), nullptr);
    CHECK(restarted.allowed);
    CHECK(session.active());
    CHECK(session.generation() == 2);
    CHECK(session.frozen().sampleRate == 48000);
    CHECK(session.frozen().channels == 1);
    CHECK(session.frozen().fileGeneration == 12);
    CHECK(!session.frozen().offline);
    CHECK(session.frozen().producer == RecordingSession::ProducerKind::RealtimeFilePull);
    CHECK(restart.order == "file encoder ");
    CHECK(session.nextTake().filename == "later.mp4");
}

void testProducerHooks() {
    HookLog micLog;
    RecordingSession mic;
    RecordingSession::EffectCounts micEffects;
    RecordingSession::Request micRequest;
    micRequest.source = RecordingSession::SourceKind::Microphone;
    micRequest.recordAudio = true;
    micRequest.offline = false;
    micRequest.captureReady = false;
    micRequest.deviceGeneration = 1;
    const RecordingSession::Decision micStarted = mic.TryStart(micRequest, hooksFor(micLog), &micEffects);
    CHECK(micStarted.allowed);
    CHECK(micLog.order == "device encoder ");
    CHECK(micEffects.deviceStarts == 1);
    CHECK(micEffects.fileOpens == 0);
    CHECK(micEffects.transportChanges == 0);
    CHECK(!mic.transportState().paused);
    CHECK(!mic.transportState().seeked);
    CHECK(mic.frozen().producer == RecordingSession::ProducerKind::MicrophoneCallback);
    CHECK(mic.frozen().sampleRate == 48000);
    CHECK(mic.frozen().channels == 1);
    CHECK(mic.frozen().deviceGeneration == 4);

    HookLog missing;
    RecordingSession::StartHooks missingHooks = hooksFor(missing);
    missingHooks.openFilePull = hookFileFails;
    RecordingSession noFile;
    RecordingSession::EffectCounts missingEffects;
    const RecordingSession::Decision missingStart = noFile.TryStart(fileRequest(44100, 2, false), missingHooks, &missingEffects);
    CHECK(!missingStart.allowed);
    CHECK(missingStart.reason == RecordingSession::kFileOpenFailed);
    CHECK(!noFile.active());
    CHECK(noFile.generation() == 0);
    CHECK(missing.order == "file ");
    CHECK(missingEffects.fileOpens == 1);
    CHECK(missingEffects.encoderStarts == 0);
    CHECK(missingEffects.transportChanges == 0);

    HookLog encoder;
    RecordingSession::StartHooks encoderHooks = hooksFor(encoder);
    encoderHooks.openEncoder = hookEncoderFails;
    RecordingSession encoderFail;
    RecordingSession::EffectCounts encoderEffects;
    const RecordingSession::Decision encoderStart = encoderFail.TryStart(fileRequest(44100, 2, false), encoderHooks, &encoderEffects);
    CHECK(!encoderStart.allowed);
    CHECK(!encoderFail.active());
    CHECK(encoderFail.generation() == 0);
    CHECK(encoder.order == "file encoder abandon ");
    CHECK(encoderEffects.fileOpens == 1);
    CHECK(encoderEffects.encoderStarts == 1);
    CHECK(encoderEffects.transportChanges == 0);

    HookLog silentLog;
    RecordingSession silent;
    RecordingSession::Request silentRequest;
    silentRequest.source = RecordingSession::SourceKind::Microphone;
    silentRequest.recordAudio = false;
    silentRequest.offline = true;
    RecordingSession::EffectCounts silentEffects;
    CHECK(silent.TryStart(silentRequest, hooksFor(silentLog), &silentEffects).allowed);
    CHECK(silent.frozen().producer == RecordingSession::ProducerKind::None);
    CHECK(silent.frozen().recordAudio == false);
    CHECK(silent.frozen().sampleRate == 0);
    CHECK(silentEffects.deviceStarts == 0);
    CHECK(silentEffects.transportChanges == 0);
    CHECK(silentLog.order == "encoder ");
}

void testPullSpanMatchesRate() {
    int64_t remainder = 0;
    int totalFrames = 0;
    size_t totalSamples = 0;
    for (int step = 0; step < 60; ++step) {
        const RecordingSession::PullSpan span = RecordingSession::FramesForTake(8000, 2, remainder);
        CHECK(span.ok);
        CHECK(span.sampleCount == static_cast<size_t>(span.frames) * 2u);
        totalFrames += span.frames;
        totalSamples += span.sampleCount;
    }
    CHECK(totalFrames == 8000);
    CHECK(totalSamples == static_cast<size_t>(totalFrames) * 2u);
    CHECK(remainder == 0);

    int64_t other = 0;
    int monoFrames = 0;
    for (int step = 0; step < 60; ++step) {
        const RecordingSession::PullSpan span = RecordingSession::FramesForTake(48000, 1, other);
        CHECK(span.ok);
        CHECK(span.sampleCount == static_cast<size_t>(span.frames));
        monoFrames += span.frames;
    }
    CHECK(monoFrames == 48000);
    CHECK(monoFrames != totalFrames);
    CHECK(other == 0);

    int64_t untouched = 9;
    const RecordingSession::PullSpan rejected = RecordingSession::FramesForTake(0, 2, untouched);
    CHECK(!rejected.ok);
    CHECK(untouched == 9);
}

void testBlockExtent() {
    RecordingSession stereo;
    RecordingSession::StartHooks hooks;
    hooks.openEncoder = hookEncoderOnly;
    CHECK(stereo.TryStart(fileRequest(8000, 2, true), hooks, nullptr).allowed);

    const int frames = 8;
    float* monoSrc = new float[static_cast<size_t>(frames)];
    float* stereoDst = new float[static_cast<size_t>(frames) * 2u];
    for (int i = 0; i < frames; ++i)
        monoSrc[i] = 0.25f;
    for (int i = 0; i < frames * 2; ++i)
        stereoDst[i] = 7.0f;
    const bool monoIntoStereo = stereo.CopyBlock(
        monoSrc, frames, 1, 48000, static_cast<size_t>(frames), stereoDst, static_cast<size_t>(frames) * 2u);
    CHECK(!monoIntoStereo);
    for (int i = 0; i < frames * 2; ++i)
        CHECK(stereoDst[i] == 7.0f);

    float* shortSrc = new float[4];
    float* shortDst = new float[4];
    for (int i = 0; i < 4; ++i) {
        shortSrc[i] = 1.0f;
        shortDst[i] = 3.0f;
    }
    const bool overflow = stereo.CopyBlock(shortSrc, frames, 2, 8000, static_cast<size_t>(frames) * 2u, shortDst, 4u);
    CHECK(!overflow);
    for (int i = 0; i < 4; ++i)
        CHECK(shortDst[i] == 3.0f);

    const bool badExtent = stereo.CopyBlock(shortSrc, 4, 2, 8000, 4u, shortDst, 4u);
    CHECK(!badExtent);
    for (int i = 0; i < 4; ++i)
        CHECK(shortDst[i] == 3.0f);

    float* goodSrc = new float[static_cast<size_t>(frames) * 2u];
    float* goodDst = new float[static_cast<size_t>(frames) * 2u + 4u];
    for (size_t i = 0; i < static_cast<size_t>(frames) * 2u; ++i)
        goodSrc[i] = 0.5f;
    for (size_t i = 0; i < static_cast<size_t>(frames) * 2u + 4u; ++i)
        goodDst[i] = 9.0f;
    const size_t goodCount = static_cast<size_t>(frames) * 2u;
    CHECK(stereo.CopyBlock(goodSrc, frames, 2, 8000, goodCount, goodDst, goodCount));
    for (size_t i = 0; i < goodCount; ++i)
        CHECK(goodDst[i] == 0.5f);
    for (size_t i = goodCount; i < goodCount + 4u; ++i)
        CHECK(goodDst[i] == 9.0f);
    CHECK(!stereo.CopyBlock(nullptr, frames, 2, 8000, goodCount, goodDst, goodCount));

    stereo.Stop();
    CHECK(!stereo.CopyBlock(goodSrc, frames, 2, 8000, goodCount, goodDst, goodCount));

    RecordingSession mono;
    // Offline, so the encoder hook is the only side effect. The block below is still the wrong shape.
    CHECK(mono.TryStart(fileRequest(48000, 1, true), hooks, nullptr).allowed);
    float* stereoSrc = new float[static_cast<size_t>(frames) * 2u];
    float* monoDst = new float[static_cast<size_t>(frames)];
    for (int i = 0; i < frames * 2; ++i)
        stereoSrc[i] = 0.125f;
    for (int i = 0; i < frames; ++i)
        monoDst[i] = 4.0f;
    const bool stereoIntoMono = mono.CopyBlock(
        stereoSrc, frames, 2, 8000, static_cast<size_t>(frames) * 2u, monoDst, static_cast<size_t>(frames));
    CHECK(!stereoIntoMono);
    for (int i = 0; i < frames; ++i)
        CHECK(monoDst[i] == 4.0f);

    delete[] monoSrc;
    delete[] stereoDst;
    delete[] shortSrc;
    delete[] shortDst;
    delete[] goodSrc;
    delete[] goodDst;
    delete[] stereoSrc;
    delete[] monoDst;
}

void testAudioSystemFrozenDecoder() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "raymarchvibe-phase2-recording";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    CHECK(std::filesystem::is_directory(dir));

    const int stereoFrames = 64;
    const int monoFrames = 32;
    const WavFile stereo = writeWav(dir / "stereo8.wav", 8000, 2, stereoFrames);
    const WavFile mono = writeWav(dir / "mono48.wav", 48000, 1, monoFrames);
    CHECK(stereo.frames == stereoFrames);
    CHECK(mono.frames == monoFrames);

    RecordingSession session;
    AudioSystem audio;
    audio.SetRecordingSession(&session);
    const bool contextOk = audio.Initialize();
    // Load while the selector is still the microphone so a missing playback device
    // cannot start. The file decoder is what the take freezes.
    audio.LoadWavFile(stereo.path.c_str());
    CHECK(audio.IsAudioFileLoaded());
    int fileRate = 0;
    int fileChannels = 0;
    CHECK(audio.ReadLoadedFileFormat(fileRate, fileChannels));
    CHECK(fileRate == stereo.sampleRate);
    CHECK(fileChannels == stereo.channels);
    const uint64_t fileGeneration = audio.FileGeneration();
    CHECK(fileGeneration != 0);
    if (contextOk) {
        audio.SetCurrentAudioSource(AudioSystem::AudioSource::AudioFile);
        audio.Pause();
        audio.SetPlaybackProgress(0.0f);
        CHECK(audio.GetCurrentAudioSource() == AudioSystem::AudioSource::AudioFile);
        CHECK(static_cast<int>(audio.GetCurrentInputSampleRate()) == stereo.sampleRate);
        CHECK(static_cast<int>(audio.GetCurrentInputChannels()) == stereo.channels);
    }
    // Pause leaves the playback device running. Stop it before the measured reads so its
    // callback cannot advance the decoder. This is before the take, so it is allowed.
    audio.Stop();
    const float progress = audio.GetPlaybackProgress();
    const auto transport = audio.GetTransportState();
    const auto source = audio.GetCurrentAudioSource();
    const uint64_t deviceGeneration = audio.DeviceGeneration();
    const int deviceIndex = audio.GetSelectedCaptureDeviceIndex();

    RecordingSession::Request request = fileRequest(fileRate, fileChannels, true);
    request.fileGeneration = fileGeneration;
    request.deviceGeneration = deviceGeneration;
    HookLog log;
    RecordingSession::StartHooks hooks = hooksFor(log);
    hooks.pauseAndSeek = nullptr;
    CHECK(session.TryStart(request, hooks, nullptr).allowed);
    CHECK(session.frozen().sampleRate == stereo.sampleRate);
    CHECK(session.frozen().channels == stereo.channels);
    CHECK(session.frozen().fileGeneration == fileGeneration);

    audio.ClearLastError();
    audio.LoadWavFile(mono.path.c_str());
    CHECK(audio.GetLastError().find(RecordingSession::kFileLocked) != std::string::npos);
    int afterRate = 0;
    int afterChannels = 0;
    CHECK(audio.ReadLoadedFileFormat(afterRate, afterChannels));
    CHECK(afterRate == stereo.sampleRate);
    CHECK(afterChannels == stereo.channels);
    CHECK(audio.FileGeneration() == fileGeneration);
    CHECK(audio.IsAudioFileLoaded());

    audio.LoadWavFile((dir / "missing.wav").string().c_str());
    CHECK(audio.IsAudioFileLoaded());
    CHECK(audio.FileGeneration() == fileGeneration);

    audio.SetCurrentAudioSource(AudioSystem::AudioSource::Microphone);
    CHECK(audio.GetCurrentAudioSource() == source);
    audio.SetSelectedCaptureDeviceIndex(deviceIndex == 0 ? 1 : 0);
    CHECK(audio.GetSelectedCaptureDeviceIndex() == deviceIndex);
    CHECK(audio.DeviceGeneration() == deviceGeneration);
    CHECK(audio.InitializeAndStartSelectedCaptureDevice() == false);
    CHECK(audio.DeviceGeneration() == deviceGeneration);
    CHECK(audio.GetTransportState() == transport);
    CHECK(audio.GetPlaybackProgress() == progress);

    const int readFrames = stereo.frames / 2;
    const size_t readSamples = static_cast<size_t>(readFrames) * static_cast<size_t>(stereo.channels);
    std::vector<float> block(readSamples + 4u, 42.0f);
    const ma_uint64 got = audio.ReadOfflineAudio(
        block.data(), static_cast<ma_uint32>(readFrames),
        static_cast<ma_uint32>(stereo.sampleRate), static_cast<ma_uint32>(stereo.channels));
    CHECK(got == static_cast<ma_uint64>(readFrames));
    CHECK(nearPcm(block[0], 16384));
    CHECK(nearPcm(block[1], -8192));
    for (size_t i = readSamples; i < block.size(); ++i)
        CHECK(block[i] == 42.0f);

    float* small = new float[static_cast<size_t>(readFrames)];
    for (int i = 0; i < readFrames; ++i)
        small[i] = 42.0f;
    const ma_uint64 mismatch = audio.ReadOfflineAudio(
        small, static_cast<ma_uint32>(readFrames), 48000u, 1u);
    CHECK(mismatch == 0);
    for (int i = 0; i < readFrames; ++i)
        CHECK(small[i] == 42.0f);
    delete[] small;

    const int paddedFrames = stereo.frames + 16;
    const size_t paddedSamples = static_cast<size_t>(paddedFrames) * static_cast<size_t>(stereo.channels);
    std::vector<float> padded(paddedSamples + 4u, 42.0f);
    const ma_uint64 paddedGot = audio.ReadOfflineAudio(
        padded.data(), static_cast<ma_uint32>(paddedFrames),
        static_cast<ma_uint32>(stereo.sampleRate), static_cast<ma_uint32>(stereo.channels));
    CHECK(paddedGot == static_cast<ma_uint64>(paddedFrames));
    const size_t silenceAt = static_cast<size_t>(stereo.frames - readFrames) * static_cast<size_t>(stereo.channels);
    CHECK(silenceAt < paddedSamples);
    for (size_t i = silenceAt; i < paddedSamples; ++i)
        CHECK(padded[i] == 0.0f);
    for (size_t i = paddedSamples; i < padded.size(); ++i)
        CHECK(padded[i] == 42.0f);

    session.Stop();
    CHECK(session.EvaluateChange(RecordingSession::ChangeKind::File).allowed);

    RecordingSession::Request micRequest;
    micRequest.source = RecordingSession::SourceKind::Microphone;
    micRequest.recordAudio = true;
    micRequest.offline = false;
    micRequest.captureReady = true;
    micRequest.sampleRate = 48000;
    micRequest.channels = 1;
    HookLog micLog;
    CHECK(session.TryStart(micRequest, hooksFor(micLog), nullptr).allowed);
    CHECK(session.frozen().producer == RecordingSession::ProducerKind::MicrophoneCallback);
    const auto transportBeforeStop = audio.GetTransportState();
    const float progressBeforeStop = audio.GetPlaybackProgress();
    audio.ClearLastError();
    audio.Stop();
    CHECK(audio.GetLastError().find(RecordingSession::kDeviceLocked) != std::string::npos);
    CHECK(audio.GetTransportState() == transportBeforeStop);
    CHECK(audio.GetPlaybackProgress() == progressBeforeStop);
    CHECK(audio.IsAudioFileLoaded());
    session.Stop();
    const uint64_t generationBeforeFail = audio.FileGeneration();
    audio.ClearLastError();
    audio.LoadWavFile((dir / "missing.wav").string().c_str());
    // After Stop the load is no longer refused. Since Phase 6 a failed replacement keeps
    // the track that was already loaded and reports why the new one could not load.
    CHECK(audio.GetLastError().find(RecordingSession::kFileLocked) == std::string::npos);
    CHECK(audio.GetLastError().find("Could not load") != std::string::npos);
    CHECK(audio.IsAudioFileLoaded());
    CHECK(audio.FileGeneration() == generationBeforeFail);

    RecordingSession::Request needsFile = fileRequest(48000, 1, true);
    needsFile.fileLoaded = false;
    CHECK(!RecordingSession::EvaluateStart(needsFile).allowed);

    if (contextOk)
        audio.SetCurrentAudioSource(AudioSystem::AudioSource::AudioFile);
    audio.LoadWavFile(mono.path.c_str());
    CHECK(audio.IsAudioFileLoaded());
    int monoRate = 0;
    int monoChannels = 0;
    CHECK(audio.ReadLoadedFileFormat(monoRate, monoChannels));
    CHECK(monoRate == mono.sampleRate);
    CHECK(monoChannels == mono.channels);
    CHECK(audio.FileGeneration() != fileGeneration);
    if (contextOk)
        audio.Pause();

    RecordingSession::Request monoRequest = fileRequest(monoRate, monoChannels, true);
    monoRequest.fileGeneration = audio.FileGeneration();
    HookLog monoLog;
    CHECK(session.TryStart(monoRequest, hooksFor(monoLog), nullptr).allowed);
    // The stereo file take was generation 1 and the microphone witness was generation 2.
    CHECK(session.generation() == 3);
    CHECK(session.frozen().sampleRate == mono.sampleRate);
    CHECK(session.frozen().channels == mono.channels);
    CHECK(session.frozen().producer == RecordingSession::ProducerKind::OfflineFile);

    const size_t monoSamples = static_cast<size_t>(mono.frames);
    std::vector<float> monoBlock(monoSamples + 4u, 42.0f);
    const ma_uint64 monoGot = audio.ReadOfflineAudio(
        monoBlock.data(), static_cast<ma_uint32>(mono.frames),
        static_cast<ma_uint32>(mono.sampleRate), static_cast<ma_uint32>(mono.channels));
    CHECK(monoGot == static_cast<ma_uint64>(mono.frames));
    CHECK(nearPcm(monoBlock[0], 16384));
    for (size_t i = monoSamples; i < monoBlock.size(); ++i)
        CHECK(monoBlock[i] == 42.0f);

    const size_t copied = static_cast<size_t>(mono.frames);
    float* copyDst = new float[copied + 2u];
    for (size_t i = 0; i < copied + 2u; ++i)
        copyDst[i] = 5.0f;
    CHECK(session.CopyBlock(monoBlock.data(), mono.frames, mono.channels, mono.sampleRate, copied, copyDst, copied));
    CHECK(nearPcm(copyDst[0], 16384));
    CHECK(copyDst[copied] == 5.0f);
    CHECK(copyDst[copied + 1u] == 5.0f);
    CHECK(!session.CopyBlock(monoBlock.data(), mono.frames, stereo.channels, stereo.sampleRate,
                             static_cast<size_t>(mono.frames) * static_cast<size_t>(stereo.channels),
                             copyDst, copied));
    CHECK(copyDst[copied] == 5.0f);
    delete[] copyDst;

    session.Stop();
    HookLog third;
    CHECK(session.TryStart(monoRequest, hooksFor(third), nullptr).allowed);
    CHECK(session.generation() == 4);
    CHECK(session.frozen().sampleRate == mono.sampleRate);
    CHECK(session.frozen().channels == mono.channels);
    session.Stop();

    std::filesystem::remove_all(dir, ec);
}

}  // namespace

void TestRecordingSession() {
    testOfflineMicrophoneRejected();
    testLegalPolicies();
    testFreezeAndChanges();
    testProducerHooks();
    testPullSpanMatchesRate();
    testBlockExtent();
    testAudioSystemFrozenDecoder();
}
