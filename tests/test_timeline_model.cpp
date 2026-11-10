#include "check.h"

#include "SceneDocument.h"
#include "TimelineModel.h"

#include <algorithm>
#include <string>
#include <vector>

namespace {

std::vector<uint64_t> NineIds() {
    const int keys[] = {1, 2, 3};
    const TimelineRole roles[] = {TimelineRole::Body, TimelineRole::Left, TimelineRole::Right};
    std::vector<uint64_t> ids;
    for (int key : keys) {
        for (TimelineRole role : roles)
            ids.push_back(TimelinePartId(key, role));
    }
    return ids;
}

void PartIdsAreDistinct() {
    std::vector<uint64_t> ids = NineIds();
    CHECK(ids.size() == 9);
    std::sort(ids.begin(), ids.end());
    CHECK(std::unique(ids.begin(), ids.end()) == ids.end());
    CHECK(std::string(TimelineRoleName(TimelineRole::Body)) != TimelineRoleName(TimelineRole::Left));
    CHECK(std::string(TimelineRoleName(TimelineRole::Left)) != TimelineRoleName(TimelineRole::Right));
    CHECK(std::string(TimelineRoleName(TimelineRole::Body)) != TimelineRoleName(TimelineRole::Right));
    CHECK(TimelinePartId(1, TimelineRole::Left) != TimelinePartId(2, TimelineRole::Body));
    CHECK(TimelinePartId(2, TimelineRole::Right) != TimelinePartId(4, TimelineRole::Body));
}

DragStepResult Drag(TimelineDrag& drag, std::vector<TimelineClipSlot> clips, TimelineRole role, int owner,
                    float mouseX, bool mouseDown, uint64_t epoch) {
    float* start = nullptr;
    float* end = nullptr;
    for (const TimelineClipSlot& clip : clips) {
        if (clip.key == owner) {
            start = clip.start;
            end = clip.end;
        }
    }
    drag.Begin(owner, role, start != nullptr ? *start : 0.0f, end != nullptr ? *end : 0.0f, 0.0f, 7);
    return AdvanceTimelineDrag(drag, clips, mouseX, mouseDown, 10.0f, epoch, 0.0f, 100.0f);
}

void DragMovesOnlyTheOwner() {
    float a0 = 0.0f, a1 = 1.0f, b0 = 2.0f, b1 = 5.0f, c0 = 10.0f, c1 = 12.0f;
    std::vector<TimelineClipSlot> ordered = {{3, &c0, &c1}, {1, &a0, &a1}, {2, &b0, &b1}};

    TimelineDrag body;
    const DragStepResult moved = Drag(body, ordered, TimelineRole::Body, 2, 10.0f, true, 7);
    CHECK(moved.step == DragStep::Moved);
    CHECK(moved.ownerKey == 2);
    CHECK(body.ownerKey == 2);
    CHECK(b0 == 3.0f);
    CHECK(b1 == 6.0f);
    CHECK(a0 == 0.0f);
    CHECK(a1 == 1.0f);
    CHECK(c0 == 10.0f);
    CHECK(c1 == 12.0f);

    b0 = 2.0f;
    b1 = 5.0f;
    TimelineDrag left;
    CHECK(Drag(left, ordered, TimelineRole::Left, 2, 10.0f, true, 7).step == DragStep::Moved);
    CHECK(b0 == 3.0f);
    CHECK(b1 == 5.0f);
    CHECK(a0 == 0.0f && a1 == 1.0f);
    CHECK(c0 == 10.0f && c1 == 12.0f);

    b0 = 2.0f;
    b1 = 5.0f;
    TimelineDrag right;
    CHECK(Drag(right, ordered, TimelineRole::Right, 2, 10.0f, true, 7).step == DragStep::Moved);
    CHECK(b0 == 2.0f);
    CHECK(b1 == 6.0f);
    CHECK(a0 == 0.0f && a1 == 1.0f);

    b0 = 2.0f;
    b1 = 5.0f;
    TimelineDrag still;
    CHECK(Drag(still, ordered, TimelineRole::Body, 2, 0.0f, true, 7).step == DragStep::Moved);
    CHECK(b0 == 2.0f);
    CHECK(b1 == 5.0f);
}

void LostOwnerOrEpochCancels() {
    float a0 = 0.0f, a1 = 1.0f, b0 = 2.0f, b1 = 5.0f, c0 = 10.0f, c1 = 12.0f;
    TimelineDrag gone;
    gone.Begin(2, TimelineRole::Body, b0, b1, 0.0f, 7);
    std::vector<TimelineClipSlot> withoutOwner = {{1, &a0, &a1}, {3, &c0, &c1}};
    const DragStepResult cancelled = AdvanceTimelineDrag(gone, withoutOwner, 10.0f, true, 10.0f, 7, 0.0f, 100.0f);
    CHECK(cancelled.step == DragStep::Cancelled);
    CHECK(!gone.active);
    CHECK(a0 == 0.0f && a1 == 1.0f);
    CHECK(b0 == 2.0f && b1 == 5.0f);
    CHECK(c0 == 10.0f && c1 == 12.0f);

    TimelineDrag stale;
    std::vector<TimelineClipSlot> all = {{1, &a0, &a1}, {2, &b0, &b1}, {3, &c0, &c1}};
    stale.Begin(2, TimelineRole::Body, b0, b1, 0.0f, 7);
    const DragStepResult epoch = AdvanceTimelineDrag(stale, all, 10.0f, true, 10.0f, 8, 0.0f, 100.0f);
    CHECK(epoch.step == DragStep::Cancelled);
    CHECK(!stale.active);
    CHECK(b0 == 2.0f && b1 == 5.0f);
    CHECK(a0 == 0.0f && c0 == 10.0f);
}

void SelectionAndTracksStayWithTheNode() {
    int tracks[] = {-1, -1, -1};
    SeedUnsetTracks(tracks, 3);
    CHECK(tracks[0] == 0);
    CHECK(tracks[1] == 1);
    CHECK(tracks[2] == 2);

    const int afterDeletingA[] = {2, 3};
    int selected = ResolveTimelineSelection(2, afterDeletingA, 2);
    CHECK(selected == 2);
    CHECK(tracks[1] == 1);
    CHECK(tracks[2] == 2);

    const int afterDeletingB[] = {3};
    selected = ResolveTimelineSelection(selected, afterDeletingB, 1);
    CHECK(selected == -1);
    CHECK(tracks[2] == 2);

    int stable[] = {2, -1, 0};
    SeedUnsetTracks(stable, 3);
    CHECK(stable[0] == 2);
    CHECK(stable[1] == 1);
    CHECK(stable[2] == 0);

    int legacy[] = {-1, -1, -1, -1, -1};
    SeedUnsetTracks(legacy, 5);
    CHECK(legacy[0] == 0);
    CHECK(legacy[1] == 1);
    CHECK(legacy[2] == 2);
    CHECK(legacy[3] == 3);
    CHECK(legacy[4] == 0);
}

void OldSceneSeedsAndStoredTrackStays() {
    const ParseResult missing = ParseSceneText(
        R"({"effects":[{"type":"ShaderEffect","id":1},{"type":"ShaderEffect","id":2},{"type":"ShaderEffect","id":3}]})",
        [](const std::string&) { return false; });
    CHECK(missing.ok);
    CHECK(missing.document.nodes.size() == 3);
    int loaded[] = {
        ReadStoredTrack(missing.document.nodes[0].raw),
        ReadStoredTrack(missing.document.nodes[1].raw),
        ReadStoredTrack(missing.document.nodes[2].raw)
    };
    CHECK(loaded[0] == -1);
    CHECK(loaded[1] == -1);
    CHECK(loaded[2] == -1);
    SeedUnsetTracks(loaded, 3);
    CHECK(loaded[0] == 0);
    CHECK(loaded[1] == 1);
    CHECK(loaded[2] == 2);

    const ParseResult stored = ParseSceneText(
        R"({"effects":[{"type":"ShaderEffect","id":4,"track":2},{"type":"ShaderEffect","id":5}]})",
        [](const std::string&) { return false; });
    CHECK(stored.ok);
    CHECK(ReadStoredTrack(stored.document.nodes[0].raw) == 2);
    CHECK(ReadStoredTrack(stored.document.nodes[1].raw) == -1);
    int mixed[] = {ReadStoredTrack(stored.document.nodes[0].raw), ReadStoredTrack(stored.document.nodes[1].raw)};
    SeedUnsetTracks(mixed, 2);
    CHECK(mixed[0] == 2);
    CHECK(mixed[1] == 1);

    nlohmann::json written;
    WriteStoredTrack(written, mixed[0]);
    CHECK(ReadStoredTrack(written) == 2);
    nlohmann::json omitted;
    WriteStoredTrack(omitted, -1);
    CHECK(!omitted.contains("track"));
    CHECK(ReadStoredTrack(omitted) == -1);

    const ParseResult bad = ParseSceneText(
        R"({"effects":[{"type":"ShaderEffect","id":1,"track":"nope"}]})",
        [](const std::string&) { return false; });
    CHECK(!bad.ok);
    CHECK(!bad.error.empty());
}

} // namespace

void TestTimelineModel() {
    PartIdsAreDistinct();
    DragMovesOnlyTheOwner();
    LostOwnerOrEpochCancels();
    SelectionAndTracksStayWithTheNode();
    OldSceneSeedsAndStoredTrackStays();
}
