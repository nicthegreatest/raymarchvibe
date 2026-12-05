#include "OutputWindow.h"

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace {

std::filesystem::path OutputWindowSettingsPath() {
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
    return root / "RaymarchVibe" / "output_window.json";
}

} // namespace

std::string MonitorLabel(const char* name, int width, int height, int displayNumber) {
    const bool named = name != nullptr && name[0] != '\0';
    std::string label = named ? std::string(name) : ("Display " + std::to_string(displayNumber));
    if (width <= 0 || height <= 0)
        return label;
    label += "  ";
    label += std::to_string(width);
    label += "x";
    label += std::to_string(height);
    return label;
}

ViewportFit FitOutputFrame(int sourceW, int sourceH, int destW, int destH) {
    // One fit for the main view and the projector, so the bars land on the same pixels.
    return FitViewportPreserveAspect(0, 0, destW, destH, sourceW, sourceH);
}

int ChooseOutputMonitor(const std::string& savedName,
                        const std::vector<MonitorInfo>& monitors,
                        int mainMonitorIndex) {
    if (!savedName.empty()) {
        for (int index = 0; index < static_cast<int>(monitors.size()); ++index) {
            if (monitors[index].name == savedName)
                return index;
        }
    }
    for (int index = 0; index < static_cast<int>(monitors.size()); ++index) {
        if (index != mainMonitorIndex)
            return index;
    }
    return kOutputWindowed;
}

int OutputMonitorAvoidingMainPanel(int chosenIndex, int monitorCount, int mainMonitorIndex) {
    if (chosenIndex < 0 || monitorCount <= 0)
        return kOutputWindowed;
    // One screen is the laptop panel, whether or not we could name its index.
    if (monitorCount == 1
        && (mainMonitorIndex < 0 || mainMonitorIndex >= monitorCount || chosenIndex == mainMonitorIndex))
        return kOutputWindowed;
    return chosenIndex;
}

int ResolveOutputMonitor(const std::string& savedName,
                         const std::vector<MonitorInfo>& monitors,
                         int mainMonitorIndex) {
    const int chosen = ChooseOutputMonitor(savedName, monitors, mainMonitorIndex);
    return OutputMonitorAvoidingMainPanel(chosen, static_cast<int>(monitors.size()), mainMonitorIndex);
}

int OutputMonitorAfterDisconnect(const std::string& displayName,
                                 const std::vector<MonitorInfo>& monitors) {
    if (displayName.empty())
        return kOutputWindowed;
    for (int index = 0; index < static_cast<int>(monitors.size()); ++index) {
        if (monitors[index].name == displayName)
            return index;
    }
    return kOutputWindowed;
}

int ResolveExplicitFullscreenMonitor(int windowMonitorIndex,
                                     int savedMonitorIndex,
                                     int monitorCount) {
    if (monitorCount <= 0)
        return kOutputWindowed;
    if (windowMonitorIndex >= 0 && windowMonitorIndex < monitorCount)
        return windowMonitorIndex;
    if (savedMonitorIndex >= 0 && savedMonitorIndex < monitorCount)
        return savedMonitorIndex;
    return 0;
}

int MonitorIndexContainingPoint(int centreX, int centreY, const std::vector<MonitorRect>& rects) {
    for (int index = 0; index < static_cast<int>(rects.size()); ++index) {
        const MonitorRect& rect = rects[index];
        if (rect.width <= 0 || rect.height <= 0)
            continue;
        if (centreX >= rect.x && centreY >= rect.y
            && centreX < rect.x + rect.width && centreY < rect.y + rect.height)
            return index;
    }
    return kOutputWindowed;
}

int MonitorIndexForWindow(int windowX, int windowY, int windowW, int windowH,
                          const std::vector<MonitorRect>& rects, int fallbackIndex) {
    if (windowW <= 0 || windowH <= 0)
        return kOutputWindowed;
    // GLFW on Wayland reports (0, 0) for a window the user has already dragged.
    if (windowX == 0 && windowY == 0)
        return fallbackIndex;
    const int centreX = windowX + windowW / 2;
    const int centreY = windowY + windowH / 2;
    return MonitorIndexContainingPoint(centreX, centreY, rects);
}

OutputMenuLayout PlaceOutputMenu(int cursorX, int cursorY, int viewW, int viewH,
                                 int menuWidth, int itemHeight) {
    OutputMenuLayout layout;
    layout.width = menuWidth > 0 ? menuWidth : 0;
    layout.itemHeight = itemHeight > 0 ? itemHeight : 0;
    int x = cursorX;
    int y = cursorY;
    const int menuHeight = layout.itemHeight * 2;
    if (layout.width > 0 && viewW >= layout.width && x + layout.width > viewW)
        x = viewW - layout.width;
    if (menuHeight > 0 && viewH >= menuHeight && y + menuHeight > viewH)
        y = viewH - menuHeight;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    layout.x = x;
    layout.y = y;
    return layout;
}

OutputMenuHit HitOutputMenu(int x, int y, OutputMenuLayout layout) {
    if (layout.width <= 0 || layout.itemHeight <= 0)
        return OutputMenuHit::Outside;
    if (x < layout.x || y < layout.y || x >= layout.x + layout.width)
        return OutputMenuHit::Outside;
    if (y < layout.y + layout.itemHeight)
        return OutputMenuHit::Fullscreen;
    if (y < layout.y + layout.itemHeight * 2)
        return OutputMenuHit::Windowed;
    return OutputMenuHit::Outside;
}

OutputMenuResult ApplyOutputMenuEvent(OutputMenuState state, bool windowed,
                                      OutputMenuEvent event, OutputMenuHit hit) {
    OutputMenuResult result;
    result.state = state;
    if (event == OutputMenuEvent::RightPress) {
        result.state.open = true;
        return result;
    }
    if (event == OutputMenuEvent::Escape) {
        if (state.open) {
            result.state.open = false;
            return result;
        }
        result.action = OutputMenuAction::CloseWindow;
        return result;
    }
    if (!state.open)
        return result;
    result.state.open = false;
    if (hit == OutputMenuHit::Fullscreen && windowed)
        result.action = OutputMenuAction::MakeFullscreen;
    else if (hit == OutputMenuHit::Windowed && !windowed)
        result.action = OutputMenuAction::MakeWindowed;
    return result;
}

nlohmann::json OutputWindowSettings::ToJson() const {
    nlohmann::json object = nlohmann::json::object();
    object["displayName"] = displayName;
    object["open"] = open;
    object["windowed"] = windowed;
    return object;
}

OutputWindowSettings OutputWindowSettings::FromJson(const nlohmann::json& value) {
    OutputWindowSettings settings;
    if (!value.is_object())
        return settings;
    try {
        if (value.contains("displayName") && value["displayName"].is_string())
            settings.displayName = value["displayName"].get<std::string>();
        if (value.contains("open") && value["open"].is_boolean())
            settings.open = value["open"].get<bool>();
        if (value.contains("windowed") && value["windowed"].is_boolean())
            settings.windowed = value["windowed"].get<bool>();
    } catch (const std::exception&) {
        return OutputWindowSettings{};
    }
    return settings;
}

OutputSettingsLoad LoadOutputWindowSettings() {
    OutputSettingsLoad loaded;
    try {
        const std::filesystem::path path = OutputWindowSettingsPath();
        if (path.empty()) {
            loaded.error = "Output window settings: no home directory.";
            return loaded;
        }
        std::error_code existsError;
        const bool present = std::filesystem::exists(path, existsError);
        if (existsError) {
            loaded.error = "Output window settings: " + existsError.message();
            return loaded;
        }
        if (!present)
            return loaded;

        std::ifstream input(path);
        if (!input) {
            loaded.error = "Output window settings: could not read the file.";
            return loaded;
        }
        const nlohmann::json parsed = nlohmann::json::parse(input, nullptr, false);
        if (parsed.is_discarded()) {
            loaded.error = "Output window settings: could not parse the file.";
            return loaded;
        }
        loaded.settings = OutputWindowSettings::FromJson(parsed);
    } catch (const std::exception&) {
        loaded = OutputSettingsLoad{};
        loaded.error = "Output window settings: could not read the file.";
    }
    return loaded;
}

std::string SaveOutputWindowSettings(const OutputWindowSettings& settings) {
    try {
        const std::filesystem::path path = OutputWindowSettingsPath();
        if (path.empty())
            return "Output window settings: no home directory.";
        std::error_code directoryError;
        std::filesystem::create_directories(path.parent_path(), directoryError);
        if (directoryError)
            return "Output window settings: " + directoryError.message();
        std::ofstream output(path, std::ios::trunc);
        if (!output)
            return "Output window settings: could not write the file.";
        output << settings.ToJson().dump(2) << '\n';
        if (!output)
            return "Output window settings: could not write the file.";
    } catch (const std::exception&) {
        return "Output window settings: could not write the file.";
    }
    return {};
}
