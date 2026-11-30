#pragma once

// Which panels are open, and which node the Perform panel shows.
// No GLFW, OpenGL, or ImGui. The app still owns blends, cuts, and PresentedEffect.

// No node. A real node may use 0; tests do. Negative ids are not nodes.
inline constexpr int kNoPerformNode = -1;

enum class GraphSelectionKind {
    None,
    Single,
    Multiple
};

struct GraphSelection {
    GraphSelectionKind kind = GraphSelectionKind::None;
    int nodeId = kNoPerformNode;
};

// Perform starts open. Graph, Help, and the keyboard map start closed. The active node survives
// closing the graph and a graph selection that is not exactly one node.
// Removing the active node clears it. Adding a node without switching does not.
class PerformLayout {
public:
    bool PerformVisible() const { return m_performVisible; }
    bool GraphVisible() const { return m_graphVisible; }
    bool HelpVisible() const { return m_helpVisible; }
    bool KeyMapVisible() const { return m_keyMapVisible; }
    int ActiveNodeId() const { return m_activeNodeId; }

    void ToggleGraph();
    void ToggleHelp();
    void ToggleKeyMap();
    void SetPerformVisible(bool visible);
    void SetGraphVisible(bool visible);
    void SetHelpVisible(bool visible);
    void SetKeyMapVisible(bool visible);
    void CloseGraph();

    // Startup, scene load, and the timeline. Not a graph click.
    void AssignActiveNode(int nodeId);

    // A graph click on one node. False when the id does not change.
    bool ClickNode(int nodeId);

    // Choose Shader File. The new id is ignored.
    void AddNodeWithoutSwitch(int addedNodeId);

    // None and Multiple keep the active id. Single is a click.
    void NoteGraphSelection(const GraphSelection& selection);

    // True when this id was the active node and is now cleared.
    bool RemoveNode(int nodeId);

private:
    bool m_performVisible = true;
    bool m_graphVisible = false;
    bool m_helpVisible = false;
    bool m_keyMapVisible = false;
    int m_activeNodeId = kNoPerformNode;
};
