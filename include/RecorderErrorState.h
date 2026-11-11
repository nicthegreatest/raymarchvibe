#ifndef RAYMARCHVIBE_RECORDER_ERROR_STATE_H
#define RAYMARCHVIBE_RECORDER_ERROR_STATE_H

#include "OfflineClock.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// One terminal error for a take. The first failure wins and keeps its take id.
// EAGAIN and end-of-stream are not failures. No FFmpeg types.
enum class TerminalStage {
    None,
    Send,
    Receive,
    Mux,
    Flush,
    Trailer,
    Close
};

const char* TerminalStageName(TerminalStage stage);

enum class CodecClass {
    Ok,
    Again,
    End,
    Fail
};

CodecClass ClassifyCodec(int code, int againCode, int endCode);

class RecorderErrorState {
public:
    void beginTake(uint64_t takeId);
    // Stores the first failure for this take. A code that is not a failure, a
    // stale take id, or a second failure leaves the stored reason alone.
    bool note(uint64_t takeId, TerminalStage stage, int code, int againCode, int endCode, const std::string& detail);
    bool noteFailure(uint64_t takeId, TerminalStage stage, const std::string& detail);

    bool failed() const;
    bool accepting(uint64_t takeId) const;
    uint64_t takeId() const;
    uint64_t failedTakeId() const;
    TerminalStage stage() const;
    std::string reason() const;
    // "Recording failed: …". Empty when the take has not failed.
    std::string statusText() const;
    uint64_t wakeGeneration() const;

private:
    mutable std::mutex m_mutex;
    uint64_t m_takeId = 0;
    bool m_failed = false;
    uint64_t m_failedTakeId = 0;
    TerminalStage m_stage = TerminalStage::None;
    std::string m_reason;
    uint64_t m_wake = 0;
    bool m_accepting = false;
};

// Wait predicates shared by the real recorder and the headless transport.
bool VideoWaitDone(const RecorderErrorState& errors, uint64_t takeId, bool recording, bool queueHasRoom);
bool AudioWaitDone(const RecorderErrorState& errors, uint64_t takeId, bool recording, bool hasSpace);

// Headless stand-in for the encode thread. The sink returns codec codes.
// Queue waits wake on the first error. stop() joins the worker once.
class RecordingTransport {
public:
    struct Sink {
        virtual ~Sink() = default;
        virtual int run(TerminalStage stage) = 0;
    };

    struct Report {
        bool ok = false;
        bool published = false;
        uint64_t takeId = 0;
        int joinCount = 0;
        std::string message;
        std::vector<int> markers;
    };

    RecordingTransport();
    ~RecordingTransport();

    RecordingTransport(const RecordingTransport&) = delete;
    RecordingTransport& operator=(const RecordingTransport&) = delete;

    void start(uint64_t takeId, Sink* sink, std::string successPath, int againCode, int endCode,
               std::size_t queueCapacity, std::size_t audioCapacityFrames);
    // Issues a capture. The previous unread picture is queued, blocking until
    // there is room or the take has failed.
    bool capture(int64_t tick, int marker);
    bool pushAudioBlocking(int frames);
    // Microphone path. Returns without waiting, including when the ring is full
    // or a terminal error is already set.
    bool pushAudioCallback(int frames);
    // Test hook: store a terminal error and wake every wait.
    void injectFailure(const std::string& detail);
    // Holds the queue mutex while fn runs. The callback push must not need that mutex.
    void whileQueueLocked(const std::function<void()>& fn);
    Report stop();

    bool isRecording() const { return m_recording.load(); }
    const RecorderErrorState& errors() const { return m_errors; }
    int joinCount() const { return m_joinCount.load(); }

private:
    void worker();
    void wake();
    bool queueFrame(int64_t tick, int marker);
    bool noteCode(TerminalStage stage, int code, const std::string& detail);

    Sink* m_sink = nullptr;
    RecorderErrorState m_errors;
    int m_againCode = -11;
    int m_endCode = -22;
    std::string m_successPath;
    uint64_t m_takeId = 0;

    std::mutex m_mutex;
    std::condition_variable m_workerCv;
    std::condition_variable m_queueCv;
    std::condition_variable m_audioCv;
    std::vector<std::pair<int64_t, int>> m_queue;
    std::size_t m_queueCapacity = 8;
    std::atomic<bool> m_recording{false};

    std::atomic<std::size_t> m_audioUsed{0};
    std::size_t m_audioCapacity = 8;

    UnreadCapture m_unread;
    std::thread m_thread;
    std::atomic<int> m_joinCount{0};
    std::atomic<bool> m_stopOnce{false};
    std::vector<int> m_markers;
    bool m_lastOk = false;
    std::string m_lastMessage;
};

#endif
