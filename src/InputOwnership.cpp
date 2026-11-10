#include "InputOwnership.h"

bool ShortcutAllowed(ShortcutKey key, bool textInputActive, bool canvasOwnsKeyboard) {
    if (textInputActive)
        return false;
    if (key == ShortcutKey::Delete)
        return canvasOwnsKeyboard;
    return true;
}

bool KeyLatch::Poll(bool down, bool allowed) {
    if (!down) {
        m_held = false;
        return false;
    }
    if (m_held)
        return false;
    m_held = true;
    return allowed;
}

bool AppMayReadPointer(bool imguiWantsMouse) {
    return !imguiWantsMouse;
}

void CameraGestureState::Clear() {
    m_dragging = false;
    m_tilting = false;
    m_rotatingLight = false;
    m_shaderMouse = false;
}

void CameraGestureState::Apply(const GestureInput& input) {
    // Release, focus loss, and turning camera control off end the gesture
    // even when ImGui wants the pointer. A press still has to start over the view.
    if (input.event == GestureEvent::FocusLost || input.event == GestureEvent::Disable) {
        Clear();
        return;
    }
    if (input.event == GestureEvent::Release) {
        if (input.button == PointerButton::Right)
            m_dragging = false;
        else if (input.button == PointerButton::Left) {
            m_tilting = false;
            m_rotatingLight = false;
            m_shaderMouse = false;
        }
        return;
    }
    if (input.imguiWantsMouse)
        return;
    if (input.cameraControlsEnabled) {
        if (input.button == PointerButton::Right) {
            m_dragging = true;
        } else if (input.button == PointerButton::Left) {
            if (input.controlDown) {
                m_rotatingLight = true;
                m_tilting = false;
            } else {
                m_tilting = true;
                m_rotatingLight = false;
            }
        }
        return;
    }
    if (input.button == PointerButton::Left)
        m_shaderMouse = true;
}
