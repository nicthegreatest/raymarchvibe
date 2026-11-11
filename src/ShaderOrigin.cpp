#include "ShaderOrigin.h"

#include <filesystem>

namespace {

std::string TypeError(const std::string& field, const char* expected) {
    return field + " must be " + expected + ". The scene was not replaced.";
}

bool IsShadertoyLocator(const std::string& locator) {
    return locator.rfind("shadertoy://", 0) == 0;
}

bool IsProjectShadersAlias(const std::string& locator) {
    return locator == "/shaders" || locator.rfind("/shaders/", 0) == 0;
}

} // namespace

std::string OriginKindName(ShaderOriginKind kind) {
    switch (kind) {
    case ShaderOriginKind::File:
        return "file";
    case ShaderOriginKind::Remote:
        return "remote";
    case ShaderOriginKind::Dynamic:
        return "dynamic";
    case ShaderOriginKind::None:
        break;
    }
    return "none";
}

ShaderOriginKind OriginKindFromName(const std::string& name, bool& known) {
    known = true;
    if (name == "none")
        return ShaderOriginKind::None;
    if (name == "file")
        return ShaderOriginKind::File;
    if (name == "remote")
        return ShaderOriginKind::Remote;
    if (name == "dynamic")
        return ShaderOriginKind::Dynamic;
    known = false;
    return ShaderOriginKind::None;
}

ShaderOrigin OriginFromLocator(const std::string& locator) {
    ShaderOrigin origin;
    origin.locator = locator;
    if (locator.empty()) {
        origin.kind = ShaderOriginKind::None;
        return origin;
    }
    if (locator == "dynamic_source") {
        origin.kind = ShaderOriginKind::Dynamic;
        return origin;
    }
    if (IsShadertoyLocator(locator)) {
        origin.kind = ShaderOriginKind::Remote;
        origin.remoteId = locator.substr(std::string("shadertoy://").size());
        return origin;
    }
    origin.kind = ShaderOriginKind::File;
    return origin;
}

ShaderOrigin MakeFileOrigin(const std::string& path) {
    return OriginFromLocator(path);
}

ShaderOrigin MakeRemoteOrigin(const std::string& shadertoyId, const std::string& passName) {
    ShaderOrigin origin;
    origin.kind = ShaderOriginKind::Remote;
    origin.remoteId = shadertoyId;
    origin.passName = passName;
    origin.locator = "shadertoy://" + shadertoyId;
    return origin;
}

ShaderOrigin MakeDynamicOrigin() {
    ShaderOrigin origin;
    origin.kind = ShaderOriginKind::Dynamic;
    origin.locator = "dynamic_source";
    return origin;
}

ShaderOrigin OriginAfterLoadingText(const ShaderOrigin& current) {
    return current;
}

bool HotReloadEligible(const ShaderOrigin& origin) {
    return origin.kind == ShaderOriginKind::File && !origin.locator.empty();
}

nlohmann::json OriginToJson(const ShaderOrigin& origin) {
    nlohmann::json value;
    value["kind"] = OriginKindName(origin.kind);
    value["locator"] = origin.locator;
    value["remoteId"] = origin.remoteId;
    value["pass"] = origin.passName;
    return value;
}

bool OriginFromJson(const nlohmann::json& value, ShaderOrigin& origin, std::string& error) {
    origin = ShaderOrigin{};
    if (!value.is_object()) {
        error = TypeError("shaderOrigin", "an object");
        return false;
    }
    if (value.contains("kind")) {
        if (!value["kind"].is_string()) {
            error = TypeError("shaderOrigin kind", "a string");
            return false;
        }
        bool known = false;
        origin.kind = OriginKindFromName(value["kind"].get<std::string>(), known);
        if (!known) {
            error = "shaderOrigin kind must be none, file, remote, or dynamic. The scene was not replaced.";
            return false;
        }
    }
    if (value.contains("locator")) {
        if (!value["locator"].is_string()) {
            error = TypeError("shaderOrigin locator", "a string");
            return false;
        }
        origin.locator = value["locator"].get<std::string>();
    }
    if (value.contains("remoteId")) {
        if (!value["remoteId"].is_string()) {
            error = TypeError("shaderOrigin remoteId", "a string");
            return false;
        }
        origin.remoteId = value["remoteId"].get<std::string>();
    }
    if (value.contains("pass")) {
        if (!value["pass"].is_string()) {
            error = TypeError("shaderOrigin pass", "a string");
            return false;
        }
        origin.passName = value["pass"].get<std::string>();
    }
    if (!value.contains("kind")) {
        const ShaderOrigin inferred = OriginFromLocator(origin.locator);
        origin.kind = inferred.kind;
        if (origin.remoteId.empty())
            origin.remoteId = inferred.remoteId;
    }
    if (origin.kind == ShaderOriginKind::Remote && origin.locator.empty() && !origin.remoteId.empty())
        origin.locator = "shadertoy://" + origin.remoteId;
    return true;
}

ShadertoyImagePass ReadShadertoyImagePass(const nlohmann::json& apiJson) {
    ShadertoyImagePass pass;
    if (!apiJson.is_object() || !apiJson.contains("Shader") || !apiJson["Shader"].is_object())
        return pass;
    const nlohmann::json& shader = apiJson["Shader"];
    if (!shader.contains("renderpass") || !shader["renderpass"].is_array() || shader["renderpass"].empty())
        return pass;
    const nlohmann::json& first = shader["renderpass"][0];
    if (!first.is_object() || !first.contains("code") || !first["code"].is_string())
        return pass;
    pass.ok = true;
    pass.code = first["code"].get<std::string>();
    if (first.contains("name") && first["name"].is_string())
        pass.passName = first["name"].get<std::string>();
    return pass;
}

LocateResult ResolveShaderLocator(const LocateRequest& request, const ShaderFileExistsFn& exists) {
    LocateResult result;
    const std::string& locator = request.locator;
    if (locator.empty() || locator == "dynamic_source" || IsShadertoyLocator(locator)) {
        result.error = "Not a file locator.";
        return result;
    }

    auto found = [&](const std::filesystem::path& path) {
        result.ok = true;
        result.path = path.lexically_normal().string();
        return result;
    };

    if (IsProjectShadersAlias(locator)) {
        if (request.projectShadersFolder.empty()) {
            result.error = "Missing shader file '" + locator + "'.";
            return result;
        }
        std::string rest;
        if (locator.size() > std::string("/shaders/").size())
            rest = locator.substr(std::string("/shaders/").size());
        const std::filesystem::path candidate = std::filesystem::path(request.projectShadersFolder) / rest;
        if (exists && exists(candidate.string()))
            return found(candidate);
        result.error = "Missing shader file '" + locator + "'.";
        return result;
    }

    const std::filesystem::path asGiven(locator);
    if (asGiven.is_absolute()) {
        if (exists && exists(locator))
            return found(asGiven);
        result.error = "Missing shader file '" + locator + "'.";
        return result;
    }

    if (!request.sceneFolder.empty()) {
        const std::filesystem::path inScene = std::filesystem::path(request.sceneFolder) / asGiven;
        if (exists && exists(inScene.string()))
            return found(inScene);
    }
    if (!request.currentFolder.empty()) {
        const std::filesystem::path inCurrent = std::filesystem::path(request.currentFolder) / asGiven;
        if (exists && exists(inCurrent.string())) {
            if (!request.sceneFolder.empty())
                result.warning = "Shader '" + locator + "' was not next to the scene. Using the working folder copy.";
            return found(inCurrent);
        }
    }
    if (exists && exists(locator))
        return found(asGiven);

    result.error = "Missing shader file '" + locator + "'.";
    return result;
}
