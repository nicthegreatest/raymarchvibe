#pragma once

// Which panels are open, and which node the Perform panel shows.
// No GLFW, OpenGL, or ImGui. The app still owns blends, cuts, and PresentedEffect.

// No node. A real node may use 0; tests do. Negative ids are not nodes.
inline constexpr int kNoPerformNode = -1;

// ImGui units. The docked Perform panel is this wide, or the work area if narrower.
inline constexpr float kPerformPanelWidth = 320.0f;

enum class GraphSelectionKind {
    None,
    Single,
    Multiple
};

struct GraphSelection {
    GraphSelectionKind kind = GraphSelectionKind::None;
    int nodeId = kNoPerformNode;
};

// An OpenGL-style viewport rectangle: (x, y) is the bottom-left corner, in pixels.
struct ViewportFit {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

// The panel width used when docking Perform to the right of a work area of workSizeX.
float PerformPanelWidth(float workSizeX);

// Fit contentW x contentH into dest, centered, keeping the content aspect ratio.
// dest is OpenGL-style (y is the bottom of the area). A non-positive size yields an empty rect
// at (destX, destY). Integer sizes may truncate by one pixel and stay inside dest.
ViewportFit FitViewportPreserveAspect(int destX, int destY, int destW, int destH,
                                      int contentW, int contentH);

// Convert an ImGui-space rectangle (top-left origin) into a framebuffer viewport
// (OpenGL bottom-left origin) using the given framebuffer scale. A non-positive size
// or a negative framebuffer height yields an empty rect.
ViewportFit ImGuiRectToFramebufferViewport(float x, float y, float w, float h,
                                           float scaleX, float scaleY,
                                           int framebufferHeight);

// Map a GLFW cursor (top-left origin, window coordinates) through a fitted picture
// (OpenGL bottom-left origin, same window units) into full-window iMouse space
// (origin at the bottom-left of the window). When the picture fills the window,
// this is the identity (xpos, windowH - ypos).
void MapCursorToIMouse(float cursorX, float cursorY,
                       float windowW, float windowH,
                       float fitX, float fitY, float fitW, float fitH,
                       float& mouseX, float& mouseY);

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
