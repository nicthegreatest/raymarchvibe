#include "check.h"

#include "PopupTarget.h"

#include <string>
#include <vector>

namespace {

PopupOwner OwnerA() {
    PopupOwner owner;
    owner.nodeId = 1;
    owner.parameter = "u_color";
    owner.revision = PaletteOwnerRevision(4, true);
    owner.paletteSize = 10;
    owner.sceneEpoch = 3;
    owner.alive = true;
    return owner;
}

std::vector<int> Ten() {
    return std::vector<int>(10, 0);
}

void WidgetPathsIgnoreTheLabel() {
    const std::string nodeA = ControlWidgetPath(1, "u_color", WidgetRole(WidgetLabel("Primary", "mode")));
    const std::string relabeled = ControlWidgetPath(1, "u_color", WidgetRole(WidgetLabel("Main colour", "mode")));
    const std::string nodeB = ControlWidgetPath(2, "u_color", WidgetRole(WidgetLabel("Primary", "mode")));
    const std::string otherRole = ControlWidgetPath(1, "u_color", WidgetRole(WidgetLabel("Primary", "color")));
    CHECK(nodeA == relabeled);
    CHECK(nodeA != nodeB);
    CHECK(nodeA != otherRole);
    CHECK(WidgetLabel("Primary", "mode") != WidgetLabel("Main colour", "mode"));
    CHECK(WidgetRole(WidgetLabel("Primary", "mode")) == "mode");
    CHECK(WidgetRole(WidgetLabel("Main colour", "mode")) == "mode");
}

void TransitionScopesDifferPerNode() {
    CHECK(TransitionOverrideScope(4) != TransitionOverrideScope(9));
    CHECK(TransitionOverrideScope(4) != GlobalTransitionScope());
    CHECK(std::string(GlobalTransitionScope()) == "global");
}

void PopupRejectsAMovedTarget() {
    PopupTarget target;
    const PopupOwner opened = OwnerA();
    target.Open(opened, 9);
    CHECK(target.SegmentIfValid(opened) == 9);

    std::vector<int> paletteA = Ten();
    std::vector<int> paletteB = Ten();
    CHECK(TryWritePaletteSegment(target, opened, paletteA, 7));
    CHECK(paletteA[9] == 7);
    CHECK(paletteA[8] == 0);
    CHECK(paletteB[9] == 0);

    PopupOwner otherNode = opened;
    otherNode.nodeId = 2;
    CHECK(!target.SegmentIfValid(otherNode).has_value());
    CHECK(!TryWritePaletteSegment(target, otherNode, paletteB, 4));
    CHECK(paletteB == Ten());
    CHECK(paletteA[9] == 7);

    PopupOwner shrunk = opened;
    shrunk.paletteSize = 5;
    std::vector<int> shortPalette(5, 0);
    CHECK(!target.SegmentIfValid(shrunk).has_value());
    CHECK(!TryWritePaletteSegment(target, shrunk, shortPalette, 4));
    CHECK(shortPalette == std::vector<int>(5, 0));

    PopupOwner gradient = opened;
    gradient.revision = PaletteOwnerRevision(4, false);
    CHECK(gradient.revision != opened.revision);
    CHECK(!target.SegmentIfValid(gradient).has_value());
    CHECK(!TryWritePaletteSegment(target, gradient, paletteA, 1));
    CHECK(paletteA[9] == 7);

    PopupOwner switched = opened;
    switched.nodeId = 8;
    CHECK(!target.SegmentIfValid(switched).has_value());

    PopupOwner deleted = opened;
    deleted.alive = false;
    CHECK(!target.SegmentIfValid(deleted).has_value());

    PopupOwner reloaded = opened;
    reloaded.sceneEpoch = opened.sceneEpoch + 1;
    CHECK(!target.SegmentIfValid(reloaded).has_value());
    CHECK(!TryWritePaletteSegment(target, reloaded, paletteB, 9));
    CHECK(paletteB == Ten());

    PopupOwner otherParameter = opened;
    otherParameter.parameter = "u_accent";
    CHECK(!target.SegmentIfValid(otherParameter).has_value());
}

void RevisionTracksGradientMode() {
    CHECK(PaletteOwnerRevision(4, false) != PaletteOwnerRevision(4, true));
    CHECK(PaletteOwnerRevision(4, false) == PaletteOwnerRevision(4, false));
    CHECK(PaletteOwnerRevision(4, false) != PaletteOwnerRevision(5, false));
}

} // namespace

void TestPopupTarget() {
    WidgetPathsIgnoreTheLabel();
    TransitionScopesDifferPerNode();
    PopupRejectsAMovedTarget();
    RevisionTracksGradientMode();
}
