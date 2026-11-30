#include "check.h"

#include "SceneDocument.h"
#include "SliderGlide.h"
#include "SliderKeybinds.h"

#include <cmath>
#include <limits>
#include <string>

namespace {

bool Near(float actual, float expected, float tolerance = 1e-5f) {
    return std::fabs(actual - expected) < tolerance;
}

float ExpectedApproach(float displayed, float target, float dt, float tau) {
    return target + (displayed - target) * std::exp(-dt / tau);
}

void GlideZeroIsInstant() {
    const GlideSample small = StepGlide(0.2f, 0.8f, 0.016f, 0.0f, 0.0f, 1.0f);
    CHECK(small.snapped);
    CHECK(small.displayed == 0.8f);

    const GlideSample huge = StepGlide(0.2f, 0.8f, 10.0f, 0.0f, 0.0f, 1.0f);
    CHECK(huge.displayed == 0.8f);

    const GlideSample zeroDt = StepGlide(0.2f, 0.8f, 0.0f, 0.0f, 0.0f, 1.0f);
    CHECK(zeroDt.displayed == 0.8f);

    const float badDt = std::numeric_limits<float>::quiet_NaN();
    const GlideSample nonFinite = StepGlide(0.2f, 0.8f, badDt, 1.0f, 0.0f, 1.0f);
    CHECK(nonFinite.snapped);
    CHECK(nonFinite.displayed == 0.8f);

    const FloatEaseSample instant = AdvanceFloatValue(0.2f, 0.9f, 0.5f, 0.0f, false, 0.0f, 1.0f);
    CHECK(instant.ease == FloatEase::Instant);
    CHECK(instant.displayed == 0.9f);
}

void MidTauApproachesThenSnaps() {
    const float tau = 1.0f;
    const float dt = 0.1f;
    const float start = 0.0f;
    const float target = 1.0f;
    const GlideSample step = StepGlide(start, target, dt, tau, 0.0f, 1.0f);
    const float expected = ExpectedApproach(start, target, dt, tau);
    CHECK(!step.snapped);
    CHECK(Near(step.displayed, expected));
    CHECK(step.displayed > start);
    CHECK(step.displayed < target);

    const float close = target - kGlideSnapEpsilon * 0.25f;
    const GlideSample snapped = StepGlide(close, target, dt, tau, 0.0f, 1.0f);
    CHECK(snapped.snapped);
    CHECK(snapped.displayed == target);
}

void TwoHalfStepsMatchOneStep() {
    // Tolerance is 1e-5 absolute. The closed form is one exp(-dt/tau).
    const float tau = 1.0f;
    const float dt = 0.2f;
    const float start = 0.0f;
    const float target = 1.0f;
    const float minValue = 0.0f;
    const float maxValue = 1.0f;
    const GlideSample full = StepGlide(start, target, dt, tau, minValue, maxValue);
    const GlideSample half = StepGlide(start, target, dt * 0.5f, tau, minValue, maxValue);
    const GlideSample two = StepGlide(half.displayed, target, dt * 0.5f, tau, minValue, maxValue);
    const float expected = ExpectedApproach(start, target, dt, tau);
    CHECK(!full.snapped);
    CHECK(!two.snapped);
    CHECK(Near(full.displayed, expected));
    CHECK(Near(two.displayed, expected));
    CHECK(Near(full.displayed, two.displayed));
}

void PercentMapsOntoTau() {
    CHECK(GlideTauFromPercent(0.0f) == 0.0f);
    CHECK(GlideTauFromPercent(50.0f) == 1.0f);
    CHECK(GlideTauFromPercent(100.0f) == kGlideMaxTauSeconds);
    CHECK(GlideTauFromPercent(-20.0f) == 0.0f);
    CHECK(GlideTauFromPercent(150.0f) == kGlideMaxTauSeconds);
    CHECK(ClampGlidePercent(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
}

void IntegersGlideAsFloatsAndUploadRounded() {
    const float tau = 1.0f;
    const float dt = 0.25f;
    const int target = 80;
    const float start = 10.0f;
    const IntGlideSample step = StepIntGlide(start, target, dt, tau, 0, 100);
    const float expected = ExpectedApproach(start, static_cast<float>(target), dt, tau);
    CHECK(Near(step.displayed, expected));
    CHECK(step.uploaded == RoundGlideInt(expected, 0, 100));
    CHECK(step.uploaded == static_cast<int>(std::lround(expected)));
    CHECK(step.uploaded > 0);
    CHECK(step.uploaded < target);

    const IntGlideSample instant = StepIntGlide(3.2f, 40, 10.0f, 0.0f, 0, 100);
    CHECK(instant.snapped);
    CHECK(instant.displayed == 40.0f);
    CHECK(instant.uploaded == 40);

    const float close = static_cast<float>(target) + kGlideSnapEpsilon * 0.25f;
    const IntGlideSample snapped = StepIntGlide(close, target, 0.01f, tau, 0, 100);
    CHECK(snapped.snapped);
    CHECK(snapped.displayed == static_cast<float>(target));
    CHECK(snapped.uploaded == target);
}

void ClampStaysInsideTheRange() {
    const GlideSample atEnd = StepGlide(1.0f, 1.0f, 0.25f, 1.0f, 0.0f, 1.0f);
    CHECK(atEnd.displayed == 1.0f);

    const GlideSample over = StepGlide(1.4f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
    CHECK(over.displayed == 1.0f);

    const GlideSample under = StepGlide(-1.0f, 0.5f, 0.01f, 1.0f, 0.0f, 1.0f);
    CHECK(under.displayed >= 0.0f);
    CHECK(under.displayed <= 1.0f);

    const GlideSample approaching = StepGlide(0.0f, 1.0f, 0.05f, 1.0f, 0.0f, 1.0f);
    CHECK(approaching.displayed >= 0.0f);
    CHECK(approaching.displayed < 1.0f);

    const IntGlideSample intEnd = StepIntGlide(100.0f, 100, 0.5f, 1.0f, 0, 100);
    CHECK(intEnd.displayed == 100.0f);
    CHECK(intEnd.uploaded == 100);

    const IntGlideSample intOver = StepIntGlide(130.0f, 100, 0.2f, 1.0f, 0, 100);
    CHECK(intOver.displayed <= 100.0f);
    CHECK(intOver.displayed >= 0.0f);
    CHECK(intOver.uploaded <= 100);
    CHECK(intOver.uploaded >= 0);

    const IntGlideSample intUnder = StepIntGlide(-15.0f, 0, 0.1f, 1.0f, 0, 100);
    CHECK(intUnder.displayed >= 0.0f);
    CHECK(intUnder.uploaded >= 0);
    CHECK(intUnder.uploaded <= 100);
}

void SetTargetHonoursTheLock() {
    float target = 1.0f;
    CHECK(!SetTarget(target, 0.2f, true));
    CHECK(target == 1.0f);
    const GlideSample still = StepGlide(0.0f, target, 0.1f, 1.0f, 0.0f, 1.0f);
    CHECK(still.displayed > 0.0f);
    CHECK(still.displayed < target);

    CHECK(SetTarget(target, 0.25f, false));
    CHECK(target == 0.25f);

    int whole = 40;
    CHECK(!SetTarget(whole, 10, true));
    CHECK(whole == 40);
    CHECK(SetTarget(whole, 10, false));
    CHECK(whole == 10);

    float values[3] = {0.1f, 0.2f, 0.3f};
    const float next[3] = {0.4f, 0.5f, 0.6f};
    CHECK(!SetTargetComponents(values, next, 3, true));
    CHECK(values[0] == 0.1f);
    CHECK(values[2] == 0.3f);
    CHECK(SetTargetComponents(values, next, 3, false));
    CHECK(values[1] == 0.5f);
    CHECK(!SetTargetComponents(values, next, 3, false));
}

void KeysRampTheTargetThenOneGlideStep() {
    const float dt = 0.1f;
    const float minValue = 0.0f;
    const float maxValue = 1.0f;
    float target = 0.0f;
    const float displayed = 0.0f;
    const FloatRamp ramp = RampFloat(target, minValue, maxValue, NudgeModifier::None, 1, dt, false, false);
    CHECK(SetTarget(target, ramp.value, false));
    const float rampDelta = (maxValue - minValue) / kRampFullRangeSeconds * dt;
    CHECK(Near(target, rampDelta, 1e-6f));

    const float tau = GlideTauFromPercent(100.0f);
    CHECK(tau == kGlideMaxTauSeconds);
    const GlideSample step = StepGlide(displayed, target, dt, tau, minValue, maxValue);
    const float expected = ExpectedApproach(displayed, target, dt, tau);
    CHECK(Near(step.displayed, expected));
    CHECK(step.displayed > displayed);
    CHECK(step.displayed < target);
    CHECK(Near(target, rampDelta, 1e-6f));
}

void LegacySmoothDoesNotStackWithGlide() {
    const float start = 0.2f;
    const float target = 0.8f;
    const FloatEaseSample slow = AdvanceFloatValue(start, target, 0.016f, 0.0f, true, 0.0f, 1.0f);
    const FloatEaseSample slowOtherDt = AdvanceFloatValue(start, target, 0.5f, 0.0f, true, 0.0f, 1.0f);
    const float legacy = start + (target - start) * kLegacySmoothFactor;
    CHECK(slow.ease == FloatEase::LegacySmooth);
    CHECK(slow.displayed == legacy);
    CHECK(slowOtherDt.displayed == legacy);

    const float tau = 1.0f;
    const float dt = 0.1f;
    const FloatEaseSample global = AdvanceFloatValue(0.0f, 1.0f, dt, tau, true, 0.0f, 1.0f);
    const GlideSample pure = StepGlide(0.0f, 1.0f, dt, tau, 0.0f, 1.0f);
    CHECK(global.ease == FloatEase::GlobalGlide);
    CHECK(Near(global.displayed, pure.displayed, 1e-6f));
    const float stacked = 0.0f + (1.0f - 0.0f) * kLegacySmoothFactor;
    CHECK(std::fabs(global.displayed - stacked) > 0.01f);
}

void SceneGlideField() {
    auto exists = [](const std::string&) { return false; };

    const std::string missing = "{\"effects\":[]}";
    CHECK(ParseSceneText(missing, exists).ok);
    CHECK(ReadSceneGlidePercent(nlohmann::json::parse(missing)) == 0.0f);

    const std::string present = "{\"glide\":40,\"effects\":[]}";
    CHECK(ParseSceneText(present, exists).ok);
    CHECK(ReadSceneGlidePercent(nlohmann::json::parse(present)) == 40.0f);

    const std::string word = "{\n  \"glide\": \"fast\",\n  \"effects\": []\n}";
    CHECK(ParseSceneText(word, exists).ok);
    CHECK(ReadSceneGlidePercent(nlohmann::json::parse(word)) == 0.0f);

    const std::string empty = "{\"glide\":null,\"effects\":[]}";
    CHECK(ParseSceneText(empty, exists).ok);
    CHECK(ReadSceneGlidePercent(nlohmann::json::parse(empty)) == 0.0f);

    const std::string object = "{\"glide\":{\"percent\":40},\"effects\":[]}";
    CHECK(ParseSceneText(object, exists).ok);
    CHECK(ReadSceneGlidePercent(nlohmann::json::parse(object)) == 0.0f);

    nlohmann::json scene;
    WriteSceneGlide(scene, 40.0f);
    CHECK(scene["glide"] == 40.0f);
    CHECK(ReadSceneGlidePercent(scene) == 40.0f);
    WriteSceneGlide(scene, 140.0f);
    CHECK(ReadSceneGlidePercent(scene) == 100.0f);
    WriteSceneGlide(scene, -5.0f);
    CHECK(ReadSceneGlidePercent(scene) == 0.0f);
    CHECK(ReadSceneGlidePercent(nlohmann::json()) == 0.0f);
}

} // namespace

void TestSliderGlide() {
    GlideZeroIsInstant();
    MidTauApproachesThenSnaps();
    TwoHalfStepsMatchOneStep();
    PercentMapsOntoTau();
    IntegersGlideAsFloatsAndUploadRounded();
    ClampStaysInsideTheRange();
    SetTargetHonoursTheLock();
    KeysRampTheTargetThenOneGlideStep();
    LegacySmoothDoesNotStackWithGlide();
    SceneGlideField();
}
