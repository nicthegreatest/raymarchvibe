#include "check.h"

#include "PerformSliderControls.h"

#include <nlohmann/json.hpp>

namespace {

void PrefsDefaultHidden() {
    const PerformSliderControlsPrefs prefs;
    CHECK(!prefs.showSliderControls);
    CHECK(!PerformSliderControlsPrefs::FromJson(nlohmann::json::object()).showSliderControls);
}

void PrefsRoundTrip() {
    PerformSliderControlsPrefs on;
    on.showSliderControls = true;
    CHECK(PerformSliderControlsPrefs::FromJson(on.ToJson()).showSliderControls);

    PerformSliderControlsPrefs off;
    off.showSliderControls = false;
    CHECK(!PerformSliderControlsPrefs::FromJson(off.ToJson()).showSliderControls);
    CHECK(off.ToJson()["showSliderControls"] == false);
}

void PrefsTolerateMissingAndGarbage() {
    nlohmann::json partial = nlohmann::json::object();
    partial["extra"] = true;
    CHECK(!PerformSliderControlsPrefs::FromJson(partial).showSliderControls);

    nlohmann::json garbage = nlohmann::json::object();
    garbage["showSliderControls"] = "yes";
    garbage["extra"] = 1;
    CHECK(!PerformSliderControlsPrefs::FromJson(garbage).showSliderControls);

    CHECK(!PerformSliderControlsPrefs::FromJson(nlohmann::json::array()).showSliderControls);
    CHECK(!PerformSliderControlsPrefs::FromJson(nlohmann::json::parse("{", nullptr, false)).showSliderControls);

    nlohmann::json onlyTrue = nlohmann::json::object();
    onlyTrue["showSliderControls"] = true;
    CHECK(PerformSliderControlsPrefs::FromJson(onlyTrue).showSliderControls);
}

void IndicatorTextAndTooltip() {
    const SliderControlMarks none;
    CHECK(SliderControlIndicatorText(none).empty());
    CHECK(SliderControlIndicatorTooltip(none).empty());

    SliderControlMarks locked;
    locked.locked = true;
    CHECK(SliderControlIndicatorText(locked) == "L");
    CHECK(SliderControlIndicatorTooltip(locked) == "Locked");

    SliderControlMarks keyOnly;
    keyOnly.keyBound = true;
    CHECK(SliderControlIndicatorText(keyOnly) == "B");
    CHECK(SliderControlIndicatorTooltip(keyOnly) == "Key bound");

    SliderControlMarks midiOnly;
    midiOnly.midiBound = true;
    CHECK(SliderControlIndicatorText(midiOnly) == "M");
    CHECK(SliderControlIndicatorTooltip(midiOnly) == "MIDI bound");

    SliderControlMarks all;
    all.locked = true;
    all.keyBound = true;
    all.midiBound = true;
    CHECK(SliderControlIndicatorText(all) == "LBM");
    CHECK(SliderControlIndicatorTooltip(all) == "Locked\nKey bound\nMIDI bound");

    SliderControlMarks lockMidi;
    lockMidi.locked = true;
    lockMidi.midiBound = true;
    CHECK(SliderControlIndicatorText(lockMidi) == "LM");
    CHECK(SliderControlIndicatorTooltip(lockMidi) == "Locked\nMIDI bound");
}

} // namespace

void TestPerformSliderControls() {
    PrefsDefaultHidden();
    PrefsRoundTrip();
    PrefsTolerateMissingAndGarbage();
    IndicatorTextAndTooltip();
}
