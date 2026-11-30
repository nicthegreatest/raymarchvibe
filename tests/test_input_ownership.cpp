#include "check.h"

#include "InputOwnership.h"

namespace {

bool AllClear(const CameraGestureState& state) {
    return !state.Dragging() && !state.Tilting() && !state.RotatingLight() && !state.ShaderMouse() && !state.Any();
}

GestureInput Press(PointerButton button, bool control, bool wantsMouse, bool camera) {
    GestureInput input;
    input.event = GestureEvent::Press;
    input.button = button;
    input.controlDown = control;
    input.imguiWantsMouse = wantsMouse;
    input.cameraControlsEnabled = camera;
    return input;
}

GestureInput Release(PointerButton button, bool wantsMouse, bool camera) {
    GestureInput input = Press(button, false, wantsMouse, camera);
    input.event = GestureEvent::Release;
    return input;
}

void ShortcutsRespectTextAndCanvas() {
    CHECK(!ShortcutAllowed(ShortcutKey::Delete, true, true));
    CHECK(!ShortcutAllowed(ShortcutKey::Space, true, true));
    CHECK(!ShortcutAllowed(ShortcutKey::F1, true, false));
    CHECK(!ShortcutAllowed(ShortcutKey::F2, true, false));
    CHECK(!ShortcutAllowed(ShortcutKey::F3, true, false));
    CHECK(!ShortcutAllowed(ShortcutKey::F4, true, false));
    CHECK(!ShortcutAllowed(ShortcutKey::F6, true, false));
    CHECK(!ShortcutAllowed(ShortcutKey::F7, true, false));

    CHECK(ShortcutAllowed(ShortcutKey::Space, false, false));
    CHECK(ShortcutAllowed(ShortcutKey::F1, false, false));
    CHECK(ShortcutAllowed(ShortcutKey::F2, false, false));
    CHECK(ShortcutAllowed(ShortcutKey::F3, false, false));
    CHECK(ShortcutAllowed(ShortcutKey::F4, false, false));
    CHECK(ShortcutAllowed(ShortcutKey::F6, false, false));
    CHECK(ShortcutAllowed(ShortcutKey::F7, false, false));

    CHECK(!ShortcutAllowed(ShortcutKey::Delete, false, false));
    CHECK(ShortcutAllowed(ShortcutKey::Delete, false, true));
}

void HeldKeyFiresOnce() {
    KeyLatch latch;
    CHECK(latch.Poll(true, true));
    CHECK(!latch.Poll(true, true));
    CHECK(!latch.Poll(true, true));
    CHECK(!latch.Poll(false, true));
    CHECK(latch.Poll(true, true));

    KeyLatch blocked;
    CHECK(!blocked.Poll(true, false));
    CHECK(!blocked.Poll(true, true));
    CHECK(!blocked.Poll(false, true));
    CHECK(blocked.Poll(true, true));
}

void ReleaseOverPanelEndsTheGesture() {
    CameraGestureState state;
    state.Apply(Press(PointerButton::Left, false, false, true));
    CHECK(state.Tilting());
    state.Apply(Release(PointerButton::Left, true, true));
    CHECK(AllClear(state));

    state.Apply(Press(PointerButton::Right, false, false, true));
    CHECK(state.Dragging());
    state.Apply(Release(PointerButton::Right, true, true));
    CHECK(AllClear(state));

    state.Apply(Press(PointerButton::Left, true, false, true));
    CHECK(state.RotatingLight());
    CHECK(!state.Tilting());
    state.Apply(Release(PointerButton::Left, true, true));
    CHECK(AllClear(state));

    state.Apply(Press(PointerButton::Left, false, false, false));
    CHECK(state.ShaderMouse());
    CHECK(!state.Tilting());
    state.Apply(Release(PointerButton::Left, true, false));
    CHECK(AllClear(state));
}

void FocusLossAndDisableEndEveryGesture() {
    CameraGestureState focus;
    focus.Apply(Press(PointerButton::Right, false, false, true));
    focus.Apply(Press(PointerButton::Left, false, false, true));
    CHECK(focus.Dragging());
    CHECK(focus.Tilting());
    GestureInput lost;
    lost.event = GestureEvent::FocusLost;
    lost.imguiWantsMouse = true;
    focus.Apply(lost);
    CHECK(AllClear(focus));

    CameraGestureState disabled;
    disabled.Apply(Press(PointerButton::Left, true, false, true));
    CHECK(disabled.RotatingLight());
    GestureInput turnOff;
    turnOff.event = GestureEvent::Disable;
    turnOff.imguiWantsMouse = true;
    disabled.Apply(turnOff);
    CHECK(AllClear(disabled));

    CameraGestureState shader;
    shader.Apply(Press(PointerButton::Left, false, false, false));
    CHECK(shader.ShaderMouse());
    shader.Apply(lost);
    CHECK(AllClear(shader));
    shader.Apply(Press(PointerButton::Left, false, false, false));
    shader.Apply(turnOff);
    CHECK(AllClear(shader));
}

void PressOverImGuiDoesNotStart() {
    CameraGestureState state;
    state.Apply(Press(PointerButton::Left, false, true, true));
    state.Apply(Press(PointerButton::Left, true, true, true));
    state.Apply(Press(PointerButton::Right, false, true, true));
    state.Apply(Press(PointerButton::Left, false, true, false));
    CHECK(AllClear(state));
    CHECK(AppMayReadPointer(true) == false);
    CHECK(AppMayReadPointer(false) == true);
}

void RightReleaseLeavesTheOrbit() {
    CameraGestureState state;
    state.Apply(Press(PointerButton::Right, false, false, true));
    state.Apply(Press(PointerButton::Left, false, false, true));
    state.Apply(Release(PointerButton::Right, true, true));
    CHECK(!state.Dragging());
    CHECK(state.Tilting());
    state.Apply(Release(PointerButton::Left, true, true));
    CHECK(AllClear(state));
}

} // namespace

void TestInputOwnership() {
    ShortcutsRespectTextAndCanvas();
    HeldKeyFiresOnce();
    ReleaseOverPanelEndsTheGesture();
    FocusLossAndDisableEndEveryGesture();
    PressOverImGuiDoesNotStart();
    RightReleaseLeavesTheOrbit();
}
