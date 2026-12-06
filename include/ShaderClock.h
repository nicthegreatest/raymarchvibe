#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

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

    // Starts at a value with no anchor, as a node created mid-run would.
    void seed(double seconds);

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

// Slider-driven phase (drivesPhase). A float slider names a second uniform,
// and the app writes phase += rate * step into it, so a rate change bends the
// slope and never rescales time already played. Each phase is one ShaderClock
// run with speed = u_speed * rate, so it takes every step iTime takes: pause,
// signed scrub and loop, Reset (playhead * speed * rate), scene rebaseline, and
// the 1/60 tick anchor. At a constant rate it equals iTime * rate.

struct ShaderPhaseRate {
    std::string target;
    double rate = 0.0;
};

class ShaderPhases {
public:
    // Keeps one phase per target in `rates`, drops the rest, and starts a new
    // one at timeSeconds * rate (so a shader edited to use a phase does not
    // jump). timeSeconds is iTime before this step. Safe to call every frame.
    void sync(const std::vector<ShaderPhaseRate>& rates, double timeSeconds);

    // One step, at the node's u_speed times each rate. Call after sync.
    void apply(const ShaderClockStep& step, double speed, const std::vector<ShaderPhaseRate>& rates);

    // False when the target has no phase.
    bool value(const std::string& target, double& out) const;

private:
    std::map<std::string, ShaderClock> m_phases;
};

// One float control as the scan sees it.
struct PhaseDriverInput {
    std::string name;
    std::string glslType;
    // "drivesPhase" key in the control's metadata.
    bool present = false;
    bool isString = false;
    std::string target;
};

struct PhaseDriver {
    std::string driver;
    std::string target;
};

struct PhaseDriverScan {
    std::vector<PhaseDriver> drivers;
    // Short, author-facing lines. Each one is a setting that was ignored.
    std::vector<std::string> warnings;
};

// Keeps a driver only if it is a float, names a plain identifier other than
// itself, is not u_speed (which already scales iTime), does not name u_speed
// or another driver, and is the first to claim that target.
PhaseDriverScan ScanPhaseDrivers(const std::vector<PhaseDriverInput>& controls);
