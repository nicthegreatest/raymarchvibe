#include "RecordingSession.h"

#include <cstring>
#include <limits>

const char RecordingSession::kOfflineMicrophoneRejected[] =
    "Offline rendering cannot record the microphone. Use a realtime microphone take, an offline audio file, or turn Record Audio off.";
const char RecordingSession::kAudioFileRequired[] =
    "Record Audio needs a loaded audio file. Load a file, or turn Record Audio off.";
const char RecordingSession::kNoUsableFormat[] =
    "Cannot start recording: the audio source has no usable rate or channel count.";
const char RecordingSession::kAlreadyRecording[] = "Already recording.";
const char RecordingSession::kDeviceFailed[] = "Could not start the microphone.";
const char RecordingSession::kFileOpenFailed[] = "Could not open the audio file for recording.";
const char RecordingSession::kEncoderFailed[] = "Could not start recording.";
const char RecordingSession::kSourceLocked[] =
    "The audio source stays on this take until you stop recording.";
const char RecordingSession::kFileLocked[] =
    "The audio file stays on this take until you stop recording.";
const char RecordingSession::kDeviceLocked[] =
    "The capture device stays on this take until you stop recording.";
const char RecordingSession::kRecordAudioLocked[] =
    "Record Audio stays on this take until you stop recording.";
const char RecordingSession::kOfflineLocked[] =
    "Offline rendering stays on this take until you stop recording.";

const char* RecordingSession::UnsupportedStartReason(SourceKind source, bool recordAudio, bool offline) {
    if (recordAudio && offline && source == SourceKind::Microphone)
        return kOfflineMicrophoneRejected;
    return nullptr;
}

RecordingSession::Decision RecordingSession::EvaluateStart(const Request& request) {
    if (const char* reason = UnsupportedStartReason(request.source, request.recordAudio, request.offline))
        return Decision{false, reason};
    if (request.recordAudio && request.source == SourceKind::AudioFile) {
        if (!request.fileLoaded)
            return Decision{false, kAudioFileRequired};
        if (request.sampleRate <= 0 || request.channels <= 0 || request.channels > kMaxChannels)
            return Decision{false, kNoUsableFormat};
    }
    if (request.recordAudio && request.source == SourceKind::Microphone && request.captureReady) {
        if (request.sampleRate <= 0 || request.channels <= 0 || request.channels > kMaxChannels)
            return Decision{false, kNoUsableFormat};
    }
    return Decision{true, ""};
}

RecordingSession::ProducerKind RecordingSession::ProducerFor(const Request& request) {
    if (!request.recordAudio)
        return ProducerKind::None;
    if (request.source == SourceKind::Microphone)
        return ProducerKind::MicrophoneCallback;
    if (request.offline)
        return ProducerKind::OfflineFile;
    return ProducerKind::RealtimeFilePull;
}

RecordingSession::PullSpan RecordingSession::FramesForTake(int sampleRate, int channels, int64_t& remainder) {
    PullSpan span;
    if (sampleRate <= 0 || channels <= 0 || channels > kMaxChannels)
        return span;
    if (remainder > std::numeric_limits<int64_t>::max() - static_cast<int64_t>(sampleRate))
        return span;
    const int64_t sum = remainder + static_cast<int64_t>(sampleRate);
    const int64_t frames64 = sum / 60;
    if (frames64 > static_cast<int64_t>(std::numeric_limits<int>::max()))
        return span;
    const size_t frames = static_cast<size_t>(frames64);
    const size_t channelCount = static_cast<size_t>(channels);
    if (frames > std::numeric_limits<size_t>::max() / channelCount)
        return span;
    remainder = sum % 60;
    span.ok = true;
    span.frames = static_cast<int>(frames64);
    span.sampleCount = frames * channelCount;
    return span;
}

bool RecordingSession::BlockAccepted(int sessionRate, int sessionChannels, bool accepting,
                                     int frameCount, int channels, int sampleRate,
                                     size_t sampleCount, size_t destinationFloats) {
    if (!accepting)
        return false;
    if (sessionRate <= 0 || sessionChannels <= 0 || sessionChannels > kMaxChannels)
        return false;
    if (frameCount <= 0 || channels <= 0 || sampleRate <= 0)
        return false;
    if (channels != sessionChannels || sampleRate != sessionRate)
        return false;
    if (channels > kMaxChannels)
        return false;
    const size_t channelCount = static_cast<size_t>(channels);
    const size_t frames = static_cast<size_t>(frameCount);
    if (frames > std::numeric_limits<size_t>::max() / channelCount)
        return false;
    const size_t extent = frames * channelCount;
    if (sampleCount != extent)
        return false;
    if (extent > destinationFloats)
        return false;
    return true;
}

RecordingSession::Decision RecordingSession::TryStart(const Request& incoming, StartHooks hooks, EffectCounts* counts) {
    EffectCounts discarded;
    EffectCounts& effects = counts != nullptr ? *counts : discarded;
    if (m_frozen.active)
        return Decision{false, kAlreadyRecording};

    const Decision preview = EvaluateStart(incoming);
    if (!preview.allowed)
        return preview;

    Request request = incoming;
    const bool micTake = request.recordAudio && request.source == SourceKind::Microphone;
    if (micTake && !request.captureReady) {
        ++effects.deviceStarts;
        if (hooks.prepareMicrophone == nullptr || !hooks.prepareMicrophone(hooks.context, &request)) {
            const char* reason = (hooks.failureReason != nullptr && *hooks.failureReason != nullptr && (*hooks.failureReason)[0] != '\0')
                ? *hooks.failureReason
                : kDeviceFailed;
            return Decision{false, reason};
        }
    }

    if (request.recordAudio) {
        if (request.sampleRate <= 0 || request.channels <= 0 || request.channels > kMaxChannels)
            return Decision{false, kNoUsableFormat};
    }

    const bool filePull = request.recordAudio && !request.offline && request.source == SourceKind::AudioFile;
    if (filePull) {
        ++effects.fileOpens;
        if (hooks.openFilePull == nullptr || !hooks.openFilePull(hooks.context, &request)) {
            const char* reason = (hooks.failureReason != nullptr && *hooks.failureReason != nullptr && (*hooks.failureReason)[0] != '\0')
                ? *hooks.failureReason
                : kFileOpenFailed;
            return Decision{false, reason};
        }
    }

    ++effects.encoderStarts;
    if (hooks.openEncoder == nullptr || !hooks.openEncoder(hooks.context, &request)) {
        if (filePull && hooks.abandonFilePull != nullptr)
            hooks.abandonFilePull(hooks.context);
        const char* reason = (hooks.failureReason != nullptr && *hooks.failureReason != nullptr && (*hooks.failureReason)[0] != '\0')
            ? *hooks.failureReason
            : kEncoderFailed;
        return Decision{false, reason};
    }

    ++m_generation;
    m_frozen.active = true;
    m_frozen.generation = m_generation;
    m_frozen.source = request.source;
    m_frozen.fileGeneration = request.fileGeneration;
    m_frozen.deviceGeneration = request.deviceGeneration;
    m_frozen.sampleRate = request.recordAudio ? request.sampleRate : 0;
    m_frozen.channels = request.recordAudio ? request.channels : 0;
    m_frozen.offline = request.offline;
    m_frozen.recordAudio = request.recordAudio;
    m_frozen.producer = ProducerFor(request);
    m_frozen.outputPath = request.outputPath;
    m_frozen.replaceApproved = request.replaceApproved;
    m_frozen.approvedPath = request.approvedPath;
    m_frozen.fps = request.fps > 0 ? request.fps : 60;

    // Offline file rendering parks the playback transport. A microphone take never does.
    if (request.offline && request.source == SourceKind::AudioFile) {
        ++effects.transportChanges;
        if (hooks.pauseAndSeek != nullptr)
            hooks.pauseAndSeek(hooks.context);
        m_transport.paused = true;
        m_transport.seeked = true;
    }
    return Decision{true, ""};
}

void RecordingSession::Stop() {
    m_frozen.active = false;
}

RecordingSession::Decision RecordingSession::EvaluateChange(ChangeKind change) const {
    if (!m_frozen.active)
        return Decision{true, ""};
    switch (change) {
    case ChangeKind::Source:
        return Decision{false, kSourceLocked};
    case ChangeKind::File:
        return Decision{false, kFileLocked};
    case ChangeKind::Device:
        return Decision{false, kDeviceLocked};
    case ChangeKind::RecordAudio:
        return Decision{false, kRecordAudioLocked};
    case ChangeKind::OfflineMode:
        return Decision{false, kOfflineLocked};
    }
    return Decision{false, kAlreadyRecording};
}

bool RecordingSession::CopyBlock(const float* src, int frameCount, int channels, int sampleRate,
                                 size_t sampleCount, float* dst, size_t destinationFloats) const {
    if (!BlockAccepted(m_frozen.sampleRate, m_frozen.channels, m_frozen.active && m_frozen.recordAudio,
                       frameCount, channels, sampleRate, sampleCount, destinationFloats))
        return false;
    if (src == nullptr || dst == nullptr)
        return false;
    std::memcpy(dst, src, sampleCount * sizeof(float));
    return true;
}
