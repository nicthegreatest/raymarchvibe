#include "ShaderClock.h"

namespace {

enum class Drive {
    Offline,
    RealtimeTick,
    Playhead,
    Wall
};

// Spec order: an offline take wins, then a held refresh (handled by the
// caller), then a realtime take with the master off, then the playhead
// whenever the master is on, otherwise the wall clock.
Drive DriveFor(const ShaderClockFrame& frame) {
    if (frame.offlineTake)
        return Drive::Offline;
    if (frame.realtimeTake && !frame.masterOn)
        return Drive::RealtimeTick;
    if (frame.masterOn)
        return Drive::Playhead;
    return Drive::Wall;
}

int64_t TickFor(const ShaderClockFrame& frame, Drive drive) {
    if (drive == Drive::Offline)
        return frame.offlineTick;
    if (drive == Drive::RealtimeTick)
        return frame.recordingTicks;
    return 0;
}

} // namespace

void ShaderClock::apply(const ShaderClockStep& step, double speed) {
    switch (step.kind) {
    case ShaderClockStepKind::None:
        return;
    case ShaderClockStepKind::Rebaseline:
        if (step.setTickAnchor) {
            m_hasAnchor = true;
            m_anchorTick = step.tick;
            m_anchorSeconds = m_seconds;
            m_anchorSpeed = speed;
        } else {
            m_hasAnchor = false;
        }
        return;
    case ShaderClockStepKind::Reset:
        // The button already placed the playhead at 0. step.seconds is where
        // it has moved since then, so a paused reset lands on 0.
        m_seconds = step.seconds * speed;
        m_hasAnchor = false;
        return;
    case ShaderClockStepKind::Delta:
        m_seconds += step.seconds * speed;
        m_hasAnchor = false;
        return;
    case ShaderClockStepKind::Tick:
        applyTick(step.tick, speed);
        return;
    }
}

void ShaderClock::seed(double seconds) {
    m_seconds = seconds;
    m_hasAnchor = false;
}

void ShaderClock::applyTick(int64_t tick, double speed) {
    if (!m_hasAnchor) {
        // A node created after the anchor frame still moves on the frame it
        // appears, by one tick at its current speed. The source-change frame
        // itself uses Rebaseline, which arms the anchor and does not move.
        m_hasAnchor = true;
        m_anchorTick = tick - 1;
        m_anchorSeconds = m_seconds;
        m_anchorSpeed = speed;
    }
    if (speed != m_anchorSpeed && tick > m_anchorTick) {
        const int64_t previousTick = tick - 1;
        m_anchorSeconds = m_anchorSeconds
            + m_anchorSpeed * static_cast<double>(previousTick - m_anchorTick) / 60.0;
        m_anchorTick = previousTick;
        m_anchorSpeed = speed;
    } else if (speed != m_anchorSpeed) {
        m_anchorSpeed = speed;
    }
    m_seconds = m_anchorSeconds + speed * static_cast<double>(tick - m_anchorTick) / 60.0;
}

ShaderClockDecision ShaderClockStepper::advance(const ShaderClockFrame& frame) {
    ShaderClockDecision decision;

    // In-between refreshes of a realtime take repeat the last picture. They
    // are not a sample of the clock, and they must not slide the baseline.
    if (frame.realtimeTake && !frame.recordTick && !frame.offlineTake)
        return decision;

    const Drive drive = DriveFor(frame);
    const bool tickDrive = drive == Drive::Offline || drive == Drive::RealtimeTick;
    const int64_t tick = TickFor(frame, drive);

    const bool sourceChanged = !m_started
        || frame.offlineTake != m_offlineTake
        || frame.realtimeTake != m_realtimeTake
        || frame.masterOn != m_masterOn
        || frame.sceneEpoch != m_sceneEpoch;

    if (sourceChanged) {
        // First frame of a new source records the baseline and does not move.
        // That covers master toggles, take start and stop, offline start and
        // stop, and a scene load (the epoch). A Reset asked for on this same
        // frame is dropped: zeroing would be a jump, and applying it later
        // would zero against a playhead this frame did not reset.
        m_started = true;
        m_offlineTake = frame.offlineTake;
        m_realtimeTake = frame.realtimeTake;
        m_masterOn = frame.masterOn;
        m_sceneEpoch = frame.sceneEpoch;
        m_playheadPrev = frame.playheadSeconds;
        decision.step.kind = ShaderClockStepKind::Rebaseline;
        if (tickDrive) {
            decision.step.setTickAnchor = true;
            decision.step.tick = tick;
        }
        decision.resetConsumed = frame.resetRequested;
        return decision;
    }

    if (drive == Drive::Playhead && frame.resetRequested) {
        m_playheadPrev = frame.playheadSeconds;
        decision.resetConsumed = true;
        decision.step.kind = ShaderClockStepKind::Reset;
        decision.step.seconds = frame.playheadSeconds;
        return decision;
    }

    if (frame.resetRequested)
        decision.resetConsumed = true;

    if (tickDrive) {
        decision.step.kind = ShaderClockStepKind::Tick;
        decision.step.tick = tick;
        return decision;
    }

    if (drive == Drive::Playhead) {
        decision.step.kind = ShaderClockStepKind::Delta;
        decision.step.seconds = frame.playheadSeconds - m_playheadPrev;
        m_playheadPrev = frame.playheadSeconds;
        return decision;
    }

    decision.step.kind = ShaderClockStepKind::Delta;
    decision.step.seconds = frame.wallDeltaSeconds;
    return decision;
}

void ShaderPhases::sync(const std::vector<ShaderPhaseRate>& rates, double timeSeconds) {
    for (auto it = m_phases.begin(); it != m_phases.end();) {
        bool wanted = false;
        for (const ShaderPhaseRate& rate : rates) {
            if (rate.target == it->first) {
                wanted = true;
                break;
            }
        }
        if (wanted)
            ++it;
        else
            it = m_phases.erase(it);
    }
    for (const ShaderPhaseRate& rate : rates) {
        if (m_phases.find(rate.target) != m_phases.end())
            continue;
        ShaderClock phase;
        phase.seed(timeSeconds * rate.rate);
        m_phases.emplace(rate.target, phase);
    }
}

void ShaderPhases::apply(const ShaderClockStep& step, double speed, const std::vector<ShaderPhaseRate>& rates) {
    for (const ShaderPhaseRate& rate : rates) {
        const auto found = m_phases.find(rate.target);
        if (found != m_phases.end())
            found->second.apply(step, speed * rate.rate);
    }
}

bool ShaderPhases::value(const std::string& target, double& out) const {
    const auto found = m_phases.find(target);
    if (found == m_phases.end())
        return false;
    out = found->second.seconds();
    return true;
}

namespace {

bool IsPlainIdentifier(const std::string& text) {
    if (text.empty())
        return false;
    for (size_t index = 0; index < text.size(); ++index) {
        const char ch = text[index];
        const bool letter = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
        const bool digit = ch >= '0' && ch <= '9';
        if (!letter && !(digit && index > 0))
            return false;
    }
    return true;
}

} // namespace

PhaseDriverScan ScanPhaseDrivers(const std::vector<PhaseDriverInput>& controls) {
    PhaseDriverScan scan;
    // A driver named as another driver's target is a chain, which is refused.
    const auto isDriverName = [&controls](const std::string& name) {
        for (const PhaseDriverInput& other : controls) {
            if (other.present && other.isString && other.name == name)
                return true;
        }
        return false;
    };
    for (const PhaseDriverInput& control : controls) {
        if (!control.present)
            continue;
        const std::string head = control.name + ": drivesPhase ignored. ";
        if (control.name == "u_speed") {
            scan.warnings.push_back("u_speed cannot use drivesPhase: it already scales iTime. The setting was ignored.");
            continue;
        }
        if (control.glslType != "float") {
            scan.warnings.push_back(head + "Only a float slider can drive a phase.");
            continue;
        }
        if (!control.isString || !IsPlainIdentifier(control.target)) {
            scan.warnings.push_back(head + "It must name a uniform, for example \"u_camPhase\".");
            continue;
        }
        if (control.target == control.name) {
            scan.warnings.push_back(head + "A slider cannot drive itself.");
            continue;
        }
        if (control.target == "u_speed" || isDriverName(control.target)) {
            scan.warnings.push_back(head + control.target + " is a slider, not a phase uniform.");
            continue;
        }
        bool claimed = false;
        for (const PhaseDriver& kept : scan.drivers) {
            if (kept.target == control.target) {
                claimed = true;
                break;
            }
        }
        if (claimed) {
            scan.warnings.push_back(head + control.target + " is already driven by another slider.");
            continue;
        }
        scan.drivers.push_back(PhaseDriver{control.name, control.target});
    }
    return scan;
}
