#pragma once

#include "Effect.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

// Null-safe preview. Unlink must clear the pin before this runs, and a null pin must not be fetched.
inline unsigned int PreviewLinkedTexture(const Effect* linked) {
    return linked != nullptr ? static_cast<unsigned int>(linked->GetOutputTexture()) : 0;
}

enum class UnlinkKind {
    Pin,
    WholeNode
};

// Pin clears one consumer pin. WholeNode clears that node's pins and every shader or output pin fed by it.
void ApplyUnlink(UnlinkKind kind, const std::vector<std::unique_ptr<Effect>>& scene, int nodeId, int pin);

// Captured during a scene walk. Commit only after the walk finishes, so vector growth cannot free the iterator.
struct DeferredClone {
    std::unique_ptr<Effect> effect;
    int sourceId = -1;
    bool pending = false;
};

void CaptureClone(DeferredClone& slot, const Effect& source);
Effect* CommitClone(std::vector<std::unique_ptr<Effect>>& scene, DeferredClone& slot);

// Notify runs while the node is still alive. The node is destroyed only after notify returns.
void DestroyNodeAfterNotify(std::vector<std::unique_ptr<Effect>>& scene, int nodeId, const std::function<void(Effect*)>& notifyBeforeDestroy);

// Rejects a link that would cycle. On rejection the consumer's current pin is left as it was.
bool TrySetInput(const std::vector<std::unique_ptr<Effect>>& scene, Effect& consumer, int pin, Effect* source, std::string& error);

// Every node type's pins participate. A cycle returns an empty list and a non-empty error.
std::vector<Effect*> OrderScene(const std::vector<Effect*>& nodes, std::string& error);
