#include "TimelineModel.h"

namespace {

float ClampRange(float value, float low, float high) {
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

} // namespace

const char* TimelineRoleName(TimelineRole role) {
    if (role == TimelineRole::Left)
        return "left";
    if (role == TimelineRole::Right)
        return "right";
    return "body";
}

uint64_t TimelinePartId(int key, TimelineRole role) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(key)) << 2) | static_cast<uint64_t>(role);
}

int SeededTrack(int track, size_t index) {
    if (track >= kTimelineTrackCount)
        return kTimelineTrackCount - 1;
    if (track >= 0)
        return track;
    return static_cast<int>(index % static_cast<size_t>(kTimelineTrackCount));
}

void SeedUnsetTracks(int* tracks, size_t count) {
    if (tracks == nullptr)
        return;
    for (size_t index = 0; index < count; ++index)
        tracks[index] = SeededTrack(tracks[index], index);
}

int ReadStoredTrack(const nlohmann::json& node) {
    if (!node.contains("track") || !node["track"].is_number_integer())
        return -1;
    return node["track"].get<int>();
}

void WriteStoredTrack(nlohmann::json& node, int track) {
    if (track >= 0)
        node["track"] = track;
}

int ResolveTimelineSelection(int selectedKey, const int* liveKeys, int count) {
    if (selectedKey < 0 || liveKeys == nullptr || count <= 0)
        return -1;
    for (int index = 0; index < count; ++index) {
        if (liveKeys[index] == selectedKey)
            return selectedKey;
    }
    return -1;
}

void TimelineDrag::Begin(int key, TimelineRole part, float start, float end, float mouseX, uint64_t sceneEpoch) {
    active = true;
    ownerKey = key;
    role = part;
    startAtPress = start;
    endAtPress = end;
    pressMouseX = mouseX;
    epoch = sceneEpoch;
}

void TimelineDrag::Finish() {
    active = false;
}

void TimelineDrag::Cancel() {
    active = false;
    ownerKey = -1;
}

TimelineTimes TimesForDrag(const TimelineDrag& drag, float mouseX, float pixelsPerSecond,
                           float sequenceStart, float sequenceEnd) {
    TimelineTimes times;
    times.start = drag.startAtPress;
    times.end = drag.endAtPress;
    if (!(pixelsPerSecond > 0.00001f))
        return times;

    const float delta = (mouseX - drag.pressMouseX) / pixelsPerSecond;
    const float minDuration = kTimelineMinClipSeconds;
    if (drag.role == TimelineRole::Body) {
        times.start = drag.startAtPress + delta;
        times.end = drag.endAtPress + delta;
    } else if (drag.role == TimelineRole::Left) {
        times.end = drag.endAtPress;
        const float newStart = drag.startAtPress + delta;
        times.start = newStart < drag.endAtPress - minDuration ? newStart : drag.endAtPress - minDuration;
    } else {
        times.start = drag.startAtPress;
        const float newEnd = drag.endAtPress + delta;
        times.end = newEnd > drag.startAtPress + minDuration ? newEnd : drag.startAtPress + minDuration;
    }

    const float startLimit = sequenceEnd - minDuration;
    const float endFloor = sequenceStart + minDuration;
    if (startLimit >= sequenceStart)
        times.start = ClampRange(times.start, sequenceStart, startLimit);
    if (sequenceEnd >= endFloor)
        times.end = ClampRange(times.end, endFloor, sequenceEnd);
    if (times.start > times.end - minDuration) {
        if (drag.role == TimelineRole::Left)
            times.start = times.end - minDuration;
        else
            times.end = times.start + minDuration;
    }
    return times;
}

DragStepResult AdvanceTimelineDrag(TimelineDrag& drag, const std::vector<TimelineClipSlot>& clips,
                                   float mouseX, bool mouseDown, float pixelsPerSecond, uint64_t sceneEpoch,
                                   float sequenceStart, float sequenceEnd) {
    DragStepResult result;
    if (!drag.active)
        return result;

    result.ownerKey = drag.ownerKey;
    const TimelineClipSlot* owner = nullptr;
    for (const TimelineClipSlot& clip : clips) {
        if (clip.key == drag.ownerKey && clip.start != nullptr && clip.end != nullptr) {
            owner = &clip;
            break;
        }
    }
    if (sceneEpoch != drag.epoch || owner == nullptr) {
        drag.Cancel();
        result.step = DragStep::Cancelled;
        result.ownerKey = -1;
        return result;
    }

    const TimelineTimes times = TimesForDrag(drag, mouseX, pixelsPerSecond, sequenceStart, sequenceEnd);
    *owner->start = times.start;
    *owner->end = times.end;
    result.start = times.start;
    result.end = times.end;
    if (!mouseDown) {
        drag.Finish();
        result.step = DragStep::Released;
        return result;
    }
    result.step = DragStep::Moved;
    return result;
}
