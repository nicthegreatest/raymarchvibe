#pragma once

// Perform-panel slider-button visibility and the compact L/B/M marks shown
// when those buttons are hidden. No GLFW, OpenGL, or ImGui.

#include "Playlist.h"

#include <nlohmann/json.hpp>

#include <string>

inline constexpr float kMidiSensitivityMin = 0.1f;
inline constexpr float kMidiSensitivityMax = 10.0f;
// Non-finite becomes 1.0. Otherwise clamped.
float ClampMidiSensitivity(float value);

struct PerformSliderControlsPrefs {
    // Hidden by default so the slider row stays clear during a performance.
    bool showSliderControls = false;
    // How far a relative MIDI knob moves a slider per step. 1.0 is a hundredth of
    // the range. Kept within kMidiSensitivityMin..kMidiSensitivityMax.
    float midiSensitivity = 1.0f;
    // Global MIDI buttons for the app. Next and Prev are the playlist's own binds, saved
    // with the scene, so they are not here.
    // A press of a strip's knob or fader binds the strip's M, S, R and select buttons too.
    bool autoBindStripButtons = true;
    // Which message lights the LED under a bound strip's knob: an index into the LED
    // candidates in MidiMap.h, or -1 for none.
    int midiKnobLed = kMidiLedCandidateDefault;
    PlaylistMidiBind midiPlay;
    PlaylistMidiBind midiPause;
    PlaylistMidiBind midiRecord;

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

// Process-wide copy. SetMidiSensitivity clamps it, and writes perform.json when `save`
// is true (a drag stores to memory each frame and saves once on release).
// Returns a save error, or empty.
float MidiSensitivity();
std::string SetMidiSensitivity(float value, bool save);

bool AutoBindStripButtons();
// Update the process-wide copy and write perform.json. Return a save error, or empty.
std::string SetAutoBindStripButtons(bool on);
int MidiKnobLedCandidate();
std::string SetMidiKnobLedCandidate(int candidate);

enum class MidiAppAction { Play, Pause, Record };

// The saved bind, with its CC debounce state reset. Set saves perform.json and returns a save error, or empty.
PlaylistMidiBind GetMidiAppBind(MidiAppAction action);
std::string SetMidiAppBind(MidiAppAction action, const PlaylistMidiBind& bind);

struct SliderControlMarks {
    bool locked = false;
    bool keyBound = false;
    bool midiBound = false;
};

// Compact marks, e.g. "L", "BM", "LBM", or empty when nothing is set.
std::string SliderControlIndicatorText(SliderControlMarks marks);
// One line per mark, or empty when nothing is set.
std::string SliderControlIndicatorTooltip(SliderControlMarks marks);
