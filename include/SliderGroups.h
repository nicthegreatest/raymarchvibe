#pragma once

// Perform-panel slider groups, wheel steps, locks, and declared-default restore.
// No GLFW, OpenGL, or ImGui. The panel calls these and draws the widgets itself.

#include <set>
#include <string>
#include <vector>

// Shown in this order. Empty groups are omitted. This is not the match order.
enum class SliderGroup {
    Colour = 0,
    Motion = 1,
    Audio = 2,
    Quality = 3,
    Other = 4
};

inline constexpr SliderGroup kSliderGroupOrder[] = {
    SliderGroup::Colour,
    SliderGroup::Motion,
    SliderGroup::Audio,
    SliderGroup::Quality,
    SliderGroup::Other
};
inline constexpr int kSliderGroupCount = 5;

const char* SliderGroupLabel(SliderGroup group);

// `explicitGroup` is the optional "group" string from the uniform comment.
// A recognised name wins: Colour/Color, Motion, Audio, Quality, Other
// (case-insensitive, surrounding spaces ignored). Anything else, including
// an empty string, falls through to the heuristic.
//
// Heuristic precedence is Colour, then Audio, then Motion, then Quality, then Other.
// `isColor` or `isPalette` is Colour. Otherwise the name and the label are
// matched case-insensitively. `glslType` is accepted and does not affect the group.
//
// Substrings: colour, color, palette, rgb, tint, hue, saturation, chroma, glow,
// audio, bass, pulse, beat, fft, treble, volume, react, amplitude,
// speed, warp, rotate (also matches rotation), zoom, spin, orbit, twist, flow,
// scroll, frequency, iteration (also matches iterations), steps, quality, detail,
// epsilon, sample (also matches samples), march (also matches raymarch).
//
// Whole tokens only, split on non-letters and on a lowercase-to-uppercase boundary
// (so u_time and timeScale match "time", and timeout does not):
// time, pan, angle, mid, mids, amp, lod.
// "amp" is a whole token so "samples" stays Quality. "angle" is a whole token so
// "triangle" is not Motion. "mid" is a whole token so "middle" is not Audio.
// When both Ctrl and Shift are held, Ctrl (coarse) wins. See NudgeModifierFromKeys.
SliderGroup ResolveSliderGroup(const std::string& name, const std::string& label, const std::string& glslType,
    bool isColor, bool isPalette, const std::string& explicitGroup);

// Groups that have at least one entry, in kSliderGroupOrder. Declaration order
// of the inputs is not the display order.
std::vector<SliderGroup> GroupsWithMembers(const std::vector<SliderGroup>& resolvedInDeclarationOrder);

// Indexes into resolvedInDeclarationOrder that landed in `group`, in that same order.
std::vector<size_t> MemberIndices(const std::vector<SliderGroup>& resolvedInDeclarationOrder, SliderGroup group);

enum class NudgeModifier {
    None,
    Shift,
    Ctrl
};

// Ctrl wins when both are held.
NudgeModifier NudgeModifierFromKeys(bool shift, bool ctrl);

// One notch is 1, or the rounded wheel when |wheel| >= 1. A smaller non-zero
// wheel (a trackpad tick) is still one notch in that direction. 0 stays 0.
int WheelNotches(float wheel);

// Float step is 1% of (max-min), Shift 0.1%, Ctrl 10%. Clamped to the range.
// A zero notch count leaves `value` alone, including when it already sits outside the range.
// An empty or inverted range leaves `value` alone.
float NudgeFloat(float value, float minValue, float maxValue, NudgeModifier modifier, int notches);

// Int step is 1. Shift stays 1. Ctrl is 10. Clamped to the int range.
int NudgeInt(int value, int minValue, int maxValue, NudgeModifier modifier, int notches);

// `componentIndex` < 0 nudges every component. Otherwise only that index, if it is in range.
void NudgeFloatComponents(float* values, int count, int componentIndex, float minValue, float maxValue,
    NudgeModifier modifier, int notches);

// Any non-zero notch count toggles once. Zero leaves `value` alone.
bool NudgeBool(bool value, int notches);

// The numbers a slider was declared with, copied before the user edits them.
// Palette swatches are derived; they are not stored here.
struct SliderValueState {
    float fValue = 0.0f;
    float fCurrentValue = 0.0f;
    int iValue = 0;
    bool bValue = false;
    float v2[2] = {0.0f, 0.0f};
    float v3[3] = {0.0f, 0.0f, 0.0f};
    float v4[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    int paletteMode = 0;
    int harmony = 0;
    bool gradientMode = false;
};

void ApplyDeclaredSliderValue(SliderValueState& live, const SliderValueState& declared);

// Locks are keyed by node id and uniform name (not the display label).
// Presence means locked. Not written to disk.
class SliderLockSet {
public:
    bool IsLocked(int nodeId, const std::string& uniformName) const;
    void SetLocked(int nodeId, const std::string& uniformName, bool locked);
    // Returns the state after the toggle.
    bool Toggle(int nodeId, const std::string& uniformName);
    // Drops locks for this node whose uniform name is no longer in the list.
    // Other nodes are left as they are.
    void Retain(int nodeId, const std::vector<std::string>& namesStillPresent);

private:
    struct Key {
        int nodeId = 0;
        std::string uniformName;
        bool operator<(const Key& other) const;
    };
    std::set<Key> m_locked;
};
