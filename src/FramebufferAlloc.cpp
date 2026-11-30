#include "FramebufferAlloc.h"

namespace {

bool CreatedAny(const FramebufferObjects& objects) {
    return objects.fbo != 0 || objects.colour != 0 || objects.depthStencil != 0;
}

bool CreatedAll(const FramebufferObjects& objects) {
    return objects.fbo != 0 && objects.colour != 0 && objects.depthStencil != 0;
}

void DeleteCreated(const FramebufferDeleteFn& deleteFn, const FramebufferObjects& objects, bool& leaked) {
    if (!CreatedAny(objects))
        return;
    if (deleteFn)
        deleteFn(objects.fbo, objects.colour, objects.depthStencil);
    else
        leaked = true;
}

} // namespace

FramebufferResizeResult ResizeTarget(
    const FramebufferTarget& current,
    int requestedWidth,
    int requestedHeight,
    const FramebufferAllocateFn& allocateFn,
    const FramebufferCompleteFn& completeFn,
    const FramebufferDeleteFn& deleteFn) {
    FramebufferResizeResult result;
    result.target = current;

    if (requestedWidth <= 0 || requestedHeight <= 0) {
        result.error = "invalid size";
        return result;
    }

    // Load() retries the stored size. That must not drop a picture that is
    // already complete at that size.
    if (current.complete
        && current.fbo != 0
        && current.colour != 0
        && current.depthStencil != 0
        && current.width == requestedWidth
        && current.height == requestedHeight) {
        result.ok = true;
        return result;
    }

    if (!allocateFn) {
        result.error = "allocation failed";
        return result;
    }

    const FramebufferObjects created = allocateFn(requestedWidth, requestedHeight);
    if (!CreatedAll(created)) {
        DeleteCreated(deleteFn, created, result.leaked);
        result.error = "allocation failed";
        result.target = current;
        return result;
    }

    FramebufferCompleteness status;
    if (completeFn)
        status = completeFn(created.fbo, created.colour, created.depthStencil);
    else
        status.status = "framebuffer incomplete";

    if (!status.complete) {
        if (status.status.empty())
            status.status = "framebuffer incomplete";
        DeleteCreated(deleteFn, created, result.leaked);
        result.error = status.status;
        result.target = current;
        return result;
    }

    result.ok = true;
    result.target.fbo = created.fbo;
    result.target.colour = created.colour;
    result.target.depthStencil = created.depthStencil;
    result.target.width = requestedWidth;
    result.target.height = requestedHeight;
    result.target.complete = true;
    result.target.generation = current.generation + 1;
    result.retired.fbo = current.fbo;
    result.retired.colour = current.colour;
    result.retired.depthStencil = current.depthStencil;

    // Swap is already reflected in result.target. Retire the previous objects after that.
    if (result.retired.Any()) {
        if (deleteFn)
            deleteFn(result.retired.fbo, result.retired.colour, result.retired.depthStencil);
        else
            result.leaked = true;
    }
    return result;
}

bool FramebufferFailureNote::Remember(int width, int height, const std::string& status) {
    if (m_set && m_width == width && m_height == height && m_status == status)
        return false;
    m_set = true;
    m_width = width;
    m_height = height;
    m_status = status;
    return true;
}

void FramebufferFailureNote::Clear() {
    m_set = false;
    m_width = 0;
    m_height = 0;
    m_status.clear();
}
