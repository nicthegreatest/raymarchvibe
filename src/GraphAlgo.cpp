#include "GraphAlgo.h"

#include <queue>
#include <unordered_map>

GraphOrder OrderGraph(const std::vector<int>& ids, const std::unordered_map<int, std::vector<int>>& upstream) {
    GraphOrder result;
    std::unordered_map<int, int> indegree;
    std::unordered_map<int, std::vector<int>> forward;
    indegree.reserve(ids.size());
    for (int id : ids)
        indegree[id] = 0;

    for (int id : ids) {
        const auto found = upstream.find(id);
        if (found == upstream.end())
            continue;
        for (int sourceId : found->second) {
            if (!indegree.count(sourceId))
                continue;
            forward[sourceId].push_back(id);
            indegree[id] += 1;
        }
    }

    std::queue<int> ready;
    for (int id : ids) {
        if (indegree[id] == 0)
            ready.push(id);
    }

    while (!ready.empty()) {
        const int id = ready.front();
        ready.pop();
        result.order.push_back(id);
        for (int next : forward[id]) {
            indegree[next] -= 1;
            if (indegree[next] == 0)
                ready.push(next);
        }
    }

    if (result.order.size() != indegree.size()) {
        result.ok = false;
        result.order.clear();
        result.error = "Cycle rejected.";
        return result;
    }
    result.ok = true;
    return result;
}

ChainResult FollowOutputChain(const std::vector<ChainNode>& nodes, int startId, int maxSteps) {
    ChainResult result;
    std::unordered_map<int, const ChainNode*> byId;
    for (const ChainNode& node : nodes)
        byId[node.id] = &node;

    std::vector<int> seen;
    int current = startId;
    while (current != -1) {
        if (result.steps >= maxSteps) {
            result.cycle = true;
            result.terminated = true;
            return result;
        }
        for (int prior : seen) {
            if (prior == current) {
                result.cycle = true;
                result.terminated = true;
                return result;
            }
        }
        const auto found = byId.find(current);
        if (found == byId.end()) {
            result.terminated = true;
            return result;
        }
        seen.push_back(current);
        result.steps += 1;
        if (!found->second->isOutput) {
            result.textureNodeId = current;
            result.cycle = false;
            result.terminated = true;
            return result;
        }
        current = found->second->inputId;
    }
    result.terminated = true;
    result.textureNodeId = -1;
    return result;
}
