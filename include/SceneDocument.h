#pragma once

#include "Timeline.h"
#include "TransitionSettings.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

struct NodeSpec {
    std::string type;
    int fileId = -1;
    std::vector<int> inputIds;
    std::string imagePath;
    nlohmann::json raw;
};

struct SceneDocument {
    std::vector<NodeSpec> nodes;
    TimelineState timeline;
    TransitionSettings transition;
    bool hasTimeline = false;
    bool hasTransition = false;
};

struct ParseResult {
    bool ok = false;
    std::string error;
    SceneDocument document;
};

using AssetExistsFn = std::function<bool(const std::string& path)>;

// -1 in the id list means a disconnected pin (JSON null). Wrong element types fail the parse.
bool ReadInputIdList(const nlohmann::json& array, std::vector<int>& ids, std::string& error);
bool ReadOptionalId(const nlohmann::json& value, int& id, std::string& error);

// requireImageFiles rejects a missing imagePath. Scene load passes false: the node
// is kept and the loader warns, instead of aborting the whole file.
ParseResult ParseSceneDocument(const nlohmann::json& scene, const AssetExistsFn& assetExists, bool requireImageFiles = true);
ParseResult ParseSceneText(const std::string& text, const AssetExistsFn& assetExists, bool requireImageFiles = true);

bool SceneHasShader(const SceneDocument& document);

// The render queue is built against one scene generation. After a successful swap the old queue
// must not be read: its pointers belong to nodes that have been destroyed.
struct SceneEpoch {
    uint64_t current = 1;
    uint64_t render = 1;

    void BeginFrame() { render = current; }
    void NoteCommitted() { current += 1; }
    bool QueueUsable() const { return render != 0 && render == current; }
};

struct SessionState {
    SceneDocument document;
    TimelineState timeline;
    TransitionSettings transition;
    std::string editorText;
    SceneEpoch epoch;
    std::vector<int> renderQueueIds;
};

struct LoadCommit {
    bool committed = false;
    std::string error;
    uint64_t epoch = 0;
};

// On failure `session` is left untouched, including editor text, settings, and the epoch.
LoadCommit CommitParsedScene(SessionState& session, const ParseResult& parsed);
