#pragma once

// Perform-panel slider-button visibility and the compact L/B/M marks shown
// when those buttons are hidden. No GLFW, OpenGL, or ImGui.

#include <nlohmann/json.hpp>

#include <string>

struct PerformSliderControlsPrefs {
    // Hidden by default so the slider row stays clear during a performance.
    bool showSliderControls = false;

    nlohmann::json ToJson() const;
    // Missing keys keep the defaults. A non-object, or a value of the wrong type, is ignored.
    static PerformSliderControlsPrefs FromJson(const nlohmann::json& value);
};

struct PerformSliderControlsLoad {
    PerformSliderControlsPrefs prefs;
    // Empty when the file is missing or readable. A short reason on any IO or parse problem.
    std::string error;
};

// $XDG_CONFIG_HOME/RaymarchVibe/perform.json, or ~/.config/RaymarchVibe/ when
// XDG_CONFIG_HOME is unset. A missing home directory yields defaults and an error string.
// A missing file is not an error. Nothing here throws.
PerformSliderControlsLoad LoadPerformSliderControlsPrefs();
std::string SavePerformSliderControlsPrefs(const PerformSliderControlsPrefs& prefs);

// Applies a load into the process-wide copy used by the Perform panel.
PerformSliderControlsLoad ApplyLoadedPerformSliderControlsPrefs();

bool ShowPerformSliderControls();
// Updates the process-wide copy and writes the file. Returns a save error, or empty on success.
std::string SetShowPerformSliderControls(bool show);

struct SliderControlMarks {
    bool locked = false;
    bool keyBound = false;
    bool midiBound = false;
};

// Compact marks, e.g. "L", "BM", "LBM", or empty when nothing is set.
std::string SliderControlIndicatorText(SliderControlMarks marks);
// One line per mark, or empty when nothing is set.
std::string SliderControlIndicatorTooltip(SliderControlMarks marks);
