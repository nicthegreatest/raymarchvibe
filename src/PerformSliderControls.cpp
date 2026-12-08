#include "PerformSliderControls.h"

#include <cmath>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace {

std::filesystem::path PerformSliderControlsPrefsPath() {
    const char* configHome = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path root;
    if (configHome != nullptr && configHome[0] != '\0') {
        root = configHome;
    } else {
        const char* home = std::getenv("HOME");
        if (home == nullptr || home[0] == '\0')
            return {};
        root = std::filesystem::path(home) / ".config";
    }
    return root / "RaymarchVibe" / "perform.json";
}

PerformSliderControlsPrefs g_prefs;
bool g_loaded = false;

} // namespace

float ClampMidiSensitivity(float value) {
    if (!std::isfinite(value))
        return 1.0f;
    if (value < kMidiSensitivityMin)
        return kMidiSensitivityMin;
    if (value > kMidiSensitivityMax)
        return kMidiSensitivityMax;
    return value;
}

nlohmann::json PerformSliderControlsPrefs::ToJson() const {
    nlohmann::json object = nlohmann::json::object();
    object["showSliderControls"] = showSliderControls;
    object["midiSensitivity"] = midiSensitivity;
    if (!autoBindStripButtons)
        object["autoBindStripButtons"] = false;
    if (midiKnobLed != kMidiLedCandidateDefault)
        object["midiKnobLed"] = midiKnobLed;
    nlohmann::json actions = nlohmann::json::object();
    if (midiPlay.bound)
        actions["play"] = PlaylistBindToJson(midiPlay);
    if (midiPause.bound)
        actions["pause"] = PlaylistBindToJson(midiPause);
    if (midiRecord.bound)
        actions["record"] = PlaylistBindToJson(midiRecord);
    if (!actions.empty())
        object["midiActions"] = std::move(actions);
    return object;
}

PerformSliderControlsPrefs PerformSliderControlsPrefs::FromJson(const nlohmann::json& value) {
    PerformSliderControlsPrefs prefs;
    if (!value.is_object())
        return prefs;
    try {
        if (value.contains("showSliderControls") && value["showSliderControls"].is_boolean())
            prefs.showSliderControls = value["showSliderControls"].get<bool>();
        if (value.contains("midiSensitivity") && value["midiSensitivity"].is_number())
            prefs.midiSensitivity = ClampMidiSensitivity(value["midiSensitivity"].get<float>());
        if (value.contains("autoBindStripButtons") && value["autoBindStripButtons"].is_boolean())
            prefs.autoBindStripButtons = value["autoBindStripButtons"].get<bool>();
        if (value.contains("midiKnobLed") && value["midiKnobLed"].is_number_integer()) {
            const int candidate = value["midiKnobLed"].get<int>();
            if (candidate >= -1 && candidate < kMidiLedCandidateCount)
                prefs.midiKnobLed = candidate;
        }
        if (value.contains("midiActions") && value["midiActions"].is_object()) {
            const nlohmann::json& actions = value["midiActions"];
            if (actions.contains("play"))
                PlaylistBindFromJson(actions["play"], prefs.midiPlay);
            if (actions.contains("pause"))
                PlaylistBindFromJson(actions["pause"], prefs.midiPause);
            if (actions.contains("record"))
                PlaylistBindFromJson(actions["record"], prefs.midiRecord);
        }
    } catch (const std::exception&) {
        return PerformSliderControlsPrefs{};
    }
    return prefs;
}

PerformSliderControlsLoad LoadPerformSliderControlsPrefs() {
    PerformSliderControlsLoad loaded;
    try {
        const std::filesystem::path path = PerformSliderControlsPrefsPath();
        if (path.empty()) {
            loaded.error = "Perform slider controls: no home directory.";
            return loaded;
        }
        std::error_code existsError;
        const bool present = std::filesystem::exists(path, existsError);
        if (existsError) {
            loaded.error = "Perform slider controls: " + existsError.message();
            return loaded;
        }
        if (!present)
            return loaded;

        std::ifstream input(path);
        if (!input) {
            loaded.error = "Perform slider controls: could not read the file.";
            return loaded;
        }
        const nlohmann::json parsed = nlohmann::json::parse(input, nullptr, false);
        if (parsed.is_discarded()) {
            loaded.error = "Perform slider controls: could not parse the file.";
            return loaded;
        }
        loaded.prefs = PerformSliderControlsPrefs::FromJson(parsed);
    } catch (const std::exception&) {
        loaded = PerformSliderControlsLoad{};
        loaded.error = "Perform slider controls: could not read the file.";
    }
    return loaded;
}

std::string SavePerformSliderControlsPrefs(const PerformSliderControlsPrefs& prefs) {
    try {
        const std::filesystem::path path = PerformSliderControlsPrefsPath();
        if (path.empty())
            return "Perform slider controls: no home directory.";
        std::error_code directoryError;
        std::filesystem::create_directories(path.parent_path(), directoryError);
        if (directoryError)
            return "Perform slider controls: " + directoryError.message();
        std::ofstream output(path, std::ios::trunc);
        if (!output)
            return "Perform slider controls: could not write the file.";
        output << prefs.ToJson().dump(2) << '\n';
        if (!output)
            return "Perform slider controls: could not write the file.";
    } catch (const std::exception&) {
        return "Perform slider controls: could not write the file.";
    }
    return {};
}

PerformSliderControlsLoad ApplyLoadedPerformSliderControlsPrefs() {
    PerformSliderControlsLoad loaded = LoadPerformSliderControlsPrefs();
    g_prefs = loaded.prefs;
    g_loaded = true;
    return loaded;
}

bool ShowPerformSliderControls() {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    return g_prefs.showSliderControls;
}

std::string SetShowPerformSliderControls(bool show) {
    g_prefs.showSliderControls = show;
    g_loaded = true;
    return SavePerformSliderControlsPrefs(g_prefs);
}

float MidiSensitivity() {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    return g_prefs.midiSensitivity;
}

std::string SetMidiSensitivity(float value, bool save) {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    g_prefs.midiSensitivity = ClampMidiSensitivity(value);
    g_loaded = true;
    return save ? SavePerformSliderControlsPrefs(g_prefs) : std::string();
}

bool AutoBindStripButtons() {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    return g_prefs.autoBindStripButtons;
}

std::string SetAutoBindStripButtons(bool on) {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    g_prefs.autoBindStripButtons = on;
    return SavePerformSliderControlsPrefs(g_prefs);
}

int MidiKnobLedCandidate() {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    return g_prefs.midiKnobLed;
}

std::string SetMidiKnobLedCandidate(int candidate) {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    if (candidate < -1 || candidate >= kMidiLedCandidateCount)
        candidate = kMidiLedCandidateDefault;
    g_prefs.midiKnobLed = candidate;
    return SavePerformSliderControlsPrefs(g_prefs);
}

namespace {

PlaylistMidiBind& MidiAppBindRef(PlaylistMidiBind& play, PlaylistMidiBind& pause, PlaylistMidiBind& record, MidiAppAction action) {
    if (action == MidiAppAction::Play)
        return play;
    return action == MidiAppAction::Pause ? pause : record;
}

} // namespace

PlaylistMidiBind GetMidiAppBind(MidiAppAction action) {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    PlaylistMidiBind bind = MidiAppBindRef(g_prefs.midiPlay, g_prefs.midiPause, g_prefs.midiRecord, action);
    bind.ccArmed = true;
    return bind;
}

std::string SetMidiAppBind(MidiAppAction action, const PlaylistMidiBind& bind) {
    if (!g_loaded)
        ApplyLoadedPerformSliderControlsPrefs();
    MidiAppBindRef(g_prefs.midiPlay, g_prefs.midiPause, g_prefs.midiRecord, action) = bind;
    return SavePerformSliderControlsPrefs(g_prefs);
}

std::string SliderControlIndicatorText(SliderControlMarks marks) {
    std::string text;
    if (marks.locked)
        text += "L";
    if (marks.keyBound)
        text += "B";
    if (marks.midiBound)
        text += "M";
    return text;
}

std::string SliderControlIndicatorTooltip(SliderControlMarks marks) {
    std::string text;
    const auto add = [&](const char* line) {
        if (!text.empty())
            text += "\n";
        text += line;
    };
    if (marks.locked)
        add("Locked");
    if (marks.keyBound)
        add("Key bound");
    if (marks.midiBound)
        add("MIDI bound");
    return text;
}
