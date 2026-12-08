#pragma once

// Shader playlist. No GLFW, OpenGL, or ImGui.
// Entries point at effect ids. A per-entry transition is the gap into that entry.
// Unset means the playlist default. The node's own transitionIn is not used.

#include "MidiMap.h"
#include "TransitionSettings.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct PlaylistEntry {
    int effectId = -1;
    // Set only when this gap is custom. Empty uses defaultTransition.
    std::optional<TransitionSettings> transition;
};

// One global Next or Prev binding. ccArmed is runtime debounce and is not saved.
struct PlaylistMidiBind {
    bool bound = false;
    bool note = false;
    int channel = 1;
    int number = 0;
    bool ccArmed = true;
};

class PlaylistModel {
public:
    std::vector<PlaylistEntry> entries;
    bool loop = false;
    TransitionSettings defaultTransition;
    std::optional<TransitionSettings> wrapTransition;
    PlaylistMidiBind midiNext;
    PlaylistMidiBind midiPrev;
    // Auto-advance: seconds one entry stays shown before the playlist moves to the next,
    // counted from when it went live (so the transition is inside it). Loop decides
    // whether the end wraps or stops. Saved with the playlist.
    float autoplaySeconds = 10.0f;

    PlaylistModel();

    int Size() const { return static_cast<int>(entries.size()); }
    bool Empty() const { return entries.empty(); }
    int IndexOf(int effectId) const;

    // current < 0 or current >= size means nothing in the playlist is live.
    // Next then lands on 0, Prev on the last. -1 means the step is disabled.
    static int NextIndex(int current, int size, bool loop);
    static int PrevIndex(int current, int size, bool loop);

    void Append(int effectId);
    // Moves the entry at `from` so it ends up at index `to`.
    void Reorder(int from, int to);
    void Remove(int index);
    void Prune(const std::unordered_set<int>& validIds);
    // Scene load rebuilds nodes with new runtime ids. File ids missing from the map are dropped.
    void RewriteEffectIds(const std::unordered_map<int, int>& fileToRuntime);

    // True when Next (direction > 0) or Prev (direction < 0) is the loop wrap:
    // last→first, first→last, or a one-entry loop onto itself.
    // A two-entry list uses the same indices for the gap and the wrap, so the
    // direction decides. False when loop is off, nothing is live, or direction is 0.
    static bool StepIsWrap(int from, int to, int size, bool loop, int direction);

    // Pill for a move from → to.
    // A neighbour step (to == from+1 or to == from-1) is the gap: Next into k and a
    // click on k>0 (call TransitionFor(k-1, k)) use entry k. Prev across that gap
    // uses the same entry. That includes a two-entry list.
    // A longer wrap jump (last→first or first→last with 3+ entries) and a one-entry
    // loop onto itself use wrapTransition when set, otherwise the default.
    // Into entry 0 from anywhere that is not the neighbour gap uses the wrap pill
    // when loop is on, and the default when loop is off.
    // A two-entry looping step off the end shares indices with the gap. Call
    // StepIsWrap and use the wrap pill when it is true; TransitionFor stays the gap.
    TransitionSettings TransitionFor(int fromIndex, int toIndex) const;

    nlohmann::json ToJson() const;
    static PlaylistModel FromJson(const nlohmann::json& object);
};

// Armed starts true. A value at or above 64 fires once and disarms.
// The value must fall below 64 before it can fire again.
bool PlaylistCcCrossed(bool& armed, int value);

bool PlaylistBindConsumes(const PlaylistMidiBind& bind, const MidiEvent& event);
// Note-on with velocity > 0, or a CC that crosses 64 upward. Updates CC debounce.
bool PlaylistBindTriggers(PlaylistMidiBind& bind, const MidiEvent& event);
void PlaylistBindAssign(PlaylistMidiBind& bind, const MidiEvent& event);
void PlaylistBindClear(PlaylistMidiBind& bind);
// "1:16" or "1:note 48". Empty when unbound.
std::string PlaylistBindBadge(const PlaylistMidiBind& bind);

// Saved form: {"channel":1,"note":48} or {"channel":1,"cc":16}. A bad object reads as unbound.
nlohmann::json PlaylistBindToJson(const PlaylistMidiBind& bind);
bool PlaylistBindFromJson(const nlohmann::json& object, PlaylistMidiBind& bind);
