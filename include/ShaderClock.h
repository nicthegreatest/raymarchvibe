#pragma once

#include <cstdint>

// Shader time for one node (D06). The value is a double. iTime is the float
// cast of seconds(), done by the caller at upload.
//
// A frame has one step, shared by every shader. Each shader multiplies that
// step by its own u_speed. Changing speed does not move time by itself.
//
// Tick steps (offline, and a realtime take with the timeline master off) are
// not a running sum. Time is anchor + speed * (tick - anchorTick) / 60.
// The first tick after a source change only stores the anchor. A speed change
// re-anchors at the previous tick's time, then applies the new speed.

enum class ShaderClockStepKind {
    None,
    Rebaseline,
    Reset,
    Delta,
    Tick
};

struct ShaderClockStep {
    ShaderClockStepKind kind = ShaderClockStepKind::None;
    // Delta: seconds the time source moved, before speed.
    // Reset: playhead seconds since the button set it to 0. Time becomes
    //        this times speed (0 when the transport is paused).
    double seconds = 0.0;
    // Tick, and a rebaseline that arms a tick source.
    int64_t tick = 0;
    bool setTickAnchor = false;
};

class ShaderClock {
public:
    double seconds() const { return m_seconds; }

    void apply(const ShaderClockStep& step, double speed);

private:
    void applyTick(int64_t tick, double speed);

    double m_seconds = 0.0;
    bool m_hasAnchor = false;
    int64_t m_anchorTick = 0;
    double m_anchorSeconds = 0.0;
    double m_anchorSpeed = 1.0;
};

// Facts for one frame, in the order the app already computed them.
// offlineTake is decided before realtimeTake. A held realtime refresh
// (realtimeTake and not recordTick) produces no step.
struct ShaderClockFrame {
    bool offlineTake = false;
    int64_t offlineTick = 0;
    bool realtimeTake = false;
    bool recordTick = false;
    int64_t recordingTicks = 0;
    bool masterOn = false;
    double playheadSeconds = 0.0;
    bool resetRequested = false;
    double wallDeltaSeconds = 0.0;
    uint64_t sceneEpoch = 1;
};

struct ShaderClockDecision {
    ShaderClockStep step;
    // The Timeline Reset flag is consumed on the next frame that is allowed
    // to step. Held refreshes leave it pending. It zeroes clocks only when
    // the playhead is the steady source. Any other source drops it.
    bool resetConsumed = false;
};

// Picks the one step for this frame and remembers the baseline that makes
// the next frame's delta a movement, not a jump.
class ShaderClockStepper {
public:
    ShaderClockDecision advance(const ShaderClockFrame& frame);

private:
    bool m_started = false;
    bool m_offlineTake = false;
    bool m_realtimeTake = false;
    bool m_masterOn = false;
    double m_playheadPrev = 0.0;
    uint64_t m_sceneEpoch = 0;
};
