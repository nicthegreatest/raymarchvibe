#ifndef RAYMARCHVIBE_OFFLINE_CLOCK_H
#define RAYMARCHVIBE_OFFLINE_CLOCK_H

#include <cstddef>
#include <cstdint>
#include <string>

// One unread picture, matching the PBO delay: the first issue only starts a
// capture, the next issue releases the previous one, and finish() releases the
// last unread picture once.
class UnreadCapture {
public:
    struct Item {
        bool present = false;
        int64_t tick = 0;
        int marker = 0;
    };

    Item issue(int64_t tick, int marker);
    Item finish();
    bool hasUnread() const { return m_has; }

private:
    bool m_has = false;
    int64_t m_tick = 0;
    int m_marker = 0;
};

// Offline picture and audio timing. The picture for tick N is at
// cursor + N/fps. The audio block is the half-open sample range that belongs
// to that same tick. Callers process current(), then advance(). Time is
// computed from the tick, not by adding 1/fps over and over.
//
// The step is 60 Hz because RecordingSession::FramesForTake divides by 60.
// The app does not offer another recording rate. reset() rejects any other fps
// instead of silently using it.
class OfflineClock {
public:
    static constexpr int kStepHz = 60;

    struct Interval {
        bool ok = false;
        int64_t tick = 0;
        double pictureSeconds = 0;
        int audioFrames = 0;
        std::size_t audioSampleCount = 0;
        int64_t sourceBegin = 0;
    };

    // Rounded source sample of a timeline cursor. Negative when the cursor or
    // the rate cannot be represented.
    static int64_t SamplesAt(double seconds, int sampleRate);

    bool reset(double cursorSeconds, int sampleRate, int channels, int fps, std::string& error);
    bool armed() const { return m_armed; }
    double cursorSeconds() const { return m_cursorSeconds; }
    int64_t cursorSamples() const { return m_cursorSamples; }
    int fps() const { return m_fps; }
    int sampleRate() const { return m_sampleRate; }

    Interval current() const;
    bool advance();
    double pictureSecondsAt(int64_t tick) const;

private:
    bool m_armed = false;
    double m_cursorSeconds = 0;
    int64_t m_cursorSamples = 0;
    int m_sampleRate = 0;
    int m_channels = 0;
    int m_fps = kStepHz;
    int64_t m_tick = 0;
    int64_t m_remainder = 0;
    int64_t m_consumedFrames = 0;
};

#endif
