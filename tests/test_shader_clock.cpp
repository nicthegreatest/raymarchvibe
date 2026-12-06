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

// ---- drivesPhase ----------------------------------------------------------

bool Near(double a, double b) {
    const double d = a - b;
    return d < 1e-9 && d > -1e-9;
}

// One node: iTime clock, one phase, and the u_speed / rate it is driven at.
struct PhaseRig {
    Session s;
    ShaderClock clock;
    ShaderPhases phases;
    double speed = 1.0;
    double rate = 2.0;

    PhaseRig() { s.frame.masterOn = true; }

    // What AdvanceClock does: sync, phase step, iTime step.
    void advance() {
        const std::vector<ShaderPhaseRate> rates{{"u_camPhase", rate}};
        const ShaderClockStep step = s.push().step;
        phases.sync(rates, clock.seconds());
        phases.apply(step, speed, rates);
        clock.apply(step, speed);
    }
    double phase() const {
        double v = -1.0;
        CHECK(phases.value("u_camPhase", v));
        return v;
    }
};

void TestPhaseConstantRateMatchesTime() {
    PhaseRig r;
    r.advance();
    for (int i = 1; i <= 120; ++i) {
        r.s.frame.playheadSeconds = i * 0.05;
        r.advance();
        CHECK(Near(r.phase(), r.clock.seconds() * r.rate));
    }
    // u_speed folds in: iTime runs at 3, the phase at 3 * 2.
    r.speed = 3.0;
    const double t0 = r.clock.seconds();
    const double p0 = r.phase();
    r.s.frame.playheadSeconds += 1.0;
    r.advance();
    CHECK(Near(r.clock.seconds() - t0, 3.0));
    CHECK(Near(r.phase() - p0, 6.0));
}

void TestPhaseRateChangeDoesNotJump() {
    PhaseRig r;
    r.advance();
    r.s.frame.playheadSeconds = 4.0;
    r.advance();
    const double before = r.phase();
    CHECK(Near(before, 8.0));
    r.rate = 0.5; // slider drag. No step happens, so nothing moves.
    r.s.frame.playheadSeconds = 4.0;
    r.advance();
    CHECK(Near(r.phase(), before));
    r.s.frame.playheadSeconds = 6.0;
    r.advance();
    CHECK(Near(r.phase(), before + 2.0 * 0.5)); // new slope only
    CHECK(!Near(r.phase(), r.clock.seconds() * r.rate)); // not rescaled history
    r.rate = 0.0;
    r.s.frame.playheadSeconds = 9.0;
    r.advance();
    CHECK(Near(r.phase(), before + 1.0)); // zero rate holds
    r.rate = -1.0;
    r.s.frame.playheadSeconds = 10.0;
    r.advance();
    CHECK(Near(r.phase(), before + 1.0 - 1.0)); // negative rate runs back
}

void TestPhasePauseBackwardsAndReset() {
    PhaseRig r;
    r.advance();
    r.s.frame.playheadSeconds = 3.0;
    r.advance();
    CHECK(Near(r.phase(), 6.0));

    // Pause: wall time passes and the playhead does not.
    r.s.frame.wallDeltaSeconds = 5.0;
    r.advance();
    CHECK(Near(r.phase(), 6.0));
    r.s.frame.wallDeltaSeconds = 0.0;

    // Scrub or loop wrap back: the phase goes back by the same playhead distance.
    r.s.frame.playheadSeconds = 1.0;
    r.advance();
    CHECK(Near(r.phase(), 2.0));
    CHECK(Near(r.phase(), r.clock.seconds() * r.rate));

    // Reset: phase = playhead * u_speed * rate, the same rule as iTime.
    r.speed = 1.5;
    r.s.frame.playheadSeconds = 2.0;
    r.s.frame.resetRequested = true;
    r.advance();
    CHECK(Near(r.clock.seconds(), 3.0));
    CHECK(Near(r.phase(), 2.0 * 1.5 * 2.0));
}

void TestPhaseTickReanchors() {
    // Recorder tick: 1/60 s per tick, anchored where the speed changed.
    PhaseRig r;
    r.s.frame.offlineTake = true;
    r.s.frame.offlineTick = 0;
    r.advance();
    r.s.frame.offlineTick = 60;
    r.advance();
    CHECK(Near(r.clock.seconds(), 1.0));
    CHECK(Near(r.phase(), 2.0));
    // A rate change re-anchors one tick back, the rule iTime follows for u_speed.
    // So the new rate covers the current tick, and the move is under a tick of rate.
    r.rate = 5.0;
    r.advance();
    CHECK(Near(r.phase(), 2.0 + (5.0 - 2.0) / 60.0));
    CHECK(Near(r.clock.seconds(), 1.0));
    r.s.frame.offlineTick = 120;
    r.advance();
    CHECK(Near(r.phase(), 2.0 + (5.0 - 2.0) / 60.0 + 5.0));
    CHECK(Near(r.clock.seconds(), 2.0));
}

void TestPhaseSyncAndSeed() {
    ShaderPhases phases;
    double v = 0.0;
    // A phase added mid-run starts level with iTime * rate, so editing a shader to use one does not jump.
    phases.sync({{"u_a", 2.0}}, 10.0);
    CHECK(phases.value("u_a", v) && Near(v, 20.0));
    // Sync is idempotent and does not reseed.
    phases.apply(ShaderClockStep{ShaderClockStepKind::Delta, 1.0, 0}, 1.0, {{"u_a", 2.0}});
    phases.sync({{"u_a", 7.0}}, 99.0);
    CHECK(phases.value("u_a", v) && Near(v, 22.0));
    // Two targets in one node, and one dropped when its driver goes.
    phases.sync({{"u_a", 2.0}, {"u_b", 1.0}}, 4.0);
    CHECK(phases.value("u_b", v) && Near(v, 4.0));
    phases.sync({{"u_b", 1.0}}, 4.0);
    CHECK(!phases.value("u_a", v));
}

PhaseDriverInput Drv(const char* name, const char* type, const char* target) {
    PhaseDriverInput in;
    in.name = name;
    in.glslType = type;
    in.present = true;
    in.isString = true;
    in.target = target;
    return in;
}

void TestScanPhaseDrivers() {
    PhaseDriverInput plain;
    plain.name = "u_other";
    plain.glslType = "float";

    PhaseDriverScan ok = ScanPhaseDrivers({plain, Drv("u_camSpeed", "float", "u_camPhase")});
    CHECK(ok.warnings.empty());
    CHECK(ok.drivers.size() == 1);
    CHECK(ok.drivers[0].driver == "u_camSpeed" && ok.drivers[0].target == "u_camPhase");

    // u_speed is refused with a warning.
    PhaseDriverScan speed = ScanPhaseDrivers({Drv("u_speed", "float", "u_phase")});
    CHECK(speed.drivers.empty());
    CHECK(speed.warnings.size() == 1);

    // Wrong type, bad target, self, chain, duplicate target: all ignored with a warning.
    PhaseDriverInput notString = Drv("u_x", "float", "");
    notString.isString = false;
    PhaseDriverScan bad = ScanPhaseDrivers({
        Drv("u_i", "int", "u_p1"), notString, Drv("u_y", "float", "not an id"),
        Drv("u_self", "float", "u_self"), Drv("u_a", "float", "u_b"), Drv("u_b", "float", "u_c"),
        Drv("u_d1", "float", "u_dup"), Drv("u_d2", "float", "u_dup"),
    });
    CHECK(bad.drivers.size() == 2); // u_b -> u_c and u_d1 -> u_dup. u_a chains into u_b, so it is refused.
    CHECK(bad.drivers[0].driver == "u_b");
    CHECK(bad.drivers[1].driver == "u_d1");
    CHECK(bad.warnings.size() == 6);

    // Controls with no drivesPhase key are untouched, which keeps old shaders working.
    CHECK(ScanPhaseDrivers({plain}).drivers.empty());
    CHECK(ScanPhaseDrivers({plain}).warnings.empty());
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
    TestPhaseConstantRateMatchesTime();
    TestPhaseRateChangeDoesNotJump();
    TestPhasePauseBackwardsAndReset();
    TestPhaseTickReanchors();
    TestPhaseSyncAndSeed();
    TestScanPhaseDrivers();
}
