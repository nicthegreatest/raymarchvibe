#include "PopupTarget.h"

uint64_t PaletteOwnerRevision(uint64_t generation, bool gradientMode) {
    return (generation << 1) | (gradientMode ? 1ull : 0ull);
}

void PopupTarget::Open(const PopupOwner& owner, size_t segment) {
    m_open = true;
    m_nodeId = owner.nodeId;
    m_parameter = owner.parameter;
    m_revision = owner.revision;
    m_segment = segment;
    m_sceneEpoch = owner.sceneEpoch;
}

void PopupTarget::Close() {
    m_open = false;
    m_nodeId = -1;
    m_parameter.clear();
    m_revision = 0;
    m_segment = 0;
    m_sceneEpoch = 0;
}

std::optional<size_t> PopupTarget::SegmentIfValid(const PopupOwner& current) const {
    if (!m_open || !current.alive)
        return std::nullopt;
    if (current.nodeId != m_nodeId)
        return std::nullopt;
    if (current.parameter != m_parameter)
        return std::nullopt;
    if (current.revision != m_revision)
        return std::nullopt;
    if (current.sceneEpoch != m_sceneEpoch)
        return std::nullopt;
    if (m_segment >= current.paletteSize)
        return std::nullopt;
    return m_segment;
}

std::string ControlWidgetPath(int nodeId, const std::string& parameter, const std::string& role) {
    return std::to_string(nodeId) + "/" + parameter + "/" + role;
}

std::string WidgetLabel(const std::string& display, const std::string& role) {
    return display + "###" + role;
}

std::string WidgetRole(const std::string& widgetLabel) {
    const std::string::size_type pos = widgetLabel.rfind("###");
    if (pos == std::string::npos)
        return widgetLabel;
    return widgetLabel.substr(pos + 3);
}

std::string TransitionOverrideScope(int nodeId) {
    return "node/" + std::to_string(nodeId);
}

const char* GlobalTransitionScope() {
    return "global";
}
