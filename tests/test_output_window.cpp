#include "check.h"

#include "OutputWindow.h"

#include <string>
#include <vector>

namespace {

MonitorInfo Monitor(const char* name, int width, int height) {
    MonitorInfo info;
    info.name = name;
    info.width = width;
    info.height = height;
    return info;
}

void ExpectFit(int sourceW, int sourceH, int destW, int destH, int x, int y, int width, int height) {
    const ViewportFit fit = FitOutputFrame(sourceW, sourceH, destW, destH);
    CHECK(fit.x == x);
    CHECK(fit.y == y);
    CHECK(fit.width == width);
    CHECK(fit.height == height);
}

MonitorRect Rect(int x, int y, int width, int height) {
    MonitorRect rect;
    rect.x = x;
    rect.y = y;
    rect.width = width;
    rect.height = height;
    return rect;
}

void MonitorHitTest() {
    const std::vector<MonitorRect> displays = { Rect(0, 0, 100, 80), Rect(100, 0, 100, 80) };

    CHECK(MonitorIndexContainingPoint(10, 10, displays) == 0);
    CHECK(MonitorIndexContainingPoint(150, 10, displays) == 1);
    // The near edge is inside. The far edge is the next monitor, not both.
    CHECK(MonitorIndexContainingPoint(0, 10, displays) == 0);
    CHECK(MonitorIndexContainingPoint(100, 10, displays) == 1);
    CHECK(MonitorIndexContainingPoint(250, 10, displays) == kOutputWindowed);
    CHECK(MonitorIndexContainingPoint(10, 10, {}) == kOutputWindowed);
    CHECK(MonitorIndexContainingPoint(0, 0, { Rect(0, 0, 0, 80) }) == kOutputWindowed);

    CHECK(MonitorIndexForWindow(10, 10, 0, 40, displays, 1) == kOutputWindowed);
    // (0, 0) would sit on the first display. Wayland is not trusted, so the fallback wins.
    CHECK(MonitorIndexForWindow(0, 0, 40, 40, displays, 1) == 1);
    CHECK(MonitorIndexForWindow(10, 10, 20, 20, displays, 1) == 0);
}

void OutputMenuRules() {
    const OutputMenuState closed;
    CHECK(!closed.open);

    const OutputMenuLayout placed = PlaceOutputMenu(4, 6, 200, 100, 40, 10);
    CHECK(placed.x == 4);
    CHECK(placed.y == 6);
    CHECK(placed.width == 40);
    CHECK(placed.itemHeight == 10);
    const OutputMenuLayout nudged = PlaceOutputMenu(190, 90, 200, 100, 40, 10);
    CHECK(nudged.x == 160);
    CHECK(nudged.y == 80);
    CHECK(HitOutputMenu(4, 6, placed) == OutputMenuHit::Fullscreen);
    CHECK(HitOutputMenu(4, 16, placed) == OutputMenuHit::Windowed);
    CHECK(HitOutputMenu(4, 26, placed) == OutputMenuHit::Outside);
    CHECK(HitOutputMenu(44, 6, placed) == OutputMenuHit::Outside);

    const OutputMenuResult opened = ApplyOutputMenuEvent(
        closed, true, OutputMenuEvent::RightPress, OutputMenuHit::Outside);
    CHECK(opened.state.open);
    CHECK(opened.action == OutputMenuAction::None);

    const OutputMenuResult moved = ApplyOutputMenuEvent(
        opened.state, true, OutputMenuEvent::RightPress, OutputMenuHit::Fullscreen);
    CHECK(moved.state.open);
    CHECK(moved.action == OutputMenuAction::None);

    const OutputMenuResult escaped = ApplyOutputMenuEvent(
        opened.state, true, OutputMenuEvent::Escape, OutputMenuHit::Outside);
    CHECK(!escaped.state.open);
    CHECK(escaped.action == OutputMenuAction::None);

    const OutputMenuResult outside = ApplyOutputMenuEvent(
        opened.state, true, OutputMenuEvent::LeftPress, OutputMenuHit::Outside);
    CHECK(!outside.state.open);
    CHECK(outside.action == OutputMenuAction::None);

    const OutputMenuResult goFull = ApplyOutputMenuEvent(
        opened.state, true, OutputMenuEvent::LeftPress, OutputMenuHit::Fullscreen);
    CHECK(!goFull.state.open);
    CHECK(goFull.action == OutputMenuAction::MakeFullscreen);

    const OutputMenuResult goWindow = ApplyOutputMenuEvent(
        opened.state, false, OutputMenuEvent::LeftPress, OutputMenuHit::Windowed);
    CHECK(!goWindow.state.open);
    CHECK(goWindow.action == OutputMenuAction::MakeWindowed);

    const OutputMenuResult alreadyFull = ApplyOutputMenuEvent(
        opened.state, false, OutputMenuEvent::LeftPress, OutputMenuHit::Fullscreen);
    CHECK(!alreadyFull.state.open);
    CHECK(alreadyFull.action == OutputMenuAction::None);

    const OutputMenuResult alreadyWindow = ApplyOutputMenuEvent(
        opened.state, true, OutputMenuEvent::LeftPress, OutputMenuHit::Windowed);
    CHECK(!alreadyWindow.state.open);
    CHECK(alreadyWindow.action == OutputMenuAction::None);

    const OutputMenuResult escapeClosed = ApplyOutputMenuEvent(
        closed, true, OutputMenuEvent::Escape, OutputMenuHit::Outside);
    CHECK(!escapeClosed.state.open);
    CHECK(escapeClosed.action == OutputMenuAction::CloseWindow);

    const OutputMenuResult leftClosed = ApplyOutputMenuEvent(
        closed, true, OutputMenuEvent::LeftPress, OutputMenuHit::Fullscreen);
    CHECK(!leftClosed.state.open);
    CHECK(leftClosed.action == OutputMenuAction::None);
}

void LabelsNameThenSize() {
    CHECK(MonitorLabel("HDMI-2", 1920, 1080, 1) == "HDMI-2  1920x1080");
    CHECK(MonitorLabel("eDP-1", 1280, 720, 2) == "eDP-1  1280x720");
}

void LabelsReplaceAnEmptyName() {
    CHECK(MonitorLabel(nullptr, 1920, 1080, 2) == "Display 2  1920x1080");
    CHECK(MonitorLabel("", 800, 600, 1) == "Display 1  800x600");
}

void LabelsDropAZeroSize() {
    CHECK(MonitorLabel("HDMI-2", 0, 0, 1) == "HDMI-2");
    CHECK(MonitorLabel("HDMI-2", 1920, 0, 1) == "HDMI-2");
    CHECK(MonitorLabel(nullptr, 0, 1080, 3) == "Display 3");
    CHECK(MonitorLabel("", -1, -1, 4) == "Display 4");
}

void FitIdentityAndAspect() {
    // 32x18 is 16:9. The same frame in the same destination fills it.
    ExpectFit(32, 18, 32, 18, 0, 0, 32, 18);
    // 16:9 into a 4:3 destination of the same width (32x24): bars of 3 above and below.
    ExpectFit(32, 18, 32, 24, 0, 3, 32, 18);
    // 4:3 into a 16:9 destination of the same height (32x18): bars of 4 on each side.
    ExpectFit(32, 24, 32, 18, 4, 0, 24, 18);
}

void FitRejectsNonPositiveSizes() {
    ExpectFit(0, 18, 32, 18, 0, 0, 0, 0);
    ExpectFit(32, 0, 32, 18, 0, 0, 0, 0);
    ExpectFit(32, 18, 0, 18, 0, 0, 0, 0);
    ExpectFit(32, 18, 32, 0, 0, 0, 0, 0);
    ExpectFit(-32, 18, 32, 18, 0, 0, 0, 0);
    ExpectFit(32, 18, -32, 18, 0, 0, 0, 0);
}

void SavedMonitorWins() {
    const std::vector<MonitorInfo> monitors = {Monitor("eDP-1", 1920, 1080), Monitor("HDMI-2", 1920, 1080)};
    CHECK(ChooseOutputMonitor("HDMI-2", monitors, 0) == 1);
    CHECK(ChooseOutputMonitor("eDP-1", monitors, 0) == 0);
}

void MissingSavedMonitorFallsBack() {
    const std::vector<MonitorInfo> two = {Monitor("eDP-1", 1920, 1080), Monitor("HDMI-2", 1920, 1080)};
    CHECK(ChooseOutputMonitor("", two, 0) == 1);
    CHECK(ChooseOutputMonitor("Gone", two, 0) == 1);
    // The main window is on the second display, so the first other one is index 0.
    CHECK(ChooseOutputMonitor("Gone", two, 1) == 0);

    const std::vector<MonitorInfo> three = {
        Monitor("eDP-1", 1920, 1080), Monitor("HDMI-2", 1920, 1080), Monitor("DP-1", 1920, 1080)};
    CHECK(ChooseOutputMonitor("", three, 0) == 1);

    const std::vector<MonitorInfo> one = {Monitor("eDP-1", 1920, 1080)};
    CHECK(ChooseOutputMonitor("", one, 0) == kOutputWindowed);
    CHECK(ChooseOutputMonitor("Gone", one, 0) == kOutputWindowed);
}

void EmptyMonitorListIsWindowed() {
    CHECK(ChooseOutputMonitor("HDMI-2", {}, 0) == kOutputWindowed);
    CHECK(ChooseOutputMonitor("", {}, -1) == kOutputWindowed);
}

void OnlyMonitorStaysWindowed() {
    // View > Output Display still refuses to cover the only screen by itself.
    const std::vector<MonitorInfo> one = {Monitor("eDP-1", 1920, 1080)};
    CHECK(OutputMonitorAvoidingMainPanel(0, 1, 0) == kOutputWindowed);
    CHECK(OutputMonitorAvoidingMainPanel(0, 1, -1) == kOutputWindowed);
    CHECK(ResolveOutputMonitor("eDP-1", one, 0) == kOutputWindowed);
    CHECK(ResolveOutputMonitor("", one, 0) == kOutputWindowed);

    const std::vector<MonitorInfo> two = {Monitor("eDP-1", 1920, 1080), Monitor("HDMI-2", 1920, 1080)};
    CHECK(OutputMonitorAvoidingMainPanel(1, 2, 0) == 1);
    CHECK(OutputMonitorAvoidingMainPanel(0, 2, 0) == 0);
    CHECK(ResolveOutputMonitor("HDMI-2", two, 0) == 1);
    CHECK(ResolveOutputMonitor("Gone", two, 0) == 1);
    CHECK(OutputMonitorAvoidingMainPanel(kOutputWindowed, 2, 0) == kOutputWindowed);
}

void ExplicitFullscreenMayCoverTheOnlyMonitor() {
    // Right-click Fullscreen Borderless honours the request even on the app's display.
    CHECK(ResolveExplicitFullscreenMonitor(0, kOutputWindowed, 1) == 0);
    CHECK(ResolveExplicitFullscreenMonitor(kOutputWindowed, 0, 1) == 0);
    CHECK(ResolveExplicitFullscreenMonitor(kOutputWindowed, kOutputWindowed, 1) == 0);
    CHECK(ResolveExplicitFullscreenMonitor(kOutputWindowed, kOutputWindowed, 0) == kOutputWindowed);
    CHECK(ResolveExplicitFullscreenMonitor(1, 0, 2) == 1);
    CHECK(ResolveExplicitFullscreenMonitor(kOutputWindowed, 1, 2) == 1);
    CHECK(ResolveExplicitFullscreenMonitor(kOutputWindowed, kOutputWindowed, 2) == 0);
}

void DisconnectDropsToWindowed() {
    const std::vector<MonitorInfo> monitors = {Monitor("eDP-1", 1920, 1080), Monitor("HDMI-2", 1920, 1080)};
    CHECK(OutputMonitorAfterDisconnect("HDMI-2", monitors) == 1);
    CHECK(OutputMonitorAfterDisconnect("eDP-1", monitors) == 0);
    CHECK(OutputMonitorAfterDisconnect("HDMI-2", {Monitor("eDP-1", 1920, 1080)}) == kOutputWindowed);
    CHECK(OutputMonitorAfterDisconnect("", monitors) == kOutputWindowed);
    CHECK(OutputMonitorAfterDisconnect("HDMI-2", {}) == kOutputWindowed);
}

void SettingsRoundTrip() {
    OutputWindowSettings settings;
    settings.displayName = "HDMI-2";
    settings.open = true;
    settings.windowed = false;
    const OutputWindowSettings loaded = OutputWindowSettings::FromJson(settings.ToJson());
    CHECK(loaded.displayName == "HDMI-2");
    CHECK(loaded.open);
    CHECK(!loaded.windowed);
}

void SettingsTolerateMissingAndGarbage() {
    const OutputWindowSettings missing = OutputWindowSettings::FromJson(nlohmann::json::object());
    CHECK(missing.displayName.empty());
    CHECK(!missing.open);
    CHECK(missing.windowed);

    nlohmann::json partial = nlohmann::json::object();
    partial["open"] = true;
    const OutputWindowSettings onlyOpen = OutputWindowSettings::FromJson(partial);
    CHECK(onlyOpen.open);
    CHECK(onlyOpen.windowed);
    CHECK(onlyOpen.displayName.empty());

    nlohmann::json garbage = nlohmann::json::object();
    garbage["displayName"] = 5;
    garbage["open"] = "yes";
    garbage["windowed"] = nullptr;
    garbage["extra"] = true;
    const OutputWindowSettings ignored = OutputWindowSettings::FromJson(garbage);
    CHECK(ignored.displayName.empty());
    CHECK(!ignored.open);
    CHECK(ignored.windowed);

    CHECK(OutputWindowSettings::FromJson(nlohmann::json::array()).windowed);
    CHECK(!OutputWindowSettings::FromJson(nlohmann::json::array()).open);
    const nlohmann::json broken = nlohmann::json::parse("{", nullptr, false);
    CHECK(broken.is_discarded());
    const OutputWindowSettings fromBroken = OutputWindowSettings::FromJson(broken);
    CHECK(fromBroken.displayName.empty());
    CHECK(!fromBroken.open);
    CHECK(fromBroken.windowed);
}

} // namespace

void TestOutputWindow() {
    MonitorHitTest();
    OutputMenuRules();
    LabelsNameThenSize();
    LabelsReplaceAnEmptyName();
    LabelsDropAZeroSize();
    FitIdentityAndAspect();
    FitRejectsNonPositiveSizes();
    SavedMonitorWins();
    MissingSavedMonitorFallsBack();
    EmptyMonitorListIsWindowed();
    OnlyMonitorStaysWindowed();
    ExplicitFullscreenMayCoverTheOnlyMonitor();
    DisconnectDropsToWindowed();
    SettingsRoundTrip();
    SettingsTolerateMissingAndGarbage();
}
