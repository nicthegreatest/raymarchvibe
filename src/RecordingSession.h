#ifndef RAYMARCHVIBE_RECORDING_SESSION_H
#define RAYMARCHVIBE_RECORDING_SESSION_H

#include <cstddef>
#include <cstdint>
#include <string>

// Recording take policy. No GLFW, OpenGL, or FFmpeg: the start, freeze, and block
// checks are pure state so a headless test can run them. The app calls the same
// functions before it opens a device, a decoder, an encoder, or a file.
class RecordingSession {
public:
    static constexpr int kMaxChannels = 8;

    // Stable sentences. One definition, so UI, logs, and tests share the pointer.
    static const char kOfflineMicrophoneRejected[];
    static const char kAudioFileRequired[];
    static const char kNoUsableFormat[];
    static const char kAlreadyRecording[];
    static const char kDeviceFailed[];
    static const char kFileOpenFailed[];
    static const char kEncoderFailed[];

    static const char kSourceLocked[];
    static const char kFileLocked[];
    static const char kDeviceLocked[];
    static const char kRecordAudioLocked[];
    static const char kOfflineLocked[];

    enum class SourceKind {
        Microphone,
        AudioFile
    };

    // Exactly one of these feeds the take. None means Record Audio is off.
    enum class ProducerKind {
        None,
        MicrophoneCallback,
        RealtimeFilePull,
        OfflineFile
    };

    // Live-session mutations. Filename, quality, and bitrate are not in this list:
    // they describe the next take and must not change the one that is rolling.
    enum class ChangeKind {
        Source,
        File,
        Device,
        RecordAudio,
        OfflineMode
    };

    struct Request {
        SourceKind source = SourceKind::Microphone;
        bool recordAudio = false;
        bool offline = false;
        bool fileLoaded = false;
        bool captureReady = false;
        int sampleRate = 0;
        int channels = 0;
        uint64_t fileGeneration = 0;
        uint64_t deviceGeneration = 0;
        // Captured when the take is asked for. The live filename box can change afterwards.
        std::string outputPath;
        bool replaceApproved = false;
        std::string approvedPath;
        int fps = 60;
    };

    struct Decision {
        bool allowed = false;
        // Literal, or a hook string that stays alive until the caller has copied it.
        const char* reason = "";
    };

    struct Frozen {
        bool active = false;
        uint64_t generation = 0;
        SourceKind source = SourceKind::Microphone;
        uint64_t fileGeneration = 0;
        uint64_t deviceGeneration = 0;
        int sampleRate = 0;
        int channels = 0;
        bool offline = false;
        bool recordAudio = false;
        ProducerKind producer = ProducerKind::None;
        std::string outputPath;
        bool replaceApproved = false;
        std::string approvedPath;
        int fps = 60;
    };

    struct TransportState {
        bool paused = false;
        bool seeked = false;
        float seekProgress = 0.f;
    };

    struct NextTake {
        std::string filename;
        int quality = 0;
        int bitrate = 0;
    };

    struct EffectCounts {
        int deviceStarts = 0;
        int fileOpens = 0;
        int encoderStarts = 0;
        int transportChanges = 0;
    };

    // Hooks run only after the request is legal. A false return aborts before the
    // session freezes. failureReason is optional and outlives TryStart.
    struct StartHooks {
        void* context = nullptr;
        const char** failureReason = nullptr;
        bool (*prepareMicrophone)(void* context, Request* request) = nullptr;
        bool (*openFilePull)(void* context, Request* request) = nullptr;
        bool (*openEncoder)(void* context, const Request* request) = nullptr;
        void (*pauseAndSeek)(void* context) = nullptr;
        void (*abandonFilePull)(void* context) = nullptr;
    };

    // How many PCM frames belong to one 1/60 step at a frozen rate. Remainder carries
    // the division leftover so sixty steps add up to exactly sampleRate frames.
    struct PullSpan {
        bool ok = false;
        int frames = 0;
        size_t sampleCount = 0;
    };

    static const char* UnsupportedStartReason(SourceKind source, bool recordAudio, bool offline);
    static Decision EvaluateStart(const Request& request);
    static PullSpan FramesForTake(int sampleRate, int channels, int64_t& remainder);
    static ProducerKind ProducerFor(const Request& request);

    // Reject before any read or write. destinationFloats is the caller's buffer, in floats.
    // sampleCount is how many floats the caller says are readable at the source pointer.
    static bool BlockAccepted(int sessionRate, int sessionChannels, bool accepting,
                              int frameCount, int channels, int sampleRate,
                              size_t sampleCount, size_t destinationFloats);

    Decision TryStart(const Request& request, StartHooks hooks, EffectCounts* counts);
    void Stop();

    bool active() const { return m_frozen.active; }
    uint64_t generation() const { return m_generation; }
    const Frozen& frozen() const { return m_frozen; }
    const TransportState& transportState() const { return m_transport; }
    void SetTransportState(const TransportState& state) { m_transport = state; }
    const NextTake& nextTake() const { return m_nextTake; }
    void SetNextTake(const NextTake& next) { m_nextTake = next; }

    Decision EvaluateChange(ChangeKind change) const;

    // Copies only when BlockAccepted is true. On rejection the destination is not written.
    bool CopyBlock(const float* src, int frameCount, int channels, int sampleRate,
                   size_t sampleCount, float* dst, size_t destinationFloats) const;

private:
    Frozen m_frozen;
    TransportState m_transport;
    NextTake m_nextTake;
    uint64_t m_generation = 0;
};

#endif
