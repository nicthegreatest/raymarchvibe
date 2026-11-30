#pragma once

// Perform-panel glide. No GLFW, OpenGL, or ImGui.
//
// Each slider has a target and a displayed value. Drag, wheel, hold-to-ramp keys,
// reset, and (later) MIDI write the target through SetTarget. Once per frame the
// displayed value eases toward that target. Keys ramp the target with the existing
// rate maths and are not smoothed again.
//
// tau == 0, or a non-finite dt, snaps displayed to the target. A per-uniform
// "smooth" flag is a different ease (kLegacySmoothFactor per frame). It runs only
// when Glide's tau is 0. When tau > 0, Glide owns the value and that step does not
// also run.

#include <nlohmann/json.hpp>

inline constexpr float kGlideMaxTauSeconds = 2.0f;
inline constexpr float kGlideSnapEpsilon = 1e-5f;
// The pre-existing per-frame float ease. Not used while Glide's tau is above 0.
inline constexpr float kLegacySmoothFactor = 0.05f;

// 0..100. Non-finite or below 0 becomes 0. Above 100 becomes 100.
float ClampGlidePercent(float percent);

// 0% -> 0 s (instant). 50% -> 1 s. 100% -> 2 s.
float GlideTauFromPercent(float percent);

struct GlideSample {
    float displayed = 0.0f;
    // True when the step set displayed to the target before the range clamp.
    bool snapped = false;
};

// displayed = target + (displayed - target) * exp(-dt / tau), then snap, then clamp.
// An inverted or non-finite range is not clamped.
GlideSample StepGlide(float displayed, float target, float dt, float tau, float minValue, float maxValue);

struct IntGlideSample {
    float displayed = 0.0f;
    int uploaded = 0;
    bool snapped = false;
};

// Glides a float, then uploads round(displayed) clamped to the int range.
IntGlideSample StepIntGlide(float displayed, int target, float dt, float tau, int minValue, int maxValue);

int RoundGlideInt(float displayed, int minValue, int maxValue);

// Locked leaves `target` unchanged and returns false. Does not touch a displayed value.
// Reset passes locked=false so a locked slider still accepts its declared default.
bool SetTarget(float& target, float next, bool locked);
bool SetTarget(int& target, int next, bool locked);

// Copies `count` components. Locked copies none. Returns false when nothing is written.
bool SetTargetComponents(float* values, const float* next, int count, bool locked);

enum class FloatEase {
    Instant,
    LegacySmooth,
    GlobalGlide
};

// tau > 0 is GlobalGlide even when legacySmooth is set, so the two eases do not stack.
FloatEase SelectFloatEase(float tau, bool legacySmooth);

struct FloatEaseSample {
    float displayed = 0.0f;
    FloatEase ease = FloatEase::Instant;
};

// LegacySmooth ignores dt and does not clamp. Instant assigns the target and does not clamp.
// GlobalGlide is StepGlide.
FloatEaseSample AdvanceFloatValue(float displayed, float target, float dt, float tau, bool legacySmooth,
    float minValue, float maxValue);

// Top-level scene field "glide" is the 0–100 amount. Missing, non-numeric, or non-finite
// reads as 0. Does not throw. A number outside 0–100 is clamped.
float ReadSceneGlidePercent(const nlohmann::json& scene);
void WriteSceneGlide(nlohmann::json& scene, float percent);
