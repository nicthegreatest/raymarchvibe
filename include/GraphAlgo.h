#pragma once

#include <string>
#include <unordered_map>
#include <vector>

// Id graph shared by scene load and live link edits.
// `upstream[node]` lists the nodes that feed it. -1 is never stored: callers omit disconnected pins.

struct GraphOrder {
    bool ok = false;
    std::string error;
    std::vector<int> order;
};

// `ids` is the membership and the tie-break order for sources with nothing feeding them.
// A cycle yields ok == false and an empty order, never a partial schedule.
GraphOrder OrderGraph(const std::vector<int>& ids, const std::unordered_map<int, std::vector<int>>& upstream);

// Bounded walk used by output forwarding. `nodes` may contain non-outputs.
// Lookup stops when a node repeats, when the step budget is spent, or when a non-output is reached.
struct ChainNode {
    int id = -1;
    bool isOutput = false;
    int inputId = -1;
};

struct ChainResult {
    bool terminated = true;
    bool cycle = false;
    int steps = 0;
    int textureNodeId = -1;
};

ChainResult FollowOutputChain(const std::vector<ChainNode>& nodes, int startId, int maxSteps);

// Same visited-set rule as FollowOutputChain, for the live pointer graph.
// `textureOf` is called only for a node that is not an output, so an output cycle cannot recurse.
template <typename Node, typename IsOutput, typename InputOf, typename TextureOf>
unsigned int ForwardOutputTexture(Node* start, IsOutput isOutput, InputOf inputOf, TextureOf textureOf, int maxSteps, bool& hitCycle) {
    hitCycle = false;
    if (start == nullptr || maxSteps < 1) {
        hitCycle = start != nullptr;
        return 0;
    }
    std::vector<Node*> seen;
    seen.reserve(static_cast<size_t>(maxSteps));
    Node* current = start;
    int steps = 0;
    while (current != nullptr) {
        if (steps >= maxSteps) {
            hitCycle = true;
            return 0;
        }
        for (Node* prior : seen) {
            if (prior == current) {
                hitCycle = true;
                return 0;
            }
        }
        seen.push_back(current);
        ++steps;
        if (!isOutput(current))
            return textureOf(current);
        current = inputOf(current);
    }
    return 0;
}
