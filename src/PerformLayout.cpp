#include "PerformLayout.h"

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
