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

void MidiSensitivityDefaultsAndClamps() {
    CHECK(PerformSliderControlsPrefs{}.midiSensitivity == 1.0f);
    // An older perform.json has no key and keeps 1.0.
    CHECK(PerformSliderControlsPrefs::FromJson(nlohmann::json::object()).midiSensitivity == 1.0f);
    PerformSliderControlsPrefs prefs;
    prefs.midiSensitivity = 2.5f;
    CHECK(PerformSliderControlsPrefs::FromJson(prefs.ToJson()).midiSensitivity == 2.5f);
    CHECK(PerformSliderControlsPrefs::FromJson(nlohmann::json{{"midiSensitivity", 99}}).midiSensitivity == kMidiSensitivityMax);
    CHECK(PerformSliderControlsPrefs::FromJson(nlohmann::json{{"midiSensitivity", -4}}).midiSensitivity == kMidiSensitivityMin);
    CHECK(PerformSliderControlsPrefs::FromJson(nlohmann::json{{"midiSensitivity", "fast"}}).midiSensitivity == 1.0f);
    CHECK(ClampMidiSensitivity(0.0f / 0.0f) == 1.0f);
}

void MidiActionBindsSaveAndOldFilesLoad() {
    // An older perform.json has none of them.
    const PerformSliderControlsPrefs none = PerformSliderControlsPrefs::FromJson(nlohmann::json{{"showSliderControls", true}});
    CHECK(!none.midiPlay.bound && !none.midiPause.bound && !none.midiRecord.bound);
    CHECK(!PerformSliderControlsPrefs{}.ToJson().contains("midiActions"));

    PerformSliderControlsPrefs prefs;
    PlaylistMidiBind play;
    play.bound = true;
    play.note = true;
    play.channel = 1;
    play.number = 94;
    prefs.midiPlay = play;
    PlaylistMidiBind record;
    record.bound = true;
    record.channel = 2;
    record.number = 7;
    prefs.midiRecord = record;
    const nlohmann::json saved = prefs.ToJson();
    CHECK(saved["midiActions"]["play"]["note"] == 94);
    CHECK(!saved["midiActions"].contains("pause"));
    const PerformSliderControlsPrefs back = PerformSliderControlsPrefs::FromJson(saved);
    CHECK(back.midiPlay.bound && back.midiPlay.note && back.midiPlay.number == 94);
    CHECK(back.midiRecord.bound && !back.midiRecord.note && back.midiRecord.channel == 2 && back.midiRecord.number == 7);
    CHECK(!back.midiPause.bound);
    // A bad entry is unbound, and the others still load.
    const PerformSliderControlsPrefs odd = PerformSliderControlsPrefs::FromJson(
        nlohmann::json{{"midiActions", {{"play", {{"channel", 99}, {"note", 1}}}, {"pause", 4}, {"record", {{"channel", 1}, {"cc", 5}}}}}});
    CHECK(!odd.midiPlay.bound && !odd.midiPause.bound && odd.midiRecord.bound);
}

void StripPrefsRoundTripAndOldFilesLoad() {
    const PerformSliderControlsPrefs fresh = PerformSliderControlsPrefs::FromJson(nlohmann::json{{"showSliderControls", true}});
    CHECK(fresh.autoBindStripButtons && fresh.midiKnobLed == kMidiLedCandidateDefault);
    const nlohmann::json defaults = PerformSliderControlsPrefs{}.ToJson();
    CHECK(!defaults.contains("autoBindStripButtons") && !defaults.contains("midiKnobLed"));

    PerformSliderControlsPrefs prefs;
    prefs.autoBindStripButtons = false;
    prefs.midiKnobLed = 3;
    const PerformSliderControlsPrefs back = PerformSliderControlsPrefs::FromJson(prefs.ToJson());
    CHECK(!back.autoBindStripButtons && back.midiKnobLed == 3);
    prefs.midiKnobLed = -1; // None
    CHECK(PerformSliderControlsPrefs::FromJson(prefs.ToJson()).midiKnobLed == -1);
    // Out of range or the wrong type keeps the default.
    const PerformSliderControlsPrefs odd = PerformSliderControlsPrefs::FromJson(
        nlohmann::json{{"autoBindStripButtons", "no"}, {"midiKnobLed", 99}});
    CHECK(odd.autoBindStripButtons && odd.midiKnobLed == kMidiLedCandidateDefault);
}

} // namespace

void TestPerformSliderControls() {
    StripPrefsRoundTripAndOldFilesLoad();
    MidiActionBindsSaveAndOldFilesLoad();
    MidiSensitivityDefaultsAndClamps();
    PrefsDefaultHidden();
    PrefsRoundTrip();
    PrefsTolerateMissingAndGarbage();
    IndicatorTextAndTooltip();
}
