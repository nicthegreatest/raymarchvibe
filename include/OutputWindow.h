#pragma once

// Projector output: monitor labels, aspect fit, which display a window is on,
// and the saved settings. No GLFW, OpenGL, or ImGui. The app owns the window itself.

#include "PerformLayout.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

// A connected display. refreshHz is 0 when the mode did not report one.
// An empty name means the platform gave no name (treat it as "Display N").
struct MonitorInfo {
    std::string name;
    int width = 0;
    int height = 0;
    int refreshHz = 0;
};

// Show the picture in a movable window, not fullscreen on a monitor.
inline constexpr int kOutputWindowed = -1;

// A display rectangle in screen pixels. The same units as a window position.
struct MonitorRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

struct OutputWindowSettings {
    std::string displayName;
    bool open = false;
    // Windowed is the safe default: a missing file must not cover the desktop.
    bool windowed = true;

    nlohmann::json ToJson() const;
    // Missing keys keep the defaults. A non-object, or a value of the wrong type, is ignored.
    static OutputWindowSettings FromJson(const nlohmann::json& value);
};

struct OutputSettingsLoad {
    OutputWindowSettings settings;
    // Empty when the file is missing or readable. A short reason on any IO or parse problem.
    std::string error;
};

// "HDMI-2  1920x1080". A null or empty name becomes "Display N" using displayNumber.
// A non-positive width or height leaves the size off, so a bad mode is not "0x0".
std::string MonitorLabel(const char* name, int width, int height, int displayNumber);

// Centre sourceW x sourceH in the destination. Integer pixels, bottom-left origin.
// A non-positive source or destination is an empty rect at (0, 0).
// This is FitViewportPreserveAspect for a destination that starts at the origin.
ViewportFit FitOutputFrame(int sourceW, int sourceH, int destW, int destH);

// The saved monitor if its name is in the list. Otherwise the first monitor that
// is not mainMonitorIndex. Otherwise kOutputWindowed. An empty saved name is not a match.
int ChooseOutputMonitor(const std::string& savedName,
                        const std::vector<MonitorInfo>& monitors,
                        int mainMonitorIndex);

// Fullscreen on the only connected monitor would cover the app. That choice becomes
// kOutputWindowed. A chosen monitor on a machine with two or more displays is unchanged.
int OutputMonitorAvoidingMainPanel(int chosenIndex, int monitorCount, int mainMonitorIndex);

// ChooseOutputMonitor, then OutputMonitorAvoidingMainPanel.
int ResolveOutputMonitor(const std::string& savedName,
                         const std::vector<MonitorInfo>& monitors,
                         int mainMonitorIndex);

// The monitor's index if that name is still connected. Otherwise kOutputWindowed
// (including an empty name). The caller must not keep using a disconnected display.
int OutputMonitorAfterDisconnect(const std::string& displayName,
                                 const std::vector<MonitorInfo>& monitors);

// An explicit Fullscreen Borderless request (the output window's right-click
// menu). The window's current monitor wins, then a still-connected saved
// monitor, then the primary display (index 0). This may be the same monitor
// as the main window: the user asked for it and can return to Windowed
// from that menu. An empty list is kOutputWindowed.
int ResolveExplicitFullscreenMonitor(int windowMonitorIndex,
                                     int savedMonitorIndex,
                                     int monitorCount);

// Index of the first rect that contains the point. A non-positive width or height
// contains nothing. The far edges are exclusive so a shared border belongs to the
// next monitor. kOutputWindowed when none match.
int MonitorIndexContainingPoint(int centreX, int centreY, const std::vector<MonitorRect>& rects);

// Centre of the window, then MonitorIndexContainingPoint. A non-positive window
// size is kOutputWindowed. Wayland often reports a dragged window at (0, 0), so
// that origin is not trusted and fallbackIndex is returned instead.
int MonitorIndexForWindow(int windowX, int windowY, int windowW, int windowH,
                          const std::vector<MonitorRect>& rects, int fallbackIndex);

// Right-click menu on the output picture. Top-left origin, same space as the cursor.
enum class OutputMenuHit {
    Outside,
    Fullscreen,
    Windowed,
};

enum class OutputMenuEvent {
    RightPress,
    LeftPress,
    Escape,
};

enum class OutputMenuAction {
    None,
    CloseWindow,
    MakeFullscreen,
    MakeWindowed,
};

struct OutputMenuState {
    bool open = false;
};

struct OutputMenuLayout {
    int x = 0;
    int y = 0;
    int width = 0;
    int itemHeight = 0;
};

struct OutputMenuResult {
    OutputMenuState state;
    OutputMenuAction action = OutputMenuAction::None;
};

// Puts the two-item panel at the cursor, shifted so it stays inside the view
// when the view is at least as large as the panel.
OutputMenuLayout PlaceOutputMenu(int cursorX, int cursorY, int viewW, int viewH,
                                 int menuWidth, int itemHeight);

// Far edges are exclusive. A non-positive width or item height hits nothing.
OutputMenuHit HitOutputMenu(int x, int y, OutputMenuLayout layout);

// Right-click opens the menu. Escape or a click outside, while it is open, only
// closes it. Picking the mode that is already current only closes it. Escape
// while it is closed asks the caller to close the window.
OutputMenuResult ApplyOutputMenuEvent(OutputMenuState state, bool windowed,
                                      OutputMenuEvent event, OutputMenuHit hit);

// $XDG_CONFIG_HOME/RaymarchVibe/output_window.json, or ~/.config/RaymarchVibe/ when
// XDG_CONFIG_HOME is unset. A missing home directory yields defaults and an error string.
// A missing file is not an error. Nothing here throws.
OutputSettingsLoad LoadOutputWindowSettings();
std::string SaveOutputWindowSettings(const OutputWindowSettings& settings);
