#include "EffectGraph.h"

#include "GraphAlgo.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace {

std::unordered_map<int, std::vector<int>> UpstreamIds(const std::vector<std::unique_ptr<Effect>>& scene, const Effect* replacedConsumer, int replacedPin, const Effect* replacement) {
    std::unordered_map<int, std::vector<int>> upstream;
    for (const auto& node : scene) {
        if (!node)
            continue;
        std::vector<int> sources;
        const int pinCount = node->GetInputPinCount();
        for (int pin = 0; pin < pinCount; ++pin) {
            if (replacedConsumer != nullptr && node.get() == replacedConsumer && pin == replacedPin)
                continue;
            Effect* input = node->GetInputEffect(pin);
            if (input != nullptr)
                sources.push_back(input->id);
        }
        if (replacedConsumer != nullptr && node.get() == replacedConsumer && replacement != nullptr)
            sources.push_back(replacement->id);
        upstream[node->id] = std::move(sources);
    }
    if (replacement != nullptr && !upstream.count(replacement->id))
        upstream[replacement->id] = {};
    return upstream;
}

} // namespace

void ApplyUnlink(UnlinkKind kind, const std::vector<std::unique_ptr<Effect>>& scene, int nodeId, int pin) {
    for (const auto& node : scene) {
        if (!node)
            continue;
        const int pinCount = node->GetInputPinCount();
        for (int index = 0; index < pinCount; ++index) {
            const bool ownPin = node->id == nodeId && (kind == UnlinkKind::WholeNode || index == pin);
            Effect* input = node->GetInputEffect(index);
            const bool consumesTarget = kind == UnlinkKind::WholeNode && input != nullptr && input->id == nodeId;
            if (ownPin || consumesTarget)
                node->SetInputEffect(index, nullptr);
        }
    }
}

void CaptureClone(DeferredClone& slot, const Effect& source) {
    slot.effect = source.Clone();
    slot.sourceId = source.id;
    slot.pending = slot.effect != nullptr;
}

Effect* CommitClone(std::vector<std::unique_ptr<Effect>>& scene, DeferredClone& slot) {
    if (!slot.pending || !slot.effect)
        return nullptr;
    Effect* raw = slot.effect.get();
    scene.push_back(std::move(slot.effect));
    slot.pending = false;
    return raw;
}

void DestroyNodeAfterNotify(std::vector<std::unique_ptr<Effect>>& scene, int nodeId, const std::function<void(Effect*)>& notifyBeforeDestroy) {
    Effect* dying = nullptr;
    for (const auto& node : scene) {
        if (node && node->id == nodeId) {
            dying = node.get();
            break;
        }
    }
    if (dying != nullptr && notifyBeforeDestroy)
        notifyBeforeDestroy(dying);
    scene.erase(std::remove_if(scene.begin(), scene.end(), [nodeId](const std::unique_ptr<Effect>& node) {
        return node && node->id == nodeId;
    }), scene.end());
}

bool TrySetInput(const std::vector<std::unique_ptr<Effect>>& scene, Effect& consumer, int pin, Effect* source, std::string& error) {
    error.clear();
    if (pin < 0 || pin >= consumer.GetInputPinCount()) {
        error = "Pin index is out of range. The existing input was kept.";
        return false;
    }
    if (source == nullptr) {
        consumer.SetInputEffect(pin, nullptr);
        return true;
    }

    std::vector<int> ids;
    ids.reserve(scene.size() + 1);
    for (const auto& node : scene) {
        if (node)
            ids.push_back(node->id);
    }
    if (std::find(ids.begin(), ids.end(), source->id) == ids.end())
        ids.push_back(source->id);

    const GraphOrder ordered = OrderGraph(ids, UpstreamIds(scene, &consumer, pin, source));
    if (!ordered.ok) {
        error = "Cycle rejected. The existing input was kept.";
        return false;
    }
    consumer.SetInputEffect(pin, source);
    return true;
}

std::vector<Effect*> OrderScene(const std::vector<Effect*>& nodes, std::string& error) {
    error.clear();
    std::vector<int> ids;
    std::unordered_map<int, Effect*> byId;
    std::unordered_map<int, std::vector<int>> upstream;
    for (Effect* node : nodes) {
        if (node == nullptr)
            continue;
        ids.push_back(node->id);
        byId[node->id] = node;
    }
    for (int id : ids) {
        Effect* node = byId[id];
        std::vector<int> sources;
        const int pinCount = node->GetInputPinCount();
        for (int pin = 0; pin < pinCount; ++pin) {
            Effect* input = node->GetInputEffect(pin);
            if (input != nullptr && byId.count(input->id))
                sources.push_back(input->id);
        }
        upstream[id] = std::move(sources);
    }

    const GraphOrder ordered = OrderGraph(ids, upstream);
    if (!ordered.ok) {
        error = "Cycle rejected in the node graph. Rendering was skipped.";
        return {};
    }
    std::vector<Effect*> order;
    order.reserve(ordered.order.size());
    for (int id : ordered.order)
        order.push_back(byId[id]);
    return order;
}
