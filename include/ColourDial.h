#pragma once

// Live colour "dials" for MIDI: hue, brightness and saturation of a colour control, and the
// OKLCH ease Glide uses for colours. Pure maths, no GLFW, OpenGL, ImGui or glm.
//
// The colour is still stored as RGB. A ColourDialState remembers the hue, saturation and
// brightness that produced the RGB, so hue is not lost when brightness reaches black or white
// (or saturation reaches grey), where RGB alone no longer says what the hue was.
//
// Brightness is one axis: 0 is black, 0.5 is the pure colour at the current hue and
// saturation (HSV value 1), 1 is white. Below 0.5 the pure colour is darkened, above it is
// mixed toward white.

#include <array>

inline constexpr float kColourDialSnapEpsilon = 2e-4f;

struct ColourDialState {
    bool valid = false;
    float hue = 0.0f;        // degrees, 0..360 (wraps)
    float saturation = 1.0f; // 0..1
    float brightness = 0.5f; // 0..1
    std::array<float, 3> rgb{}; // the RGB this state was last in step with
};

using ColourRgb = std::array<float, 3>;

// Wraps any finite angle into 0..360. Non-finite becomes 0.
float WrapHueDegrees(float degrees);

// A state read from an RGB colour. `previousHue` is kept when the colour has no hue of its own
// (grey, black or white). Brightness is 0.5 for any colour at full HSV value, because a plain RGB
// colour cannot say whether it was mixed toward white.
ColourDialState ColourDialFromRgb(const ColourRgb& rgb, float previousHue);

// The RGB for the state's hue, saturation and brightness. Clamped to 0..1.
ColourRgb ColourDialToRgb(const ColourDialState& state);

// Brings the state back in step with the colour that is really stored. A state whose RGB still matches
// is kept as it is, so the hue survives black and white. A colour that changed elsewhere (picker, reset,
// sync, a harmony rebuild) is read afresh. Returns true when it was read afresh.
bool SyncColourDial(ColourDialState& state, const ColourRgb& storedRgb);

// Each returns the new RGB and records it in the state. `degrees`, `delta` are additive.
// Hue wraps. Brightness and saturation clamp to 0..1. The Set forms take a 0..1 position
// (an absolute knob or fader): hue maps 0..1 to the full wheel.
ColourRgb ColourDialAddHue(ColourDialState& state, float degrees);
ColourRgb ColourDialSetHueNorm(ColourDialState& state, float norm);
ColourRgb ColourDialAddBrightness(ColourDialState& state, float delta);
ColourRgb ColourDialSetBrightness(ColourDialState& state, float norm);
ColourRgb ColourDialAddSaturation(ColourDialState& state, float delta);
ColourRgb ColourDialSetSaturation(ColourDialState& state, float norm);

// Steps an index round a list of `count`, forward for a positive step and back for a negative one,
// wrapping at both ends. Used for the harmony buttons. A count below 1 gives 0.
int CycleIndex(int current, int step, int count);

// ---- OKLab / OKLCH, for Glide ----
// RGB is treated as sRGB (what the picker shows), converted to linear light for OKLab.
struct Oklch {
    float lightness = 0.0f;
    float chroma = 0.0f;
    float hue = 0.0f; // degrees, 0..360
};

Oklch RgbToOklch(const ColourRgb& rgb);
ColourRgb OklchToRgb(const Oklch& color); // clamped to 0..1

// t = 0 is exactly `from` and t = 1 is exactly `to`. In between, lightness and chroma are linear and the
// hue takes the shortest way round the wheel. A colour with almost no chroma has no hue, so the other
// colour's hue is used.
ColourRgb BlendOklch(const ColourRgb& from, const ColourRgb& to, float t);

// One Glide step: displayed eases toward target by 1 - exp(-dt / tau) in OKLCH. tau <= 0 or a non-finite
// dt snaps to the target. A step that ends within kColourDialSnapEpsilon of the target snaps.
ColourRgb StepColourGlide(const ColourRgb& displayed, const ColourRgb& target, float dt, float tau);
