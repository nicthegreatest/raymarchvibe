#pragma once

#include <functional>
#include <string>
#include <nlohmann/json.hpp>

// Where a shader node's text came from. The node name is not part of this.
// Remote is one Shadertoy id plus the pass that supplied the text. It does not
// mean the node renders more than one pass.
enum class ShaderOriginKind {
    None,
    File,
    Remote,
    Dynamic
};

struct ShaderOrigin {
    ShaderOriginKind kind = ShaderOriginKind::None;
    std::string locator;
    std::string remoteId;
    std::string passName;

    bool operator==(const ShaderOrigin& other) const {
        return kind == other.kind && locator == other.locator && remoteId == other.remoteId && passName == other.passName;
    }
};

ShaderOrigin OriginFromLocator(const std::string& locator);
std::string OriginKindName(ShaderOriginKind kind);
ShaderOriginKind OriginKindFromName(const std::string& name, bool& known);

ShaderOrigin MakeFileOrigin(const std::string& path);
ShaderOrigin MakeRemoteOrigin(const std::string& shadertoyId, const std::string& passName);
ShaderOrigin MakeDynamicOrigin();

// Loading or refreshing text must not replace a file or remote locator.
ShaderOrigin OriginAfterLoadingText(const ShaderOrigin& current);

bool HotReloadEligible(const ShaderOrigin& origin);

nlohmann::json OriginToJson(const ShaderOrigin& origin);
bool OriginFromJson(const nlohmann::json& value, ShaderOrigin& origin, std::string& error);

// First render pass only. A later pass in the same response is not returned.
struct ShadertoyImagePass {
    bool ok = false;
    std::string code;
    std::string passName;
};

ShadertoyImagePass ReadShadertoyImagePass(const nlohmann::json& apiJson);

struct LocateRequest {
    std::string locator;
    std::string sceneFolder;
    std::string currentFolder;
    // CLI `-load=/shaders/...` only. Empty disables that alias.
    std::string projectShadersFolder;
};

struct LocateResult {
    bool ok = false;
    std::string path;
    std::string error;
    std::string warning;
};

using ShaderFileExistsFn = std::function<bool(const std::string& path)>;

// Absolute and missing: fail, even if a relative lookalike exists.
// Relative: the scene folder wins. The working folder is a legacy fallback and warns.
// `/shaders/...` maps into projectShadersFolder only when that folder is set.
LocateResult ResolveShaderLocator(const LocateRequest& request, const ShaderFileExistsFn& exists);
