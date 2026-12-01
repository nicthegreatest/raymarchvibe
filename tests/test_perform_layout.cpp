#include "check.h"

#include "PerformLayout.h"

namespace {

void DefaultsArePerformOnly() {
    PerformLayout layout;
    CHECK(layout.PerformVisible());
    CHECK(!layout.GraphVisible());
    CHECK(!layout.HelpVisible());
    CHECK(layout.ActiveNodeId() == kNoPerformNode);
}

void TogglesDoNotChangeTheActiveNode() {
    PerformLayout layout;
    CHECK(layout.ClickNode(1));
    CHECK(layout.ActiveNodeId() == 1);

    layout.ToggleGraph();
    CHECK(layout.GraphVisible());
    CHECK(!layout.HelpVisible());
    CHECK(layout.PerformVisible());
    CHECK(layout.ActiveNodeId() == 1);

    layout.ToggleGraph();
    CHECK(!layout.GraphVisible());
    CHECK(!layout.HelpVisible());
    CHECK(layout.ActiveNodeId() == 1);

    layout.ToggleHelp();
    CHECK(layout.HelpVisible());
    CHECK(!layout.GraphVisible());
    CHECK(layout.PerformVisible());
    CHECK(layout.ActiveNodeId() == 1);

    layout.ToggleHelp();
    CHECK(!layout.HelpVisible());
    CHECK(layout.ActiveNodeId() == 1);
}

void ClicksMoveFromAToB() {
    PerformLayout layout;
    CHECK(layout.ClickNode(1));
    CHECK(layout.ActiveNodeId() == 1);
    CHECK(layout.ClickNode(2));
    CHECK(layout.ActiveNodeId() == 2);
    CHECK(!layout.ClickNode(2));
    CHECK(layout.ActiveNodeId() == 2);
    CHECK(layout.ClickNode(0));
    CHECK(layout.ActiveNodeId() == 0);
    CHECK(!layout.ClickNode(kNoPerformNode));
    CHECK(layout.ActiveNodeId() == 0);
}

void AddWithoutSwitchKeepsTheActiveNode() {
    PerformLayout layout;
    layout.AssignActiveNode(1);
    layout.AddNodeWithoutSwitch(2);
    CHECK(layout.ActiveNodeId() == 1);
    layout.AddNodeWithoutSwitch(0);
    CHECK(layout.ActiveNodeId() == 1);
    layout.AddNodeWithoutSwitch(1);
    CHECK(layout.ActiveNodeId() == 1);
    layout.AddNodeWithoutSwitch(kNoPerformNode);
    CHECK(layout.ActiveNodeId() == 1);
}

void ClosingOrEmptySelectionKeepsTheActiveNode() {
    PerformLayout layout;
    layout.ClickNode(1);
    layout.ToggleGraph();
    CHECK(layout.GraphVisible());

    layout.CloseGraph();
    CHECK(!layout.GraphVisible());
    CHECK(!layout.HelpVisible());
    CHECK(layout.ActiveNodeId() == 1);

    layout.SetGraphVisible(true);
    CHECK(layout.GraphVisible());
    layout.SetGraphVisible(false);
    CHECK(!layout.GraphVisible());
    CHECK(layout.ActiveNodeId() == 1);

    GraphSelection none;
    none.kind = GraphSelectionKind::None;
    layout.NoteGraphSelection(none);
    CHECK(layout.ActiveNodeId() == 1);

    GraphSelection several;
    several.kind = GraphSelectionKind::Multiple;
    layout.NoteGraphSelection(several);
    CHECK(layout.ActiveNodeId() == 1);
    CHECK(!layout.HelpVisible());
    CHECK(layout.PerformVisible());

    GraphSelection one;
    one.kind = GraphSelectionKind::Single;
    one.nodeId = 2;
    layout.NoteGraphSelection(one);
    CHECK(layout.ActiveNodeId() == 2);
    layout.NoteGraphSelection(none);
    CHECK(layout.ActiveNodeId() == 2);
}

void RemovingTheActiveNodeClearsIt() {
    PerformLayout layout;
    layout.ClickNode(1);
    CHECK(!layout.RemoveNode(2));
    CHECK(layout.ActiveNodeId() == 1);
    CHECK(!layout.RemoveNode(0));
    CHECK(layout.ActiveNodeId() == 1);
    CHECK(layout.RemoveNode(1));
    CHECK(layout.ActiveNodeId() == kNoPerformNode);
    CHECK(!layout.RemoveNode(1));
    CHECK(layout.ActiveNodeId() == kNoPerformNode);

    CHECK(layout.ClickNode(0));
    CHECK(layout.RemoveNode(0));
    CHECK(layout.ActiveNodeId() == kNoPerformNode);
    CHECK(!layout.RemoveNode(kNoPerformNode));
    CHECK(layout.ActiveNodeId() == kNoPerformNode);
}

void AssignDoesNotOpenTheGraph() {
    PerformLayout layout;
    layout.AssignActiveNode(1);
    CHECK(layout.ActiveNodeId() == 1);
    CHECK(!layout.GraphVisible());
    CHECK(!layout.HelpVisible());
    layout.AssignActiveNode(1);
    CHECK(layout.ActiveNodeId() == 1);
    layout.AssignActiveNode(kNoPerformNode);
    CHECK(layout.ActiveNodeId() == kNoPerformNode);
    layout.AssignActiveNode(0);
    CHECK(layout.ActiveNodeId() == 0);
    layout.SetPerformVisible(false);
    CHECK(!layout.PerformVisible());
    CHECK(layout.ActiveNodeId() == 0);
    CHECK(!layout.GraphVisible());
}

} // namespace

void PerformPanelWidthClampsToTheWorkArea() {
    CHECK(PerformPanelWidth(400.0f) == kPerformPanelWidth);
    CHECK(PerformPanelWidth(320.0f) == kPerformPanelWidth);
    CHECK(PerformPanelWidth(200.0f) == 200.0f);
    CHECK(PerformPanelWidth(1.0f) == 1.0f);
    CHECK(PerformPanelWidth(0.0f) == 1.0f);
    CHECK(PerformPanelWidth(-5.0f) == 1.0f);
}

static bool FitIsInsideDest(const ViewportFit& fit, int destX, int destY, int destW, int destH) {
    if (fit.width == 0 && fit.height == 0)
        return fit.x == destX && fit.y == destY;
    return fit.x >= destX && fit.y >= destY
        && fit.x + fit.width <= destX + destW
        && fit.y + fit.height <= destY + destH
        && fit.width >= 0 && fit.height >= 0;
}

void FitViewportFillsAnExactMatch() {
    const ViewportFit fit = FitViewportPreserveAspect(0, 0, 100, 100, 100, 100);
    CHECK(fit.x == 0);
    CHECK(fit.y == 0);
    CHECK(fit.width == 100);
    CHECK(fit.height == 100);

    const ViewportFit offset = FitViewportPreserveAspect(10, 20, 40, 40, 40, 40);
    CHECK(offset.x == 10);
    CHECK(offset.y == 20);
    CHECK(offset.width == 40);
    CHECK(offset.height == 40);
}

void FitViewportPillarboxAndLetterboxAreCentered() {
    // A square in a 2:1 dest: pillarbox, 100x100 at x=50.
    const ViewportFit pillar = FitViewportPreserveAspect(0, 0, 200, 100, 100, 100);
    CHECK(pillar.x == 50);
    CHECK(pillar.y == 0);
    CHECK(pillar.width == 100);
    CHECK(pillar.height == 100);

    // A 2:1 picture in a square dest: letterbox, 200x100 at y=50.
    const ViewportFit letter = FitViewportPreserveAspect(0, 0, 200, 200, 200, 100);
    CHECK(letter.x == 0);
    CHECK(letter.y == 50);
    CHECK(letter.width == 200);
    CHECK(letter.height == 100);

    // 2x2 content into 4x2 is the same idea at a small size.
    const ViewportFit small = FitViewportPreserveAspect(0, 0, 4, 2, 2, 2);
    CHECK(small.x == 1);
    CHECK(small.y == 0);
    CHECK(small.width == 2);
    CHECK(small.height == 2);
}

void FitViewportEmptyOnNonPositiveSizes() {
    const ViewportFit a = FitViewportPreserveAspect(3, 4, 0, 10, 10, 10);
    CHECK(a.x == 3 && a.y == 4 && a.width == 0 && a.height == 0);
    const ViewportFit b = FitViewportPreserveAspect(3, 4, 10, 0, 10, 10);
    CHECK(b.x == 3 && b.y == 4 && b.width == 0 && b.height == 0);
    const ViewportFit c = FitViewportPreserveAspect(3, 4, 10, 10, 0, 10);
    CHECK(c.x == 3 && c.y == 4 && c.width == 0 && c.height == 0);
    const ViewportFit d = FitViewportPreserveAspect(3, 4, 10, 10, 10, -1);
    CHECK(d.x == 3 && d.y == 4 && d.width == 0 && d.height == 0);
}

void FitViewportStaysInsideTheDestination() {
    const int cases[][6] = {
        {10, 20, 300, 200, 1920, 1080},
        {0, 0, 960, 701, 1280, 720},
        {0, 0, 100, 100, 16, 9},
        {5, 5, 50, 80, 9, 16},
    };
    for (const auto& c : cases) {
        const ViewportFit fit = FitViewportPreserveAspect(c[0], c[1], c[2], c[3], c[4], c[5]);
        CHECK(FitIsInsideDest(fit, c[0], c[1], c[2], c[3]));
        CHECK(fit.width > 0 && fit.height > 0);
    }
}

void ImGuiRectToFramebufferFlipsYAndAppliesScale() {
    const ViewportFit full = ImGuiRectToFramebufferViewport(0.0f, 0.0f, 1280.0f, 720.0f, 1.0f, 1.0f, 720);
    CHECK(full.x == 0 && full.y == 0 && full.width == 1280 && full.height == 720);

    // Work area below a 20 px menu: the dest sits on the bottom of a 720 px framebuffer.
    const ViewportFit work = ImGuiRectToFramebufferViewport(0.0f, 20.0f, 960.0f, 700.0f, 1.0f, 1.0f, 720);
    CHECK(work.x == 0);
    CHECK(work.y == 0);
    CHECK(work.width == 960);
    CHECK(work.height == 700);

    const ViewportFit hidpi = ImGuiRectToFramebufferViewport(0.0f, 0.0f, 1280.0f, 720.0f, 2.0f, 2.0f, 1440);
    CHECK(hidpi.x == 0 && hidpi.y == 0 && hidpi.width == 2560 && hidpi.height == 1440);

    const ViewportFit empty = ImGuiRectToFramebufferViewport(0.0f, 0.0f, 0.0f, 100.0f, 1.0f, 1.0f, 720);
    CHECK(empty.width == 0 && empty.height == 0);
}

void MapCursorToIMouseIsIdentityWhenThePictureFillsTheWindow() {
    float mx = -1.0f, my = -1.0f;
    MapCursorToIMouse(10.0f, 20.0f, 200.0f, 100.0f, 0.0f, 0.0f, 200.0f, 100.0f, mx, my);
    CHECK(mx == 10.0f);
    CHECK(my == 80.0f);
}

void MapCursorToIMouseScalesThroughAPillarbox() {
    // Picture is the centered 100x100 square in a 200x100 window.
    // Left edge of the picture (50, 50) maps to the left edge of iMouse space.
    float mx = -1.0f, my = -1.0f;
    MapCursorToIMouse(50.0f, 50.0f, 200.0f, 100.0f, 50.0f, 0.0f, 100.0f, 100.0f, mx, my);
    CHECK(mx == 0.0f);
    CHECK(my == 50.0f);

    // Centre of the picture is the centre of the window.
    MapCursorToIMouse(100.0f, 50.0f, 200.0f, 100.0f, 50.0f, 0.0f, 100.0f, 100.0f, mx, my);
    CHECK(mx == 100.0f);
    CHECK(my == 50.0f);
}

void TestPerformLayout() {
    DefaultsArePerformOnly();
    TogglesDoNotChangeTheActiveNode();
    ClicksMoveFromAToB();
    AddWithoutSwitchKeepsTheActiveNode();
    ClosingOrEmptySelectionKeepsTheActiveNode();
    RemovingTheActiveNodeClearsIt();
    AssignDoesNotOpenTheGraph();
    PerformPanelWidthClampsToTheWorkArea();
    FitViewportFillsAnExactMatch();
    FitViewportPillarboxAndLetterboxAreCentered();
    FitViewportEmptyOnNonPositiveSizes();
    FitViewportStaysInsideTheDestination();
    ImGuiRectToFramebufferFlipsYAndAppliesScale();
    MapCursorToIMouseIsIdentityWhenThePictureFillsTheWindow();
    MapCursorToIMouseScalesThroughAPillarbox();
}
