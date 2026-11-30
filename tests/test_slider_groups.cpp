#include "check.h"

#include "SliderGroups.h"

#include <cmath>
#include <string>
#include <vector>

namespace {

bool Near(float actual, float expected) {
    return std::fabs(actual - expected) < 0.0001f;
}

void ExplicitGroupWins() {
    CHECK(ResolveSliderGroup("u_warp", "Warp Speed", "float", false, false, "Color") == SliderGroup::Colour);
    CHECK(ResolveSliderGroup("u_warp", "Warp Speed", "float", false, false, "COLOR") == SliderGroup::Colour);
    CHECK(ResolveSliderGroup("u_warp", "Warp Speed", "float", false, false, "  colour ") == SliderGroup::Colour);
    CHECK(ResolveSliderGroup("u_warp", "Warp Speed", "float", false, false, "MOTION") == SliderGroup::Motion);
    CHECK(ResolveSliderGroup("u_color", "Color", "vec3", true, true, "Other") == SliderGroup::Other);
    CHECK(ResolveSliderGroup("u_color", "Color", "vec3", true, true, "quality") == SliderGroup::Quality);
}

void UnrecognisedGroupFallsThrough() {
    CHECK(ResolveSliderGroup("u_density", "Lattice Density", "float", false, false, "Lighting") == SliderGroup::Other);
    CHECK(ResolveSliderGroup("u_density", "Lattice Density", "float", false, false, "colors") == SliderGroup::Other);
    CHECK(ResolveSliderGroup("u_warp", "Warp Speed", "float", false, false, "nope") == SliderGroup::Motion);
    CHECK(ResolveSliderGroup("u_warp", "Warp Speed", "float", false, false, "") == SliderGroup::Motion);
}

void HeuristicGroups() {
    CHECK(ResolveSliderGroup("u_tint", "Tint", "vec3", true, false, "") == SliderGroup::Colour);
    CHECK(ResolveSliderGroup("u_palette", "Palette", "vec3", true, true, "") == SliderGroup::Colour);
    CHECK(ResolveSliderGroup("u_warp", "Warp Speed", "float", true, false, "") == SliderGroup::Colour);
    CHECK(ResolveSliderGroup("u_foo", "Warp Speed", "float", false, false, "") == SliderGroup::Motion);
    CHECK(ResolveSliderGroup("u_foo", "Bass Pulse", "float", false, false, "") == SliderGroup::Audio);
    CHECK(ResolveSliderGroup("u_foo", "Max Steps", "int", false, false, "") == SliderGroup::Quality);
    CHECK(ResolveSliderGroup("u_lattice", "Lattice Density", "float", false, false, "") == SliderGroup::Other);
    CHECK(ResolveSliderGroup("u_maxSteps", "Count", "int", false, false, "") == SliderGroup::Quality);
    CHECK(ResolveSliderGroup("u_bassPulse", "Level", "float", false, false, "") == SliderGroup::Audio);
    CHECK(ResolveSliderGroup("u_time", "Time", "float", false, false, "") == SliderGroup::Motion);
    CHECK(ResolveSliderGroup("u_timeout", "Timeout", "float", false, false, "") == SliderGroup::Other);
    CHECK(ResolveSliderGroup("u_samples", "Max Samples", "int", false, false, "") == SliderGroup::Quality);
    CHECK(ResolveSliderGroup("u_amp", "Amp", "float", false, false, "") == SliderGroup::Audio);
    CHECK(ResolveSliderGroup("u_middle", "Middle", "float", false, false, "") == SliderGroup::Other);
    CHECK(ResolveSliderGroup("u_expand", "Expand", "float", false, false, "") == SliderGroup::Other);
    CHECK(ResolveSliderGroup("u_pan", "Pan", "float", false, false, "") == SliderGroup::Motion);
}

void PrecedenceIsColourThenAudioThenMotionThenQuality() {
    // Colour beats Audio.
    CHECK(ResolveSliderGroup("u_foo", "Bass Colour", "float", false, false, "") == SliderGroup::Colour);
    // Audio beats Quality. "samples" contains the letters "amp", and "amp" is a whole token, so this stays Quality when audio words are absent.
    CHECK(ResolveSliderGroup("u_foo", "Bass Steps", "float", false, false, "") == SliderGroup::Audio);
    // Audio beats Motion.
    CHECK(ResolveSliderGroup("u_foo", "Bass Speed", "float", false, false, "") == SliderGroup::Audio);
    // Motion beats Quality.
    CHECK(ResolveSliderGroup("u_foo", "Warp Quality", "float", false, false, "") == SliderGroup::Motion);
}

void EmptyGroupsAreHiddenAndOrderIsKept() {
    const std::vector<SliderGroup> resolved = {
        SliderGroup::Other,
        SliderGroup::Colour,
        SliderGroup::Audio,
        SliderGroup::Colour
    };
    const std::vector<SliderGroup> shown = GroupsWithMembers(resolved);
    CHECK(shown.size() == 3);
    CHECK(shown[0] == SliderGroup::Colour);
    CHECK(shown[1] == SliderGroup::Audio);
    CHECK(shown[2] == SliderGroup::Other);

    const std::vector<size_t> colour = MemberIndices(resolved, SliderGroup::Colour);
    CHECK(colour.size() == 2);
    CHECK(colour[0] == 1);
    CHECK(colour[1] == 3);
    CHECK(MemberIndices(resolved, SliderGroup::Motion).empty());
    CHECK(MemberIndices(resolved, SliderGroup::Quality).empty());
    CHECK(GroupsWithMembers({}).empty());
}

void FloatNudgeUsesOnePercentAndClamps() {
    CHECK(Near(NudgeFloat(0.5f, 0.0f, 1.0f, NudgeModifier::None, 1), 0.51f));
    CHECK(Near(NudgeFloat(0.5f, 0.0f, 1.0f, NudgeModifier::Shift, 1), 0.501f));
    CHECK(Near(NudgeFloat(0.5f, 0.0f, 1.0f, NudgeModifier::Ctrl, 1), 0.6f));

    const float mid = NudgeFloat(0.5f, 0.0f, 1.0f, NudgeModifier::None, 1);
    CHECK(mid > 0.5f);
    CHECK(mid < 1.0f);

    CHECK(Near(NudgeFloat(0.99f, 0.0f, 1.0f, NudgeModifier::None, 1), 1.0f));
    CHECK(Near(NudgeFloat(0.95f, 0.0f, 1.0f, NudgeModifier::Ctrl, 1), 1.0f));
    CHECK(Near(NudgeFloat(0.0f, 0.0f, 1.0f, NudgeModifier::None, -1), 0.0f));
    CHECK(Near(NudgeFloat(1.5f, 0.0f, 1.0f, NudgeModifier::None, 0), 1.5f));
    CHECK(NudgeModifierFromKeys(true, true) == NudgeModifier::Ctrl);
    CHECK(NudgeModifierFromKeys(true, false) == NudgeModifier::Shift);
    CHECK(NudgeModifierFromKeys(false, false) == NudgeModifier::None);
}

void IntNudgeStepsByOneOrTen() {
    CHECK(NudgeInt(50, 0, 100, NudgeModifier::None, 1) == 51);
    CHECK(NudgeInt(50, 0, 100, NudgeModifier::Shift, 1) == 51);
    CHECK(NudgeInt(50, 0, 100, NudgeModifier::Ctrl, 1) == 60);
    CHECK(NudgeInt(50, 0, 100, NudgeModifier::None, -1) == 49);
    CHECK(NudgeInt(95, 0, 100, NudgeModifier::Ctrl, 1) == 100);
    CHECK(NudgeInt(3, 0, 100, NudgeModifier::Ctrl, -1) == 0);
    CHECK(NudgeInt(50, 0, 100, NudgeModifier::Ctrl, 0) == 50);
}

void VecComponentsAndBool() {
    float one[3] = {0.5f, 0.5f, 0.5f};
    NudgeFloatComponents(one, 3, 1, 0.0f, 1.0f, NudgeModifier::None, 1);
    CHECK(Near(one[0], 0.5f));
    CHECK(Near(one[1], 0.51f));
    CHECK(Near(one[2], 0.5f));

    float both[2] = {0.99f, 0.5f};
    NudgeFloatComponents(both, 2, -1, 0.0f, 1.0f, NudgeModifier::None, 1);
    CHECK(Near(both[0], 1.0f));
    CHECK(Near(both[1], 0.51f));

    CHECK(NudgeBool(false, 1));
    CHECK(!NudgeBool(true, -1));
    CHECK(!NudgeBool(false, 0));
    CHECK(WheelNotches(1.0f) == 1);
    CHECK(WheelNotches(-1.0f) == -1);
    CHECK(WheelNotches(0.0f) == 0);
}

void LockAndResetHelpers() {
    SliderLockSet locks;
    CHECK(!locks.IsLocked(1, "u_speed"));
    locks.SetLocked(1, "u_speed", true);
    CHECK(locks.IsLocked(1, "u_speed"));
    CHECK(!locks.IsLocked(2, "u_speed"));
    CHECK(!locks.IsLocked(1, "u_other"));
    CHECK(!locks.Toggle(1, "u_speed"));
    CHECK(!locks.IsLocked(1, "u_speed"));
    CHECK(locks.Toggle(1, "u_speed"));

    locks.SetLocked(1, "u_a", true);
    locks.SetLocked(1, "u_b", true);
    locks.SetLocked(2, "u_b", true);
    locks.Retain(1, {"u_a"});
    CHECK(locks.IsLocked(1, "u_a"));
    CHECK(!locks.IsLocked(1, "u_b"));
    CHECK(locks.IsLocked(2, "u_b"));

    SliderValueState live;
    live.fValue = 0.8f;
    live.fCurrentValue = 0.2f;
    live.iValue = 40;
    live.bValue = true;
    live.v3[0] = 1.0f;
    live.paletteMode = 2;
    live.harmony = 3;
    live.gradientMode = true;

    SliderValueState declared;
    declared.fValue = 0.25f;
    declared.fCurrentValue = 0.25f;
    declared.iValue = 5;
    declared.bValue = false;
    declared.v3[0] = 0.1f;
    declared.v3[1] = 0.2f;
    declared.v3[2] = 0.3f;
    declared.paletteMode = 1;
    declared.harmony = 0;
    declared.gradientMode = false;

    ApplyDeclaredSliderValue(live, declared);
    CHECK(Near(live.fValue, 0.25f));
    CHECK(Near(live.fCurrentValue, 0.25f));
    CHECK(live.iValue == 5);
    CHECK(!live.bValue);
    CHECK(Near(live.v3[0], 0.1f));
    CHECK(Near(live.v3[1], 0.2f));
    CHECK(Near(live.v3[2], 0.3f));
    CHECK(live.paletteMode == 1);
    CHECK(live.harmony == 0);
    CHECK(!live.gradientMode);
}

} // namespace

void TestSliderGroups() {
    ExplicitGroupWins();
    UnrecognisedGroupFallsThrough();
    HeuristicGroups();
    PrecedenceIsColourThenAudioThenMotionThenQuality();
    EmptyGroupsAreHiddenAndOrderIsKept();
    FloatNudgeUsesOnePercentAndClamps();
    IntNudgeStepsByOneOrTen();
    VecComponentsAndBool();
    LockAndResetHelpers();
}
