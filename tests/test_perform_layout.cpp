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

void TestPerformLayout() {
    DefaultsArePerformOnly();
    TogglesDoNotChangeTheActiveNode();
    ClicksMoveFromAToB();
    AddWithoutSwitchKeepsTheActiveNode();
    ClosingOrEmptySelectionKeepsTheActiveNode();
    RemovingTheActiveNodeClearsIt();
    AssignDoesNotOpenTheGraph();
}
