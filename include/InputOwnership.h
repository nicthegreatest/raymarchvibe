#pragma once

// Decisions for keyboard shortcuts and camera gestures. No GLFW, OpenGL, or ImGui.

enum class ShortcutKey {
    Delete,
    Space,
    F1,
    F2,
    F3,
    F4,
    F6,
    F7,
    F8,
    F9
};

enum class PointerButton {
    Left,
    Right,
    Other
};

enum class GestureEvent {
    Press,
    Release,
    FocusLost,
    Disable
};

struct GestureInput {
    GestureEvent event = GestureEvent::Press;
    PointerButton button = PointerButton::Other;
    bool controlDown = false;
    bool imguiWantsMouse = false;
    bool cameraControlsEnabled = false;
};

// Text input blocks Delete, Space, F1–F4, F6, F7, F8, and F9. Delete also needs the node canvas.
// F1–F4, F6, F7, F8, F9, and Space stay global once no text field owns the keyboard.
// F5 is not a global shortcut. The shader editor handles it while that window is focused.
bool ShortcutAllowed(ShortcutKey key, bool textInputActive, bool canvasOwnsKeyboard);

// A held key fires on the press only. A press that is not allowed is consumed,
// so it does not fire later in the same hold.
class KeyLatch {
public:
    bool Poll(bool down, bool allowed);

private:
    bool m_held = false;
};

// True when the app, not ImGui, may read a pointer move or a scroll tick.
bool AppMayReadPointer(bool imguiWantsMouse);

class CameraGestureState {
public:
    bool Dragging() const { return m_dragging; }
    bool Tilting() const { return m_tilting; }
    bool RotatingLight() const { return m_rotatingLight; }
    bool ShaderMouse() const { return m_shaderMouse; }
    bool Any() const { return m_dragging || m_tilting || m_rotatingLight || m_shaderMouse; }

    void Apply(const GestureInput& input);

private:
    void Clear();

    bool m_dragging = false;
    bool m_tilting = false;
    bool m_rotatingLight = false;
    bool m_shaderMouse = false;
};
