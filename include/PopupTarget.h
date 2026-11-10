#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Which node and parameter a properties widget or palette popup belongs to.
// No GLFW, OpenGL, or ImGui. ImGui call sites push the same node, parameter, and role.

struct PopupOwner {
    int nodeId = -1;
    std::string parameter;
    uint64_t revision = 0;
    size_t paletteSize = 0;
    uint64_t sceneEpoch = 0;
    bool alive = false;
};

// Folds a palette generation and the gradient/harmony mode into one revision.
// A gradient switch changes the token even when the generation counter does not.
uint64_t PaletteOwnerRevision(uint64_t generation, bool gradientMode);

class PopupTarget {
public:
    void Open(const PopupOwner& owner, size_t segment);
    void Close();

    bool IsOpen() const { return m_open; }
    int NodeId() const { return m_nodeId; }
    const std::string& Parameter() const { return m_parameter; }
    size_t Segment() const { return m_segment; }

    // The segment to edit, or nothing when this frame's owner does not match
    // or the segment is past the palette. Never returns an out-of-range index.
    std::optional<size_t> SegmentIfValid(const PopupOwner& current) const;

private:
    bool m_open = false;
    int m_nodeId = -1;
    std::string m_parameter;
    uint64_t m_revision = 0;
    size_t m_segment = 0;
    uint64_t m_sceneEpoch = 0;
};

// Writes one segment only when the target is valid for this owner and the index
// is inside the vector. An invalid target does not read or write the palette.
template <typename T>
bool TryWritePaletteSegment(const PopupTarget& target, const PopupOwner& current, std::vector<T>& palette, const T& value) {
    const std::optional<size_t> segment = target.SegmentIfValid(current);
    if (!segment.has_value() || *segment >= palette.size())
        return false;
    palette[*segment] = value;
    return true;
}

// node id, then the uniform name, then the widget role. The display label is not part of it.
std::string ControlWidgetPath(int nodeId, const std::string& parameter, const std::string& role);

// Visible text plus a stable role. The role after ### is the widget id within the parameter scope.
std::string WidgetLabel(const std::string& display, const std::string& role);
std::string WidgetRole(const std::string& widgetLabel);

std::string TransitionOverrideScope(int nodeId);
const char* GlobalTransitionScope();
