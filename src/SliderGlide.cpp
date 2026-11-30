#include "SliderGlide.h"

#include <cmath>
#include <limits>

namespace {

float ClampToRange(float value, float minValue, float maxValue) {
    if (!(maxValue >= minValue) || !std::isfinite(minValue) || !std::isfinite(maxValue))
        return std::isfinite(value) ? value : 0.0f;
    if (!std::isfinite(value))
        return minValue;
    if (value < minValue)
        return minValue;
    if (value > maxValue)
        return maxValue;
    return value;
}

} // namespace

float ClampGlidePercent(float percent) {
    if (!std::isfinite(percent) || percent <= 0.0f)
        return 0.0f;
    if (percent >= 100.0f)
        return 100.0f;
    return percent;
}

float GlideTauFromPercent(float percent) {
    return (ClampGlidePercent(percent) / 100.0f) * kGlideMaxTauSeconds;
}

GlideSample StepGlide(float displayed, float target, float dt, float tau, float minValue, float maxValue) {
    GlideSample sample;
    const bool instant = !(tau > 0.0f) || !std::isfinite(dt) || !std::isfinite(displayed) || !std::isfinite(target);
    if (instant) {
        sample.displayed = target;
        sample.snapped = true;
    } else {
        sample.displayed = target + (displayed - target) * std::exp(-dt / tau);
        if (!std::isfinite(sample.displayed) || std::fabs(sample.displayed - target) <= kGlideSnapEpsilon) {
            sample.displayed = target;
            sample.snapped = true;
        }
    }
    sample.displayed = ClampToRange(sample.displayed, minValue, maxValue);
    return sample;
}

int RoundGlideInt(float displayed, int minValue, int maxValue) {
    if (!std::isfinite(displayed))
        displayed = 0.0f;
    const float intMin = static_cast<float>(std::numeric_limits<int>::min());
    const float intMax = static_cast<float>(std::numeric_limits<int>::max());
    if (displayed > intMax)
        displayed = intMax;
    if (displayed < intMin)
        displayed = intMin;
    long rounded = std::lround(displayed);
    if (maxValue >= minValue) {
        if (rounded < static_cast<long>(minValue))
            rounded = minValue;
        if (rounded > static_cast<long>(maxValue))
            rounded = maxValue;
    }
    return static_cast<int>(rounded);
}

IntGlideSample StepIntGlide(float displayed, int target, float dt, float tau, int minValue, int maxValue) {
    const float low = static_cast<float>(minValue);
    const float high = static_cast<float>(maxValue);
    const GlideSample stepped = StepGlide(displayed, static_cast<float>(target), dt, tau, low, high);
    IntGlideSample sample;
    sample.displayed = stepped.displayed;
    sample.snapped = stepped.snapped;
    sample.uploaded = RoundGlideInt(sample.displayed, minValue, maxValue);
    return sample;
}

bool SetTarget(float& target, float next, bool locked) {
    if (locked)
        return false;
    target = next;
    return true;
}

bool SetTarget(int& target, int next, bool locked) {
    if (locked)
        return false;
    target = next;
    return true;
}

bool SetTargetComponents(float* values, const float* next, int count, bool locked) {
    if (locked || values == nullptr || next == nullptr || count <= 0)
        return false;
    bool wrote = false;
    for (int index = 0; index < count; ++index) {
        if (values[index] != next[index]) {
            values[index] = next[index];
            wrote = true;
        }
    }
    return wrote;
}

FloatEase SelectFloatEase(float tau, bool legacySmooth) {
    if (tau > 0.0f && std::isfinite(tau))
        return FloatEase::GlobalGlide;
    if (legacySmooth)
        return FloatEase::LegacySmooth;
    return FloatEase::Instant;
}

FloatEaseSample AdvanceFloatValue(float displayed, float target, float dt, float tau, bool legacySmooth,
    float minValue, float maxValue) {
    FloatEaseSample sample;
    sample.ease = SelectFloatEase(tau, legacySmooth);
    if (sample.ease == FloatEase::LegacySmooth) {
        sample.displayed = displayed + (target - displayed) * kLegacySmoothFactor;
        return sample;
    }
    if (sample.ease == FloatEase::Instant) {
        sample.displayed = target;
        return sample;
    }
    sample.displayed = StepGlide(displayed, target, dt, tau, minValue, maxValue).displayed;
    return sample;
}

float ReadSceneGlidePercent(const nlohmann::json& scene) {
    if (!scene.is_object() || !scene.contains("glide"))
        return 0.0f;
    const nlohmann::json& field = scene["glide"];
    if (!field.is_number())
        return 0.0f;
    const double number = field.get<double>();
    if (!std::isfinite(number))
        return 0.0f;
    return ClampGlidePercent(static_cast<float>(number));
}

void WriteSceneGlide(nlohmann::json& scene, float percent) {
    if (!scene.is_object() && !scene.is_null())
        return;
    scene["glide"] = ClampGlidePercent(percent);
}
