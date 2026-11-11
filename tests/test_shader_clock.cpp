#include "check.h"

#include "ShaderClock.h"

#include <cstdint>

namespace {

// ShaderEffect::Update used to do this and ignore the time it was given.
// The class links OpenGL, so the headless suite cannot run it. This is that
// one assignment: a float, plus the frame delta, times u_speed.
float LegacyShaderTime(float time, float deltaTime, float speed) {
    time += deltaTime * speed;
    return time;
}

// The old offline loop: one float add of (1/60)*speed per saved frame.
// volatile keeps the per-frame store, which is what the member did.
float LegacyFloatHour() {
    volatile float time = 4.0f;
    for (int i = 0; i < 216000; ++i) {
        const float step = (1.0f / 60.0f) * 2.0f;
        time = time + step;
    }
    return time;
}

struct Session {
    ShaderClockStepper stepper;
    ShaderClockFrame frame;

    ShaderClockDecision push() {
        const ShaderClockDecision decision = stepper.advance(frame);
        if (decision.resetConsumed)
            frame.resetRequested = false;
        return decision;
    }

    void apply(ShaderClock& clock, double speed) {
        clock.apply(push().step, speed);
    }
};

// Example 1 rows 1–9. Ends at playhead 4, speed 0.5, shader time 4.5.
void RunThroughRow9(Session& s, ShaderClock& clock, double& speed) {
    speed = 1.0;
    s.frame.masterOn = true;
    s.frame.playheadSeconds = 0.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 0.0);

    s.frame.playheadSeconds = 2.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 2.0);

    speed = 2.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 2.0);

    s.frame.playheadSeconds = 3.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.0);

    // Pause. Wall time keeps passing; the playhead does not, so the shader must not.
    s.frame.wallDeltaSeconds = 5.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.0);
    const float legacyPause = LegacyShaderTime(4.0f, 5.0f, 2.0f);
    CHECK(legacyPause == 14.0f);
    CHECK(static_cast<float>(clock.seconds()) != legacyPause);
    s.frame.wallDeltaSeconds = 0.0;

    speed = 4.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.0);
    speed = 2.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.0);

    s.frame.playheadSeconds = 2.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 2.0);
    const float legacyScrub = LegacyShaderTime(4.0f, 1.0f / 60.0f, 2.0f);
    CHECK(legacyScrub != 2.0f);
    CHECK(static_cast<float>(clock.seconds()) != legacyScrub);

    s.frame.playheadSeconds = 3.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.0);

    speed = 0.5;
    s.frame.playheadSeconds = 4.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.5);
}

void TestExample1() {
    Session s;
    ShaderClock clock;
    double speed = 1.0;
    RunThroughRow9(s, clock, speed);

    // Row 10. Loop wrap is a negative playhead delta. One frame or several
    // frames reach the same time because the deltas add up.
    const double beforeWrap = clock.seconds();
    const double playheadBeforeWrap = s.frame.playheadSeconds;
    s.frame.playheadSeconds = 0.5;
    s.apply(clock, speed);
    const double wrapped = beforeWrap + (0.5 - playheadBeforeWrap) * speed;
    CHECK(clock.seconds() == wrapped);
    CHECK(wrapped == 4.5 + (0.5 - 4.0) * 0.5);
    const float legacyLoop = LegacyShaderTime(static_cast<float>(beforeWrap), 1.5f, static_cast<float>(speed));
    CHECK(legacyLoop == static_cast<float>(beforeWrap) + 1.5f * static_cast<float>(speed));
    CHECK(legacyLoop != static_cast<float>(clock.seconds()));

    // Row 11. Paused Reset. The playhead is already 0, so the clock becomes 0.
    const float legacyReset = LegacyShaderTime(static_cast<float>(clock.seconds()), 0.0f, static_cast<float>(speed));
    s.frame.resetRequested = true;
    s.frame.playheadSeconds = 0.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 0.0);
    CHECK(s.frame.resetRequested == false);
    CHECK(legacyReset != 0.0f);

    // Row 12.
    s.frame.playheadSeconds = 2.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 1.0);

    // Turning the master off is its own frame: record the baseline, do not move.
    s.frame.masterOn = false;
    s.frame.playheadSeconds = 2.0;
    s.frame.wallDeltaSeconds = 0.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 1.0);

    // Row 13. Wall drives. The playhead still moves, and that move is not shader time.
    s.frame.playheadSeconds = 3.0;
    s.frame.wallDeltaSeconds = 1.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 1.5);

    // Row 14. Master on again. No jump back onto the playhead.
    s.frame.masterOn = true;
    s.frame.wallDeltaSeconds = 0.0;
    s.frame.playheadSeconds = 3.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 1.5);

    // Row 15.
    s.frame.playheadSeconds = 4.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 2.0);
}

void TestLoopFrameSplit() {
    Session s;
    ShaderClock clock;
    double speed = 1.0;
    RunThroughRow9(s, clock, speed);

    s.frame.playheadSeconds = 4.5;
    s.apply(clock, speed);
    s.frame.playheadSeconds = 0.0;
    s.apply(clock, speed);
    s.frame.playheadSeconds = 0.5;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.5 + (0.5 - 4.0) * speed);
}

void TestScrubIsNotExact() {
    Session s;
    ShaderClock clock;
    double speed = 1.0;
    s.frame.masterOn = true;
    s.apply(clock, speed);

    s.frame.playheadSeconds = 1.0;
    s.apply(clock, speed);
    const double pictureAtPlayhead1 = clock.seconds();
    CHECK(pictureAtPlayhead1 == 1.0);

    s.frame.playheadSeconds = 2.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 2.0);

    speed = 2.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 2.0);

    s.frame.playheadSeconds = 3.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.0);

    // Same playhead as the earlier visit, different picture: speed changed in between.
    s.frame.playheadSeconds = 1.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 4.0 + (1.0 - 3.0) * 2.0);
    CHECK(clock.seconds() == 0.0);
    CHECK(clock.seconds() != pictureAtPlayhead1);
}

void TestExample2() {
    Session s;
    ShaderClock a;
    ShaderClock b;
    s.frame.masterOn = true;
    s.frame.playheadSeconds = 0.0;

    ShaderClockDecision decision = s.push();
    a.apply(decision.step, 1.0);
    b.apply(decision.step, 3.0);
    CHECK(a.seconds() == 0.0);
    CHECK(b.seconds() == 0.0);

    s.frame.playheadSeconds = 2.0;
    decision = s.push();
    a.apply(decision.step, 1.0);
    b.apply(decision.step, 3.0);
    CHECK(a.seconds() == 2.0);
    CHECK(b.seconds() == 6.0);

    s.frame.playheadSeconds = 1.0;
    decision = s.push();
    a.apply(decision.step, 1.0);
    b.apply(decision.step, 3.0);
    CHECK(a.seconds() == 1.0);
    CHECK(b.seconds() == 3.0);

    s.frame.resetRequested = true;
    s.frame.playheadSeconds = 0.0;
    decision = s.push();
    a.apply(decision.step, 1.0);
    b.apply(decision.step, 3.0);
    CHECK(a.seconds() == 0.0);
    CHECK(b.seconds() == 0.0);
    CHECK(s.frame.resetRequested == false);
}

void TestExample3() {
    // The stepper has no "active" input. Every step is applied, which is the
    // inactive node keeping the playhead. Presentation is not this unit's job.
    Session s;
    ShaderClock clock;
    s.frame.masterOn = true;
    s.apply(clock, 1.0);

    s.frame.playheadSeconds = 3.0;
    s.apply(clock, 1.0);
    CHECK(clock.seconds() == 3.0);

    // Legacy Update ran only while the node was inside [2, 4), and it ignored
    // the playhead. The active second is the only second it would have added.
    const float legacy = LegacyShaderTime(0.0f, 1.0f, 1.0f);
    CHECK(legacy == 1.0f);
    CHECK(static_cast<float>(clock.seconds()) != legacy);

    s.frame.playheadSeconds = 5.0;
    s.apply(clock, 1.0);
    CHECK(clock.seconds() == 5.0);
}

void TestExample4() {
    Session s;
    ShaderClock existing;
    s.frame.masterOn = true;
    s.frame.sceneEpoch = 1;
    s.frame.playheadSeconds = 10.0;
    s.apply(existing, 1.0);
    CHECK(existing.seconds() == 0.0);

    s.frame.playheadSeconds = 12.0;
    s.apply(existing, 1.0);
    CHECK(existing.seconds() == 2.0);

    ShaderClock loaded;
    s.frame.sceneEpoch = 2;
    s.frame.playheadSeconds = 30.0;
    const ShaderClockDecision decision = s.push();
    existing.apply(decision.step, 1.0);
    loaded.apply(decision.step, 1.0);
    CHECK(decision.step.kind == ShaderClockStepKind::Rebaseline);
    CHECK(loaded.seconds() == 0.0);
    CHECK(existing.seconds() == 2.0);

    s.frame.playheadSeconds = 31.0;
    const ShaderClockDecision next = s.push();
    existing.apply(next.step, 1.0);
    loaded.apply(next.step, 1.0);
    CHECK(loaded.seconds() == 1.0);
    CHECK(existing.seconds() == 3.0);
}

void TestExample5() {
    Session s;
    ShaderClock clock;
    const double speed = 2.0;
    s.frame.masterOn = false;
    s.apply(clock, speed);
    s.frame.wallDeltaSeconds = 5.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 10.0);
    s.frame.wallDeltaSeconds = 0.0;

    s.frame.realtimeTake = true;
    s.frame.recordTick = true;
    s.frame.recordingTicks = 0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 10.0);
    const float legacyTick0 = LegacyShaderTime(10.0f, 1.0f / 60.0f, 2.0f);
    CHECK(legacyTick0 != 10.0f);
    CHECK(static_cast<float>(clock.seconds()) != legacyTick0);

    s.frame.recordTick = false;
    s.frame.wallDeltaSeconds = 1.0;
    s.frame.playheadSeconds = 50.0;
    const ShaderClockDecision held = s.push();
    clock.apply(held.step, speed);
    CHECK(held.step.kind == ShaderClockStepKind::None);
    CHECK(held.resetConsumed == false);
    CHECK(clock.seconds() == 10.0);

    s.frame.recordTick = true;
    s.frame.recordingTicks = 1;
    s.frame.wallDeltaSeconds = 0.0;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 10.0 + 2.0 * 1.0 / 60.0);

    s.frame.recordingTicks = 30;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 10.0 + 2.0 * 30.0 / 60.0);
    CHECK(clock.seconds() == 11.0);

    s.frame.recordingTicks = 1800;
    s.apply(clock, speed);
    CHECK(clock.seconds() == 10.0 + 2.0 * 1800.0 / 60.0);
    CHECK(clock.seconds() == 70.0);

    const double atStop = clock.seconds();
    s.frame.realtimeTake = false;
    s.frame.recordTick = false;
    s.frame.wallDeltaSeconds = 0.5;
    s.apply(clock, speed);
    CHECK(clock.seconds() == atStop);

    s.frame.wallDeltaSeconds = 0.5;
    s.apply(clock, speed);
    CHECK(clock.seconds() == atStop + 0.5 * speed);
}

void TestExample6() {
    Session playing;
    ShaderClock played;
    playing.frame.masterOn = true;
    playing.apply(played, 1.0);
    playing.frame.playheadSeconds = 2.0;
    playing.apply(played, 1.0);
    playing.apply(played, 2.0);
    playing.frame.playheadSeconds = 3.0;
    playing.apply(played, 2.0);
    CHECK(played.seconds() == 4.0);

    playing.frame.realtimeTake = true;
    playing.frame.recordTick = true;
    playing.frame.recordingTicks = 0;
    playing.apply(played, 2.0);
    CHECK(played.seconds() == 4.0);

    float playhead = 3.0f;
    double expected = 4.0;
    for (int tick = 1; tick <= 30; ++tick) {
        const float next = playhead + (1.0f / 60.0f);
        expected += (static_cast<double>(next) - static_cast<double>(playhead)) * 2.0;
        playhead = next;
        playing.frame.playheadSeconds = static_cast<double>(playhead);
        playing.frame.recordingTicks = tick;
        playing.apply(played, 2.0);
    }
    CHECK(played.seconds() == expected);
    CHECK(expected != 4.0 + 2.0 * 30.0 / 60.0);

    Session paused;
    ShaderClock held;
    paused.frame.masterOn = true;
    paused.apply(held, 1.0);
    paused.frame.playheadSeconds = 2.0;
    paused.apply(held, 1.0);
    paused.apply(held, 2.0);
    paused.frame.playheadSeconds = 3.0;
    paused.apply(held, 2.0);
    paused.frame.realtimeTake = true;
    paused.frame.recordTick = true;
    paused.frame.recordingTicks = 0;
    paused.apply(held, 2.0);
    CHECK(held.seconds() == 4.0);
    for (int tick = 1; tick <= 30; ++tick) {
        paused.frame.recordingTicks = tick;
        paused.frame.playheadSeconds = 3.0;
        paused.apply(held, 2.0);
    }
    CHECK(held.seconds() == 4.0);
}

void RunOfflineTable(bool masterOn, ShaderClock& clock) {
    Session s;
    const double speedStart = 2.0;
    if (masterOn) {
        s.frame.masterOn = true;
        s.apply(clock, speedStart);
        s.frame.playheadSeconds = 2.0;
        s.apply(clock, speedStart);
    } else {
        s.frame.masterOn = false;
        s.apply(clock, speedStart);
        s.frame.wallDeltaSeconds = 2.0;
        s.apply(clock, speedStart);
        s.frame.wallDeltaSeconds = 0.0;
    }
    CHECK(clock.seconds() == 4.0);

    s.frame.masterOn = masterOn;
    s.frame.offlineTake = true;
    s.frame.offlineTick = 0;
    s.frame.wallDeltaSeconds = 100.0;
    s.apply(clock, speedStart);
    CHECK(clock.seconds() == 4.0);

    s.frame.offlineTick = 1;
    s.apply(clock, speedStart);
    CHECK(clock.seconds() == 4.0 + 2.0 * 1.0 / 60.0);

    s.frame.offlineTick = 60;
    s.apply(clock, speedStart);
    CHECK(clock.seconds() == 6.0);

    const double at60 = clock.seconds();
    s.frame.offlineTick = 61;
    s.apply(clock, 1.0);
    CHECK(clock.seconds() == at60 + 1.0 / 60.0);
    CHECK(clock.seconds() == 6.0 + 1.0 / 60.0);

    s.frame.offlineTick = 120;
    s.apply(clock, 1.0);
    CHECK(clock.seconds() == 7.0);
}

void TestExample7() {
    ShaderClock masterOff;
    ShaderClock masterOn;
    RunOfflineTable(false, masterOff);
    RunOfflineTable(true, masterOn);
    CHECK(masterOff.seconds() == masterOn.seconds());

    Session hour;
    ShaderClock clock;
    hour.frame.masterOn = false;
    hour.apply(clock, 2.0);
    hour.frame.wallDeltaSeconds = 2.0;
    hour.apply(clock, 2.0);
    hour.frame.wallDeltaSeconds = 0.0;
    CHECK(clock.seconds() == 4.0);

    hour.frame.offlineTake = true;
    hour.frame.offlineTick = 0;
    hour.apply(clock, 2.0);
    CHECK(clock.seconds() == 4.0);

    hour.frame.offlineTick = 216000;
    hour.apply(clock, 2.0);
    CHECK(clock.seconds() == 4.0 + 2.0 * 216000.0 / 60.0);
    CHECK(clock.seconds() == 7204.0);
    CHECK(static_cast<float>(clock.seconds()) == 7204.0f);

    const float drifted = LegacyFloatHour();
    CHECK(drifted != 7204.0f);
    CHECK(static_cast<double>(drifted) != clock.seconds());

    // Stepping every tick matches one jump, for a short constant-speed run.
    Session stepped;
    ShaderClock stepClock;
    stepped.frame.offlineTake = true;
    stepped.frame.offlineTick = 0;
    stepped.apply(stepClock, 2.0);
    for (int64_t tick = 1; tick <= 3; ++tick) {
        stepped.frame.offlineTick = tick;
        stepped.apply(stepClock, 2.0);
    }
    Session jumped;
    ShaderClock jumpClock;
    jumped.frame.offlineTake = true;
    jumped.frame.offlineTick = 0;
    jumped.apply(jumpClock, 2.0);
    jumped.frame.offlineTick = 3;
    jumped.apply(jumpClock, 2.0);
    CHECK(stepClock.seconds() == jumpClock.seconds());
    CHECK(jumpClock.seconds() == 2.0 * 3.0 / 60.0);

    const double atEnd = clock.seconds();
    hour.frame.offlineTake = false;
    hour.frame.wallDeltaSeconds = 0.25;
    hour.apply(clock, 2.0);
    CHECK(clock.seconds() == atEnd);
    hour.apply(clock, 2.0);
    CHECK(clock.seconds() == atEnd + 0.25 * 2.0);
}

void TestSpeedSignAndNewNodes() {
    Session s;
    ShaderClock clock;
    s.frame.masterOn = true;
    s.apply(clock, 0.0);
    s.frame.playheadSeconds = 5.0;
    s.apply(clock, 0.0);
    CHECK(clock.seconds() == 0.0);

    s.frame.playheadSeconds = 7.0;
    s.apply(clock, -1.0);
    CHECK(clock.seconds() == -2.0);
    s.frame.playheadSeconds = 6.0;
    s.apply(clock, -1.0);
    CHECK(clock.seconds() == -1.0);

    Session ticks;
    ShaderClock backwards;
    ticks.frame.offlineTake = true;
    ticks.frame.offlineTick = 0;
    ticks.apply(backwards, -2.0);
    CHECK(backwards.seconds() == 0.0);
    ticks.frame.offlineTick = 60;
    ticks.apply(backwards, -2.0);
    CHECK(backwards.seconds() == -2.0);

    ShaderClock stopped;
    Session zeroTick;
    zeroTick.frame.offlineTake = true;
    zeroTick.apply(stopped, 0.0);
    zeroTick.frame.offlineTick = 60;
    zeroTick.apply(stopped, 0.0);
    CHECK(stopped.seconds() == 0.0);

    Session live;
    ShaderClock existing;
    live.frame.masterOn = true;
    live.apply(existing, 1.0);
    live.frame.playheadSeconds = 10.0;
    live.apply(existing, 1.0);
    CHECK(existing.seconds() == 10.0);

    ShaderClock newbie;
    live.frame.playheadSeconds = 10.5;
    const ShaderClockDecision mid = live.push();
    existing.apply(mid.step, 1.0);
    newbie.apply(mid.step, 1.0);
    CHECK(existing.seconds() == 10.5);
    CHECK(newbie.seconds() == 0.5);

    Session take;
    ShaderClock veteran;
    take.frame.realtimeTake = true;
    take.frame.recordTick = true;
    take.frame.recordingTicks = 0;
    take.frame.masterOn = false;
    take.apply(veteran, 2.0);
    take.frame.recordingTicks = 10;
    take.apply(veteran, 2.0);
    CHECK(veteran.seconds() == 2.0 * 10.0 / 60.0);

    ShaderClock arrived;
    take.frame.recordingTicks = 11;
    const ShaderClockDecision joined = take.push();
    veteran.apply(joined.step, 2.0);
    arrived.apply(joined.step, 2.0);
    CHECK(joined.step.kind == ShaderClockStepKind::Tick);
    CHECK(veteran.seconds() == 2.0 * 11.0 / 60.0);
    CHECK(arrived.seconds() == 2.0 * 1.0 / 60.0);
}

void TestResetHeldAndToggle() {
    // Playing through the reset frame: the button set the playhead to 0, then
    // this frame's advance already moved it. That movement counts.
    Session playing;
    ShaderClock clock;
    playing.frame.masterOn = true;
    playing.apply(clock, 2.0);
    playing.frame.playheadSeconds = 3.0;
    playing.apply(clock, 2.0);
    CHECK(clock.seconds() == 6.0);
    playing.frame.resetRequested = true;
    playing.frame.playheadSeconds = 0.5;
    playing.apply(clock, 2.0);
    CHECK(clock.seconds() == 0.5 * 2.0);
    CHECK(playing.frame.resetRequested == false);
    playing.frame.playheadSeconds = 1.5;
    playing.apply(clock, 2.0);
    CHECK(clock.seconds() == 0.5 * 2.0 + 1.0 * 2.0);

    // A Reset that lands on the master-off frame is dropped, not saved for later.
    Session toggle;
    ShaderClock toggled;
    toggle.frame.masterOn = true;
    toggle.apply(toggled, 1.0);
    toggle.frame.playheadSeconds = 2.0;
    toggle.apply(toggled, 1.0);
    CHECK(toggled.seconds() == 2.0);
    toggle.frame.masterOn = false;
    toggle.frame.resetRequested = true;
    toggle.frame.wallDeltaSeconds = 0.0;
    const ShaderClockDecision dropped = toggle.push();
    toggled.apply(dropped.step, 1.0);
    CHECK(dropped.step.kind == ShaderClockStepKind::Rebaseline);
    CHECK(dropped.resetConsumed == true);
    CHECK(toggle.frame.resetRequested == false);
    CHECK(toggled.seconds() == 2.0);
    toggle.apply(toggled, 1.0);
    CHECK(toggled.seconds() == 2.0);

    // Held refreshes do not consume Reset. The next saved frame still zeroes.
    Session held;
    ShaderClock heldClock;
    held.frame.masterOn = true;
    held.apply(heldClock, 2.0);
    held.frame.playheadSeconds = 2.0;
    held.apply(heldClock, 2.0);
    CHECK(heldClock.seconds() == 4.0);
    held.frame.realtimeTake = true;
    held.frame.recordTick = true;
    held.frame.recordingTicks = 0;
    held.apply(heldClock, 2.0);
    CHECK(heldClock.seconds() == 4.0);

    held.frame.recordTick = false;
    held.frame.resetRequested = true;
    held.frame.playheadSeconds = 0.0;
    const ShaderClockDecision gap = held.push();
    heldClock.apply(gap.step, 2.0);
    CHECK(gap.step.kind == ShaderClockStepKind::None);
    CHECK(gap.resetConsumed == false);
    CHECK(held.frame.resetRequested == true);
    CHECK(heldClock.seconds() == 4.0);

    held.frame.recordTick = true;
    held.frame.recordingTicks = 1;
    held.frame.playheadSeconds = 0.0;
    held.apply(heldClock, 2.0);
    CHECK(held.frame.resetRequested == false);
    CHECK(heldClock.seconds() == 0.0);

    // A playhead seen only on a held refresh is not the next tick's baseline.
    Session baseline;
    ShaderClock baselineClock;
    baseline.frame.masterOn = true;
    baseline.apply(baselineClock, 2.0);
    baseline.frame.playheadSeconds = 2.0;
    baseline.apply(baselineClock, 2.0);
    CHECK(baselineClock.seconds() == 4.0);
    baseline.frame.realtimeTake = true;
    baseline.frame.recordTick = true;
    baseline.frame.recordingTicks = 0;
    baseline.apply(baselineClock, 2.0);
    baseline.frame.recordTick = false;
    baseline.frame.playheadSeconds = 99.0;
    baseline.apply(baselineClock, 2.0);
    CHECK(baselineClock.seconds() == 4.0);
    baseline.frame.recordTick = true;
    baseline.frame.recordingTicks = 1;
    baseline.frame.playheadSeconds = 3.0;
    baseline.apply(baselineClock, 2.0);
    CHECK(baselineClock.seconds() == 4.0 + (3.0 - 2.0) * 2.0);

    // Offline ignores Reset. The tick formula keeps going.
    Session offline;
    ShaderClock offlineClock;
    offline.frame.masterOn = true;
    offline.apply(offlineClock, 2.0);
    offline.frame.playheadSeconds = 2.0;
    offline.apply(offlineClock, 2.0);
    CHECK(offlineClock.seconds() == 4.0);
    offline.frame.offlineTake = true;
    offline.frame.offlineTick = 0;
    offline.apply(offlineClock, 2.0);
    CHECK(offlineClock.seconds() == 4.0);
    offline.frame.offlineTick = 1;
    offline.frame.resetRequested = true;
    offline.apply(offlineClock, 2.0);
    CHECK(offline.frame.resetRequested == false);
    CHECK(offlineClock.seconds() == 4.0 + 2.0 / 60.0);
    offline.frame.offlineTick = 2;
    offline.apply(offlineClock, 2.0);
    CHECK(offlineClock.seconds() == 4.0 + 2.0 * 2.0 / 60.0);

    // Master toggle during an offline take re-anchors and does not move.
    // The toggle's own tick is the anchor, so the next tick adds one step.
    Session mid;
    ShaderClock midClock;
    mid.frame.offlineTake = true;
    mid.frame.masterOn = false;
    mid.frame.offlineTick = 0;
    mid.apply(midClock, 2.0);
    mid.frame.offlineTick = 10;
    mid.apply(midClock, 2.0);
    const double at10 = midClock.seconds();
    CHECK(at10 == 2.0 * 10.0 / 60.0);
    mid.frame.masterOn = true;
    mid.frame.offlineTick = 11;
    const ShaderClockDecision anchor = mid.push();
    midClock.apply(anchor.step, 2.0);
    CHECK(anchor.step.kind == ShaderClockStepKind::Rebaseline);
    CHECK(midClock.seconds() == at10);
    mid.frame.offlineTick = 12;
    mid.apply(midClock, 2.0);
    CHECK(midClock.seconds() == at10 + 2.0 / 60.0);
    CHECK(midClock.seconds() != 2.0 * 12.0 / 60.0);
}

} // namespace

void TestShaderClock() {
    TestExample1();
    TestLoopFrameSplit();
    TestScrubIsNotExact();
    TestExample2();
    TestExample3();
    TestExample4();
    TestExample5();
    TestExample6();
    TestExample7();
    TestSpeedSignAndNewNodes();
    TestResetHeldAndToggle();
}
