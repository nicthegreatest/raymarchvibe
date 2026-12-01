#include "PerformLayout.h"

#include <cmath>

float PerformPanelWidth(float workSizeX) {
    if (!(workSizeX > 1.0f))
        return 1.0f;
    return workSizeX < kPerformPanelWidth ? workSizeX : kPerformPanelWidth;
}

ViewportFit FitViewportPreserveAspect(int destX, int destY, int destW, int destH,
                                      int contentW, int contentH) {
    ViewportFit fit;
    fit.x = destX;
    fit.y = destY;
    if (destW <= 0 || destH <= 0 || contentW <= 0 || contentH <= 0)
        return fit;

    // destW/destH <= contentW/contentH  <=>  dest is relatively taller  => letterbox.
    const long long destW_ll = destW;
    const long long destH_ll = destH;
    const long long contentW_ll = contentW;
    const long long contentH_ll = contentH;
    if (destW_ll * contentH_ll <= destH_ll * contentW_ll) {
        const int height = static_cast<int>((destW_ll * contentH_ll) / contentW_ll);
        fit.width = destW;
        fit.height = height;
        fit.y = destY + (destH - height) / 2;
    } else {
        const int width = static_cast<int>((destH_ll * contentW_ll) / contentH_ll);
        fit.width = width;
        fit.height = destH;
        fit.x = destX + (destW - width) / 2;
    }
    return fit;
}

ViewportFit ImGuiRectToFramebufferViewport(float x, float y, float w, float h,
                                           float scaleX, float scaleY,
                                           int framebufferHeight) {
    ViewportFit out;
    if (!(w > 0.0f) || !(h > 0.0f) || framebufferHeight < 0)
        return out;
    if (!(scaleX > 0.0f))
        scaleX = 1.0f;
    if (!(scaleY > 0.0f))
        scaleY = 1.0f;

    const int left = static_cast<int>(std::floor(static_cast<double>(x) * static_cast<double>(scaleX)));
    const int right = static_cast<int>(std::floor(static_cast<double>(x + w) * static_cast<double>(scaleX)));
    const int top = static_cast<int>(std::floor(static_cast<double>(y) * static_cast<double>(scaleY)));
    const int bottom = static_cast<int>(std::floor(static_cast<double>(y + h) * static_cast<double>(scaleY)));
    out.x = left;
    out.width = right - left;
    out.height = bottom - top;
    out.y = framebufferHeight - bottom;
    return out;
}

void MapCursorToIMouse(float cursorX, float cursorY,
                       float windowW, float windowH,
                       float fitX, float fitY, float fitW, float fitH,
                       float& mouseX, float& mouseY) {
    if (!(fitW > 0.0f) || !(fitH > 0.0f) || !(windowW > 0.0f) || !(windowH > 0.0f)) {
        mouseX = cursorX;
        mouseY = windowH - cursorY;
        return;
    }
    mouseX = (cursorX - fitX) * (windowW / fitW);
    mouseY = ((windowH - cursorY) - fitY) * (windowH / fitH);
}

void PerformLayout::ToggleGraph() {
    m_graphVisible = !m_graphVisible;
}

void PerformLayout::ToggleHelp() {
    m_helpVisible = !m_helpVisible;
}

void PerformLayout::ToggleKeyMap() {
    m_keyMapVisible = !m_keyMapVisible;
}

void PerformLayout::SetPerformVisible(bool visible) {
    m_performVisible = visible;
}

void PerformLayout::SetGraphVisible(bool visible) {
    m_graphVisible = visible;
}

void PerformLayout::SetHelpVisible(bool visible) {
    m_helpVisible = visible;
}

void PerformLayout::SetKeyMapVisible(bool visible) {
    m_keyMapVisible = visible;
}

void PerformLayout::CloseGraph() {
    m_graphVisible = false;
}

void PerformLayout::AssignActiveNode(int nodeId) {
    m_activeNodeId = nodeId < 0 ? kNoPerformNode : nodeId;
}

bool PerformLayout::ClickNode(int nodeId) {
    if (nodeId < 0 || m_activeNodeId == nodeId)
        return false;
    m_activeNodeId = nodeId;
    return true;
}

void PerformLayout::AddNodeWithoutSwitch(int addedNodeId) {
    (void)addedNodeId;
}

void PerformLayout::NoteGraphSelection(const GraphSelection& selection) {
    if (selection.kind == GraphSelectionKind::Single)
        ClickNode(selection.nodeId);
}

bool PerformLayout::RemoveNode(int nodeId) {
    if (nodeId < 0 || m_activeNodeId != nodeId)
        return false;
    m_activeNodeId = kNoPerformNode;
    return true;
}
