#include "PerformSliderControls.h"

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

nlohmann::json PerformSliderControlsPrefs::ToJson() const {
    nlohmann::json object = nlohmann::json::object();
    object["showSliderControls"] = showSliderControls;
    return object;
}

PerformSliderControlsPrefs PerformSliderControlsPrefs::FromJson(const nlohmann::json& value) {
    PerformSliderControlsPrefs prefs;
    if (!value.is_object())
        return prefs;
    try {
        if (value.contains("showSliderControls") && value["showSliderControls"].is_boolean())
            prefs.showSliderControls = value["showSliderControls"].get<bool>();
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
