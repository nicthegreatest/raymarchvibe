#include "ColourDial.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kPi = 3.14159265358979323846f;

float Clamp01(float value) {
    if (!std::isfinite(value))
        return 0.0f;
    return std::min(1.0f, std::max(0.0f, value));
}

ColourRgb HsvToRgb(float hue, float saturation, float value) {
    const float h = WrapHueDegrees(hue) / 60.0f;
    const int sector = static_cast<int>(std::floor(h)) % 6;
    const float f = h - std::floor(h);
    const float p = value * (1.0f - saturation);
    const float q = value * (1.0f - saturation * f);
    const float t = value * (1.0f - saturation * (1.0f - f));
    switch (sector) {
    case 0: return {value, t, p};
    case 1: return {q, value, p};
    case 2: return {p, value, t};
    case 3: return {p, q, value};
    case 4: return {t, p, value};
    default: return {value, p, q};
    }
}

// hue (degrees), saturation, value
std::array<float, 3> RgbToHsv(const ColourRgb& rgb) {
    const float high = std::max(rgb[0], std::max(rgb[1], rgb[2]));
    const float low = std::min(rgb[0], std::min(rgb[1], rgb[2]));
    const float span = high - low;
    float hue = 0.0f;
    if (span > 1e-6f) {
        if (high == rgb[0])
            hue = 60.0f * std::fmod((rgb[1] - rgb[2]) / span, 6.0f);
        else if (high == rgb[1])
            hue = 60.0f * ((rgb[2] - rgb[0]) / span + 2.0f);
        else
            hue = 60.0f * ((rgb[0] - rgb[1]) / span + 4.0f);
    }
    const float saturation = high > 1e-6f ? span / high : 0.0f;
    return {WrapHueDegrees(hue), saturation, high};
}

float ToLinear(float value) {
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

float FromLinear(float value) {
    const float clamped = Clamp01(value);
    return clamped <= 0.0031308f ? clamped * 12.92f : 1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f;
}

} // namespace

float WrapHueDegrees(float degrees) {
    if (!std::isfinite(degrees))
        return 0.0f;
    float wrapped = std::fmod(degrees, 360.0f);
    if (wrapped < 0.0f)
        wrapped += 360.0f;
    // fmod of a tiny negative can land on exactly 360 after the add.
    if (wrapped >= 360.0f)
        wrapped = 0.0f;
    return wrapped;
}

ColourDialState ColourDialFromRgb(const ColourRgb& rgb, float previousHue) {
    ColourRgb clamped = {Clamp01(rgb[0]), Clamp01(rgb[1]), Clamp01(rgb[2])};
    const std::array<float, 3> hsv = RgbToHsv(clamped);
    ColourDialState state;
    state.valid = true;
    // Below this the colour has no usable hue (black, grey), so the last one is kept.
    const bool hasHue = hsv[1] > 1e-4f && hsv[2] > 1e-4f;
    state.hue = hasHue ? hsv[0] : WrapHueDegrees(previousHue);
    // A grey keeps the saturation it has. Pure black has none to read, so it stays at full.
    state.saturation = hsv[2] > 1e-4f ? hsv[1] : 1.0f;
    state.brightness = hsv[2] >= 1.0f - 1e-4f ? 0.5f : hsv[2] * 0.5f;
    state.rgb = clamped;
    return state;
}

ColourRgb ColourDialToRgb(const ColourDialState& state) {
    const float saturation = Clamp01(state.saturation);
    const float brightness = Clamp01(state.brightness);
    const ColourRgb pure = HsvToRgb(state.hue, saturation, 1.0f);
    ColourRgb out;
    for (int index = 0; index < 3; ++index) {
        const float channel = pure[static_cast<size_t>(index)];
        const float value = brightness <= 0.5f
            ? channel * (brightness * 2.0f)
            : channel + (1.0f - channel) * ((brightness - 0.5f) * 2.0f);
        out[static_cast<size_t>(index)] = Clamp01(value);
    }
    return out;
}

bool SyncColourDial(ColourDialState& state, const ColourRgb& storedRgb) {
    if (state.valid) {
        bool same = true;
        for (size_t index = 0; index < 3; ++index)
            same = same && std::fabs(state.rgb[index] - storedRgb[index]) <= 1e-5f;
        if (same)
            return false;
    }
    state = ColourDialFromRgb(storedRgb, state.valid ? state.hue : 0.0f);
    return true;
}

namespace {
ColourRgb Commit(ColourDialState& state) {
    state.rgb = ColourDialToRgb(state);
    state.valid = true;
    return state.rgb;
}
} // namespace

ColourRgb ColourDialAddHue(ColourDialState& state, float degrees) {
    state.hue = WrapHueDegrees(state.hue + (std::isfinite(degrees) ? degrees : 0.0f));
    return Commit(state);
}

ColourRgb ColourDialSetHueNorm(ColourDialState& state, float norm) {
    state.hue = Clamp01(norm) * 360.0f;
    if (state.hue >= 360.0f)
        state.hue = 0.0f; // the top of the wheel is the same colour as the bottom
    return Commit(state);
}

ColourRgb ColourDialAddBrightness(ColourDialState& state, float delta) {
    state.brightness = Clamp01(state.brightness + (std::isfinite(delta) ? delta : 0.0f));
    return Commit(state);
}

ColourRgb ColourDialSetBrightness(ColourDialState& state, float norm) {
    state.brightness = Clamp01(norm);
    return Commit(state);
}

ColourRgb ColourDialAddSaturation(ColourDialState& state, float delta) {
    state.saturation = Clamp01(state.saturation + (std::isfinite(delta) ? delta : 0.0f));
    return Commit(state);
}

ColourRgb ColourDialSetSaturation(ColourDialState& state, float norm) {
    state.saturation = Clamp01(norm);
    return Commit(state);
}

Oklch RgbToOklch(const ColourRgb& rgb) {
    const float r = ToLinear(Clamp01(rgb[0]));
    const float g = ToLinear(Clamp01(rgb[1]));
    const float b = ToLinear(Clamp01(rgb[2]));
    const float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
    const float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
    const float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
    const float lightness = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
    const float a = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
    const float bb = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
    Oklch out;
    out.lightness = lightness;
    out.chroma = std::sqrt(a * a + bb * bb);
    out.hue = WrapHueDegrees(std::atan2(bb, a) * 180.0f / kPi);
    return out;
}

ColourRgb OklchToRgb(const Oklch& color) {
    const float radians = color.hue * kPi / 180.0f;
    const float a = color.chroma * std::cos(radians);
    const float b = color.chroma * std::sin(radians);
    const float l = color.lightness + 0.3963377774f * a + 0.2158037573f * b;
    const float m = color.lightness - 0.1055613458f * a - 0.0638541728f * b;
    const float s = color.lightness - 0.0894841775f * a - 1.2914855480f * b;
    const float l3 = l * l * l;
    const float m3 = m * m * m;
    const float s3 = s * s * s;
    const float r = 4.0767416621f * l3 - 3.3077115913f * m3 + 0.2309699292f * s3;
    const float g = -1.2684380046f * l3 + 2.6097574011f * m3 - 0.3413193965f * s3;
    const float bl = -0.0041960863f * l3 - 0.7034186147f * m3 + 1.7076147010f * s3;
    return {FromLinear(r), FromLinear(g), FromLinear(bl)};
}

ColourRgb BlendOklch(const ColourRgb& from, const ColourRgb& to, float t) {
    if (!(t > 0.0f))
        return from;
    if (t >= 1.0f)
        return to;
    const Oklch a = RgbToOklch(from);
    const Oklch b = RgbToOklch(to);
    constexpr float kNoHue = 1e-3f;
    float hueA = a.hue;
    float hueB = b.hue;
    if (a.chroma < kNoHue)
        hueA = hueB;
    else if (b.chroma < kNoHue)
        hueB = hueA;
    // The shortest way round: a difference in -180..180.
    float delta = std::fmod(hueB - hueA + 540.0f, 360.0f) - 180.0f;
    Oklch out;
    out.lightness = a.lightness + (b.lightness - a.lightness) * t;
    out.chroma = a.chroma + (b.chroma - a.chroma) * t;
    out.hue = WrapHueDegrees(hueA + delta * t);
    return OklchToRgb(out);
}

ColourRgb StepColourGlide(const ColourRgb& displayed, const ColourRgb& target, float dt, float tau) {
    if (!(tau > 0.0f) || !std::isfinite(dt) || !std::isfinite(tau))
        return target;
    const float amount = 1.0f - std::exp(-std::max(0.0f, dt) / tau);
    const ColourRgb next = BlendOklch(displayed, target, amount);
    float worst = 0.0f;
    for (size_t index = 0; index < 3; ++index)
        worst = std::max(worst, std::fabs(next[index] - target[index]));
    return worst <= kColourDialSnapEpsilon ? target : next;
}

int CycleIndex(int current, int step, int count) {
    if (count < 1)
        return 0;
    int next = (current + step) % count;
    if (next < 0)
        next += count;
    return next;
}
