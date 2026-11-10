#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <nlohmann/json.hpp>

// Timeline identity, selection, drag math, and track seeding. No GLFW, OpenGL, or ImGui.
// One clip per node. The clip's key is the node's id.

constexpr int kTimelineTrackCount = 4;
constexpr float kTimelineMinClipSeconds = 0.1f;

enum class TimelineRole {
    Body = 0,
    Left = 1,
    Right = 2
};

const char* TimelineRoleName(TimelineRole role);

// Distinct for every key and role. Not derived from an item's address.
uint64_t TimelinePartId(int key, TimelineRole role);

// A missing or negative track is seeded from the legacy index % 4 order.
// A track already in range stays where it is. Values past the last track clamp once.
int SeededTrack(int track, size_t index);
void SeedUnsetTracks(int* tracks, size_t count);

int ReadStoredTrack(const nlohmann::json& node);
void WriteStoredTrack(nlohmann::json& node, int track);

// Keeps selectedKey when that node is still in the list. Clears it when the node is gone.
int ResolveTimelineSelection(int selectedKey, const int* liveKeys, int count);

struct TimelineDrag {
    bool active = false;
    int ownerKey = -1;
    TimelineRole role = TimelineRole::Body;
    float startAtPress = 0.0f;
    float endAtPress = 0.0f;
    float pressMouseX = 0.0f;
    uint64_t epoch = 0;

    void Begin(int key, TimelineRole part, float start, float end, float mouseX, uint64_t sceneEpoch);
    void Finish();
    void Cancel();
};

struct TimelineTimes {
    float start = 0.0f;
    float end = 0.0f;
};

struct TimelineClipSlot {
    int key = -1;
    float* start = nullptr;
    float* end = nullptr;
};

enum class DragStep {
    Idle,
    Moved,
    Released,
    Cancelled
};

struct DragStepResult {
    DragStep step = DragStep::Idle;
    int ownerKey = -1;
    float start = 0.0f;
    float end = 0.0f;
};

// New times from the press record and the pointer's x. Does not look at which row is under the cursor.
TimelineTimes TimesForDrag(const TimelineDrag& drag, float mouseX, float pixelsPerSecond,
                           float sequenceStart, float sequenceEnd);

// Writes only the owner's start and end. Cancels, and writes nothing, when the owner
// is missing or the scene epoch no longer matches the press.
DragStepResult AdvanceTimelineDrag(TimelineDrag& drag, const std::vector<TimelineClipSlot>& clips,
                                   float mouseX, bool mouseDown, float pixelsPerSecond, uint64_t sceneEpoch,
                                   float sequenceStart, float sequenceEnd);
