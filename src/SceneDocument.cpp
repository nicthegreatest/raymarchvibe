#include "SceneDocument.h"

#include "GraphAlgo.h"
#include "ShaderStateIO.h"

#include <unordered_map>
#include <unordered_set>

namespace {

std::string TypeError(const std::string& field, const char* expected) {
    return field + " must be " + expected + ". The scene was not replaced.";
}

bool CheckOptionalString(const nlohmann::json& object, const char* key, std::string& error) {
    if (!object.contains(key))
        return true;
    if (!object[key].is_string()) {
        error = TypeError(key, "a string");
        return false;
    }
    return true;
}

bool CheckOptionalNumber(const nlohmann::json& object, const char* key, std::string& error) {
    if (!object.contains(key))
        return true;
    if (!object[key].is_number()) {
        error = TypeError(key, "a number");
        return false;
    }
    return true;
}

bool CheckOptionalBool(const nlohmann::json& object, const char* key, std::string& error) {
    if (!object.contains(key))
        return true;
    if (!object[key].is_boolean()) {
        error = TypeError(key, "a boolean");
        return false;
    }
    return true;
}

bool CheckOptionalInteger(const nlohmann::json& object, const char* key, std::string& error) {
    if (!object.contains(key))
        return true;
    if (!object[key].is_number_integer()) {
        error = TypeError(key, "an integer");
        return false;
    }
    return true;
}

bool ReadTransitionStrict(const nlohmann::json& object, TransitionSettings& settings, bool readOverride, std::string& error) {
    if (!object.is_object()) {
        error = "A transition must be a JSON object. The scene was not replaced.";
        return false;
    }
    if (object.contains("type")) {
        if (!object["type"].is_string()) {
            error = TypeError("transition type", "a string");
            return false;
        }
        settings.type = object["type"].get<std::string>();
        if (settings.type.empty())
            settings.type = "cut";
    }
    if (object.contains("duration")) {
        if (!object["duration"].is_number()) {
            error = TypeError("transition duration", "a number");
            return false;
        }
        settings.duration = ClampTransitionDuration(object["duration"].get<float>());
    }
    if (object.contains("easing")) {
        if (!object["easing"].is_string()) {
            error = TypeError("transition easing", "a string");
            return false;
        }
        settings.easing = TransitionEasingFromName(object["easing"].get<std::string>());
    }
    if (readOverride && object.contains("overrideGlobal")) {
        if (!object["overrideGlobal"].is_boolean()) {
            error = TypeError("transition overrideGlobal", "a boolean");
            return false;
        }
        settings.overrideGlobal = object["overrideGlobal"].get<bool>();
    }
    return true;
}

bool CheckCommonFields(const nlohmann::json& effect, std::string& error) {
    if (!CheckOptionalString(effect, "name", error))
        return false;
    if (!CheckOptionalNumber(effect, "startTime", error))
        return false;
    if (!CheckOptionalNumber(effect, "endTime", error))
        return false;
    if (!CheckOptionalInteger(effect, "track", error))
        return false;
    if (!CheckOptionalBool(effect, "isShadertoyMode", error))
        return false;
    if (!CheckOptionalString(effect, "sourceFilePath", error))
        return false;
    if (!CheckOptionalString(effect, "sourceCode", error))
        return false;
    if (effect.contains("control_values") && !effect["control_values"].is_object()) {
        error = TypeError("control_values", "an object");
        return false;
    }
    if (!ValidateOptionalShaderFields(effect, error))
        return false;
    return true;
}

} // namespace

bool ReadOptionalId(const nlohmann::json& value, int& id, std::string& error) {
    if (value.is_null()) {
        id = -1;
        return true;
    }
    if (value.is_number_integer()) {
        id = value.get<int>();
        return true;
    }
    error = "An input id must be a number or null.";
    return false;
}

bool ReadInputIdList(const nlohmann::json& array, std::vector<int>& ids, std::string& error) {
    ids.clear();
    if (!array.is_array()) {
        error = "input_ids must be an array.";
        return false;
    }
    ids.reserve(array.size());
    for (const auto& entry : array) {
        int id = -1;
        if (!ReadOptionalId(entry, id, error))
            return false;
        ids.push_back(id);
    }
    return true;
}

bool SceneHasShader(const SceneDocument& document) {
    for (const NodeSpec& node : document.nodes) {
        if (node.type == "ShaderEffect")
            return true;
    }
    return false;
}

ParseResult ParseSceneDocument(const nlohmann::json& scene, const AssetExistsFn& assetExists, bool requireImageFiles) {
    ParseResult result;
    if (!scene.is_object()) {
        result.error = "Scene file must be a JSON object. The scene was not replaced.";
        return result;
    }

    if (scene.contains("timelineState")) {
        result.document.hasTimeline = true;
        try {
            result.document.timeline = scene["timelineState"].get<TimelineState>();
        } catch (const nlohmann::json::exception& exception) {
            result.error = std::string("Invalid timelineState. The scene was not replaced. ") + exception.what();
            return result;
        }
    }

    if (scene.contains("transition")) {
        result.document.hasTransition = true;
        if (!ReadTransitionStrict(scene["transition"], result.document.transition, false, result.error))
            return result;
    }

    if (scene.contains("effects") && !scene["effects"].is_array()) {
        result.error = "effects must be an array. The scene was not replaced.";
        return result;
    }

    const auto effects = scene.contains("effects") ? scene["effects"] : nlohmann::json::array();
    std::unordered_set<int> ids;
    for (const auto& effectJson : effects) {
        if (!effectJson.is_object()) {
            result.error = "Each effect must be a JSON object. The scene was not replaced.";
            return result;
        }
        if (!effectJson.contains("type") || !effectJson["type"].is_string()) {
            result.error = "Each effect needs a string type. The scene was not replaced.";
            return result;
        }
        if (!effectJson.contains("id") || !effectJson["id"].is_number_integer()) {
            result.error = "Each effect needs an integer id. The scene was not replaced.";
            return result;
        }

        NodeSpec spec;
        spec.type = effectJson["type"].get<std::string>();
        spec.fileId = effectJson["id"].get<int>();
        spec.raw = effectJson;
        if (!ids.insert(spec.fileId).second) {
            result.error = "Duplicate node id " + std::to_string(spec.fileId) + ". The scene was not replaced.";
            return result;
        }
        if (spec.type != "ShaderEffect" && spec.type != "OutputNode" && spec.type != "ImageEffect") {
            result.error = "Unknown node type '" + spec.type + "'. The scene was not replaced.";
            return result;
        }
        if (!CheckCommonFields(effectJson, result.error))
            return result;

        if (spec.type == "ShaderEffect" && effectJson.contains("input_ids")) {
            if (!ReadInputIdList(effectJson["input_ids"], spec.inputIds, result.error)) {
                result.error += " The scene was not replaced.";
                return result;
            }
        } else if (spec.type == "OutputNode" && effectJson.contains("input_id")) {
            int inputId = -1;
            if (!ReadOptionalId(effectJson["input_id"], inputId, result.error)) {
                result.error += " The scene was not replaced.";
                return result;
            }
            spec.inputIds.push_back(inputId);
        } else if (spec.type == "ImageEffect") {
            if (!effectJson.contains("imagePath") || !effectJson["imagePath"].is_string()) {
                result.error = "ImageEffect requires a string imagePath. The scene was not replaced.";
                return result;
            }
            spec.imagePath = effectJson["imagePath"].get<std::string>();
            const bool exists = assetExists && assetExists(spec.imagePath);
            // An empty path is still a broken scene. A missing file is optional so
            // Load Scene can keep the node and warn instead of dropping the graph.
            if (spec.imagePath.empty() || (requireImageFiles && !exists)) {
                result.error = "Missing image asset '" + spec.imagePath + "'. The scene was not replaced.";
                return result;
            }
        }

        if (effectJson.contains("transitionIn")) {
            TransitionSettings transitionIn;
            if (!ReadTransitionStrict(effectJson["transitionIn"], transitionIn, true, result.error))
                return result;
        }

        result.document.nodes.push_back(std::move(spec));
    }

    for (const NodeSpec& spec : result.document.nodes) {
        for (int inputId : spec.inputIds) {
            if (inputId < 0)
                continue;
            if (!ids.count(inputId)) {
                result.error = "Unresolved input " + std::to_string(inputId) + " on node " + std::to_string(spec.fileId) + ". The scene was not replaced.";
                return result;
            }
        }
    }

    std::vector<int> orderIds;
    std::unordered_map<int, std::vector<int>> upstream;
    orderIds.reserve(result.document.nodes.size());
    for (const NodeSpec& spec : result.document.nodes) {
        orderIds.push_back(spec.fileId);
        std::vector<int> sources;
        for (int inputId : spec.inputIds) {
            if (inputId >= 0)
                sources.push_back(inputId);
        }
        upstream[spec.fileId] = std::move(sources);
    }
    const GraphOrder ordered = OrderGraph(orderIds, upstream);
    if (!ordered.ok) {
        result.error = "Cycle rejected. The scene was not replaced.";
        return result;
    }

    result.ok = true;
    return result;
}

ParseResult ParseSceneText(const std::string& text, const AssetExistsFn& assetExists, bool requireImageFiles) {
    try {
        const nlohmann::json scene = nlohmann::json::parse(text);
        return ParseSceneDocument(scene, assetExists, requireImageFiles);
    } catch (const nlohmann::json::exception& exception) {
        ParseResult result;
        result.error = std::string("Error parsing scene file. The scene was not replaced. ") + exception.what();
        return result;
    }
}

LoadCommit CommitParsedScene(SessionState& session, const ParseResult& parsed) {
    LoadCommit commit;
    commit.epoch = session.epoch.current;
    if (!parsed.ok) {
        commit.committed = false;
        commit.error = parsed.error.empty() ? "The scene was not replaced." : parsed.error;
        return commit;
    }

    session.document = parsed.document;
    if (parsed.document.hasTimeline)
        session.timeline = parsed.document.timeline;
    session.transition = parsed.document.hasTransition ? parsed.document.transition : TransitionSettings{};
    session.epoch.NoteCommitted();
    session.renderQueueIds.clear();
    commit.committed = true;
    commit.epoch = session.epoch.current;
    return commit;
}
