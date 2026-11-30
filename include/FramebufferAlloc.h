#pragma once

#include <cstdint>
#include <functional>
#include <string>

// Failure-atomic resize of one framebuffer target.
//
// Tokens are integer stand-ins for GL names. Zero means "no object".
// This unit does not call OpenGL. The caller allocates, checks completeness,
// and deletes. A resize builds a candidate first. The live target and its
// size change only after that candidate is complete. A failed attempt deletes
// every candidate token and leaves the previous target alone.
//
// A colour token is not an identity. BorrowColour records the token and the
// target generation; BorrowIsLive is false after a successful swap or after
// ReleaseTarget, even if a later object is handed the same number.

struct FramebufferTarget {
    std::uint32_t fbo = 0;
    std::uint32_t colour = 0;
    std::uint32_t depthStencil = 0;
    int width = 0;
    int height = 0;
    bool complete = false;
    std::uint64_t generation = 0;
};

struct FramebufferObjects {
    std::uint32_t fbo = 0;
    std::uint32_t colour = 0;
    std::uint32_t depthStencil = 0;
};

struct FramebufferCompleteness {
    bool complete = false;
    // Empty when complete. On failure, a framebuffer status or an allocation error.
    std::string status;
};

struct FramebufferRetired {
    std::uint32_t fbo = 0;
    std::uint32_t colour = 0;
    std::uint32_t depthStencil = 0;

    bool Any() const {
        return fbo != 0 || colour != 0 || depthStencil != 0;
    }
};

struct FramebufferResizeResult {
    bool ok = false;
    FramebufferTarget target;
    // Previous objects. Already passed to deleteFn when one was provided.
    FramebufferRetired retired;
    std::string error;
    // True when a created or retired object was not passed to deleteFn.
    bool leaked = false;
};

using FramebufferAllocateFn = std::function<FramebufferObjects(int width, int height)>;
using FramebufferCompleteFn = std::function<FramebufferCompleteness(std::uint32_t fbo, std::uint32_t colour, std::uint32_t depthStencil)>;
using FramebufferDeleteFn = std::function<void(std::uint32_t fbo, std::uint32_t colour, std::uint32_t depthStencil)>;

// Non-positive sizes do not allocate. A complete target already at this size
// is left untouched. Otherwise allocateFn creates a candidate without the
// caller having to drop `current`. Any zero token is an allocation failure.
// completeFn runs only when all three tokens are non-zero; a false result
// deletes the candidate. Success installs the candidate, then deletes the
// previous objects.
FramebufferResizeResult ResizeTarget(
    const FramebufferTarget& current,
    int requestedWidth,
    int requestedHeight,
    const FramebufferAllocateFn& allocateFn,
    const FramebufferCompleteFn& completeFn,
    const FramebufferDeleteFn& deleteFn);

struct FramebufferBorrow {
    std::uint32_t token = 0;
    std::uint64_t generation = 0;
};

inline FramebufferBorrow BorrowColour(const FramebufferTarget& target) {
    return FramebufferBorrow{target.colour, target.generation};
}

inline bool BorrowIsLive(const FramebufferBorrow& borrow, const FramebufferTarget& target) {
    return borrow.token != 0
        && target.complete
        && borrow.token == target.colour
        && borrow.generation == target.generation;
}

// Drops the live tokens out of `target`. The caller deletes `retired`.
inline FramebufferRetired ReleaseTarget(FramebufferTarget& target) {
    FramebufferRetired retired;
    retired.fbo = target.fbo;
    retired.colour = target.colour;
    retired.depthStencil = target.depthStencil;
    target = FramebufferTarget{};
    return retired;
}

// One report per distinct failure until a success or a different size or status.
class FramebufferFailureNote {
public:
    // True when this failure should be logged.
    bool Remember(int width, int height, const std::string& status);
    void Clear();

private:
    bool m_set = false;
    int m_width = 0;
    int m_height = 0;
    std::string m_status;
};
