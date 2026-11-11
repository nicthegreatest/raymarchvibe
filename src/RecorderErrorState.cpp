#include "RecorderErrorState.h"

#include "RecordingTarget.h"

#include <utility>

const char* TerminalStageName(TerminalStage stage) {
    switch (stage) {
    case TerminalStage::None: return "none";
    case TerminalStage::Send: return "send";
    case TerminalStage::Receive: return "receive";
    case TerminalStage::Mux: return "mux";
    case TerminalStage::Flush: return "flush";
    case TerminalStage::Trailer: return "trailer";
    case TerminalStage::Close: return "close";
    }
    return "none";
}

CodecClass ClassifyCodec(int code, int againCode, int endCode) {
    if (code >= 0)
        return CodecClass::Ok;
    if (code == againCode)
        return CodecClass::Again;
    if (code == endCode)
        return CodecClass::End;
    return CodecClass::Fail;
}

void RecorderErrorState::beginTake(uint64_t takeId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_takeId = takeId;
    m_failed = false;
    m_failedTakeId = 0;
    m_stage = TerminalStage::None;
    m_reason.clear();
    m_accepting = true;
    ++m_wake;
}

bool RecorderErrorState::note(uint64_t takeId, TerminalStage stage, int code, int againCode, int endCode, const std::string& detail) {
    if (ClassifyCodec(code, againCode, endCode) != CodecClass::Fail)
        return false;
    return noteFailure(takeId, stage, detail);
}

bool RecorderErrorState::noteFailure(uint64_t takeId, TerminalStage stage, const std::string& detail) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (takeId != m_takeId)
        return false;
    m_accepting = false;
    ++m_wake;
    if (m_failed)
        return false;
    m_failed = true;
    m_failedTakeId = takeId;
    m_stage = stage;
    m_reason = detail.empty() ? std::string("The recording stopped.") : detail;
    return true;
}

bool RecorderErrorState::failed() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_failed;
}

bool RecorderErrorState::accepting(uint64_t takeId) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_accepting && m_takeId == takeId && !m_failed;
}

uint64_t RecorderErrorState::takeId() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_takeId;
}

uint64_t RecorderErrorState::failedTakeId() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_failedTakeId;
}

TerminalStage RecorderErrorState::stage() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stage;
}

std::string RecorderErrorState::reason() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_reason;
}

std::string RecorderErrorState::statusText() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_failed)
        return {};
    return "Recording failed: " + m_reason;
}

uint64_t RecorderErrorState::wakeGeneration() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_wake;
}

bool VideoWaitDone(const RecorderErrorState& errors, uint64_t takeId, bool recording, bool queueHasRoom) {
    return queueHasRoom || !recording || !errors.accepting(takeId);
}

bool AudioWaitDone(const RecorderErrorState& errors, uint64_t takeId, bool recording, bool hasSpace) {
    return hasSpace || !recording || !errors.accepting(takeId);
}

RecordingTransport::RecordingTransport() = default;

RecordingTransport::~RecordingTransport() {
    if (m_recording.load() || m_thread.joinable())
        stop();
}

void RecordingTransport::wake() {
    m_workerCv.notify_all();
    m_queueCv.notify_all();
    m_audioCv.notify_all();
}

bool RecordingTransport::noteCode(TerminalStage stage, int code, const std::string& detail) {
    if (ClassifyCodec(code, m_againCode, m_endCode) != CodecClass::Fail)
        return false;
    const bool stored = m_errors.noteFailure(m_takeId, stage, detail);
    wake();
    return stored || m_errors.failed();
}

void RecordingTransport::start(uint64_t takeId, Sink* sink, std::string successPath, int againCode, int endCode,
                               std::size_t queueCapacity, std::size_t audioCapacityFrames) {
    if (m_thread.joinable())
        stop();
    m_sink = sink;
    m_successPath = std::move(successPath);
    m_againCode = againCode;
    m_endCode = endCode;
    m_takeId = takeId;
    m_queueCapacity = queueCapacity == 0 ? 1 : queueCapacity;
    m_audioCapacity = audioCapacityFrames == 0 ? 1 : audioCapacityFrames;
    m_queue.clear();
    m_audioUsed.store(0);
    m_unread = UnreadCapture();
    m_markers.clear();
    m_joinCount.store(0);
    m_stopOnce.store(false);
    m_lastOk = false;
    m_lastMessage.clear();
    m_errors.beginTake(takeId);
    m_recording.store(true);
    m_thread = std::thread(&RecordingTransport::worker, this);
}

bool RecordingTransport::queueFrame(int64_t tick, int marker) {
    std::unique_lock<std::mutex> lock(m_mutex);
    m_queueCv.wait(lock, [this] {
        return VideoWaitDone(m_errors, m_takeId, m_recording.load(), m_queue.size() < m_queueCapacity);
    });
    if (!m_recording.load() || !m_errors.accepting(m_takeId))
        return false;
    m_queue.emplace_back(tick, marker);
    m_workerCv.notify_one();
    return true;
}

bool RecordingTransport::capture(int64_t tick, int marker) {
    UnreadCapture::Item previous;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_recording.load() || !m_errors.accepting(m_takeId))
            return false;
        previous = m_unread.issue(tick, marker);
    }
    if (!previous.present)
        return true;
    return queueFrame(previous.tick, previous.marker);
}

bool RecordingTransport::pushAudioBlocking(int frames) {
    if (frames <= 0)
        return false;
    if (static_cast<std::size_t>(frames) > m_audioCapacity)
        return false;
    std::unique_lock<std::mutex> lock(m_mutex);
    while (m_audioUsed.load() + static_cast<std::size_t>(frames) > m_audioCapacity) {
        if (!m_recording.load() || !m_errors.accepting(m_takeId))
            return false;
        m_audioCv.wait(lock, [this, frames] {
            return AudioWaitDone(m_errors, m_takeId, m_recording.load(),
                                 m_audioUsed.load() + static_cast<std::size_t>(frames) <= m_audioCapacity);
        });
    }
    if (!m_recording.load() || !m_errors.accepting(m_takeId))
        return false;
    m_audioUsed.fetch_add(static_cast<std::size_t>(frames));
    return true;
}

bool RecordingTransport::pushAudioCallback(int frames) {
    if (frames <= 0)
        return false;
    // No mutex. A full ring or a terminal error returns immediately.
    if (!m_recording.load() || !m_errors.accepting(m_takeId))
        return false;
    std::size_t used = m_audioUsed.load();
    while (used + static_cast<std::size_t>(frames) <= m_audioCapacity) {
        if (m_audioUsed.compare_exchange_weak(used, used + static_cast<std::size_t>(frames)))
            return true;
    }
    return false;
}

void RecordingTransport::injectFailure(const std::string& detail) {
    m_errors.noteFailure(m_takeId, TerminalStage::Send, detail);
    wake();
}

void RecordingTransport::whileQueueLocked(const std::function<void()>& fn) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (fn)
        fn();
}

void RecordingTransport::worker() {
    for (;;) {
        std::vector<std::pair<int64_t, int>> frames;
        bool stillRecording = false;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_workerCv.wait(lock, [this] {
                return !m_recording.load() || !m_queue.empty() || m_errors.failed();
            });
            stillRecording = m_recording.load();
            frames.swap(m_queue);
            m_queueCv.notify_all();
        }
        if (m_errors.failed())
            break;
        bool failed = false;
        for (const auto& frame : frames) {
            for (TerminalStage stage : {TerminalStage::Send, TerminalStage::Receive, TerminalStage::Mux}) {
                const int code = m_sink != nullptr ? m_sink->run(stage) : 0;
                if (noteCode(stage, code, std::string("encoder ") + TerminalStageName(stage) + " failed")) {
                    failed = true;
                    break;
                }
            }
            if (failed || m_errors.failed())
                break;
            m_markers.push_back(frame.second);
        }
        if (failed || m_errors.failed())
            break;
        if (!stillRecording && frames.empty())
            break;
    }

    if (!m_errors.failed() && m_sink != nullptr) {
        for (TerminalStage stage : {TerminalStage::Flush, TerminalStage::Trailer, TerminalStage::Close}) {
            const int code = m_sink->run(stage);
            if (noteCode(stage, code, std::string("encoder ") + TerminalStageName(stage) + " failed"))
                break;
        }
    } else if (m_sink != nullptr) {
        const int code = m_sink->run(TerminalStage::Close);
        noteCode(TerminalStage::Close, code, "encoder close failed");
    }
}

RecordingTransport::Report RecordingTransport::stop() {
    Report report;
    report.takeId = m_takeId;
    if (m_stopOnce.exchange(true)) {
        if (m_thread.joinable()) {
            m_thread.join();
            m_joinCount.fetch_add(1);
        }
        report.joinCount = m_joinCount.load();
        report.ok = m_lastOk;
        report.published = m_lastOk;
        report.message = m_lastMessage;
        report.markers = m_markers;
        return report;
    }

    UnreadCapture::Item last;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        last = m_unread.finish();
    }
    if (last.present)
        queueFrame(last.tick, last.marker);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_recording.store(false);
    }
    wake();
    if (m_thread.joinable()) {
        m_thread.join();
        m_joinCount.fetch_add(1);
    }

    report.joinCount = m_joinCount.load();
    report.markers = m_markers;
    if (!m_errors.failed()) {
        report.ok = true;
        report.published = true;
        report.message = RecordingTarget::SavedMessage(m_successPath);
    } else {
        report.ok = false;
        report.published = false;
        report.message = m_errors.statusText();
        report.takeId = m_errors.failedTakeId() != 0 ? m_errors.failedTakeId() : m_takeId;
    }
    m_lastOk = report.ok;
    m_lastMessage = report.message;
    return report;
}
