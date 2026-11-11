#include "OfflineClock.h"

#include "RecordingSession.h"

#include <cmath>
#include <cstddef>
#include <limits>

UnreadCapture::Item UnreadCapture::issue(int64_t tick, int marker) {
    Item previous;
    if (m_has) {
        previous.present = true;
        previous.tick = m_tick;
        previous.marker = m_marker;
    }
    m_has = true;
    m_tick = tick;
    m_marker = marker;
    return previous;
}

UnreadCapture::Item UnreadCapture::finish() {
    Item last;
    if (!m_has)
        return last;
    last.present = true;
    last.tick = m_tick;
    last.marker = m_marker;
    m_has = false;
    return last;
}

int64_t OfflineClock::SamplesAt(double seconds, int sampleRate) {
    if (!(seconds >= 0.0) || !std::isfinite(seconds) || sampleRate <= 0)
        return -1;
    const long double product = static_cast<long double>(seconds) * static_cast<long double>(sampleRate);
    const long double rounded = std::round(product);
    if (!(rounded >= 0.0L) || rounded > static_cast<long double>(std::numeric_limits<int64_t>::max()))
        return -1;
    return static_cast<int64_t>(rounded);
}

bool OfflineClock::reset(double cursorSeconds, int sampleRate, int channels, int fps, std::string& error) {
    error.clear();
    m_armed = false;
    if (fps != kStepHz) {
        error = "Offline recording is fixed at 60 fps.";
        return false;
    }
    if (!(cursorSeconds >= 0.0) || !std::isfinite(cursorSeconds)) {
        error = "The timeline cursor is not a usable time.";
        return false;
    }
    if (sampleRate < 0 || channels < 0) {
        error = "The offline audio format is not usable.";
        return false;
    }
    if (sampleRate > 0 && (channels <= 0 || channels > RecordingSession::kMaxChannels)) {
        error = "The offline audio format is not usable.";
        return false;
    }
    int64_t samples = 0;
    if (sampleRate > 0) {
        samples = SamplesAt(cursorSeconds, sampleRate);
        if (samples < 0) {
            error = "The timeline cursor is too far along to count samples.";
            return false;
        }
    }
    m_cursorSeconds = cursorSeconds;
    m_cursorSamples = samples;
    m_sampleRate = sampleRate;
    m_channels = channels;
    m_fps = fps;
    m_tick = 0;
    m_remainder = 0;
    m_consumedFrames = 0;
    m_armed = true;
    return true;
}

double OfflineClock::pictureSecondsAt(int64_t tick) const {
    if (tick < 0 || m_fps <= 0)
        return m_cursorSeconds;
    return m_cursorSeconds + static_cast<double>(tick) / static_cast<double>(m_fps);
}

OfflineClock::Interval OfflineClock::current() const {
    Interval interval;
    if (!m_armed)
        return interval;
    int audioFrames = 0;
    std::size_t sampleCount = 0;
    if (m_sampleRate > 0) {
        int64_t remainder = m_remainder;
        const RecordingSession::PullSpan span = RecordingSession::FramesForTake(m_sampleRate, m_channels, remainder);
        if (!span.ok)
            return interval;
        audioFrames = span.frames;
        sampleCount = span.sampleCount;
    }
    interval.ok = true;
    interval.tick = m_tick;
    interval.pictureSeconds = pictureSecondsAt(m_tick);
    interval.audioFrames = audioFrames;
    interval.audioSampleCount = sampleCount;
    interval.sourceBegin = m_cursorSamples + m_consumedFrames;
    return interval;
}

bool OfflineClock::advance() {
    if (!m_armed)
        return false;
    if (m_sampleRate > 0) {
        const RecordingSession::PullSpan span = RecordingSession::FramesForTake(m_sampleRate, m_channels, m_remainder);
        if (!span.ok)
            return false;
        m_consumedFrames += span.frames;
    }
    ++m_tick;
    return true;
}
