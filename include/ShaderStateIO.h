#pragma once

#include "ShaderOrigin.h"

#include <array>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

// Instance values for one parsed uniform. `location` is a program slot, not identity,
// so it is not saved and not copied onto a duplicate.
struct ShaderControlState {
    std::string name;
    std::string type;
    float fValue = 0.0f;
    int iValue = 0;
    bool bValue = false;
    float v2[2] = {0.0f, 0.0f};
    float v3[3] = {0.0f, 0.0f, 0.0f};
    float v4[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    int location = -1;
    bool isPalette = false;
    int paletteMode = 0;
    int harmony = 0;
    bool gradientMode = false;
    std::vector<std::array<float, 3>> generated;
    std::vector<std::array<float, 3>> gradient;

    bool operator==(const ShaderControlState& other) const;
};

struct ControlParse {
    bool ok = false;
    std::string error;
    std::vector<ShaderControlState> controls;
    // Refusal is not a parse failure. The shader still applies.
    std::vector<std::string> warnings;
};

// Same uniform-comment rule as ShaderParser. Bad JSON fails the whole parse.
ControlParse ParseUniformControls(const std::string& source);

// Copy values only when the name and the type both match. Locations stay with `parsed`.
std::vector<ShaderControlState> CarryControlValues(const std::vector<ShaderControlState>& parsed,
                                                    const std::vector<ShaderControlState>& previous);

// Today's control_values object: float, int, vec3, and bool stored as iValue.
// vec2 and vec4 are ignored. bValue is left as it was.
void ApplyLegacyControlValues(std::vector<ShaderControlState>& controls, const nlohmann::json& values);

nlohmann::json ControlsToJson(const std::vector<ShaderControlState>& controls);
bool ControlsFromJson(const nlohmann::json& value, std::vector<ShaderControlState>& controls, std::string& error);

struct LoadedShaderFields {
    bool ok = false;
    std::string error;
    bool hasSnapshot = false;
    std::string appliedSource;
    std::string inlineSource;
    std::string locator;
    ShaderOrigin origin;
    bool hasControlState = false;
    std::vector<ShaderControlState> controls;
    bool hasLegacyControls = false;
    nlohmann::json legacyControls;
};

bool ValidateOptionalShaderFields(const nlohmann::json& effect, std::string& error);
LoadedShaderFields ReadShaderFields(const nlohmann::json& effect);

struct SnapshotPlan {
    enum class Action {
        UseSnapshot,
        UseInlineSource,
        ReadLocator,
        Empty
    };
    Action action = Action::Empty;
    std::string source;
    std::string notice;
};

// A snapshot is compiled as saved. Disk text is only compared, never swapped in.
SnapshotPlan PlanSnapshotLoad(const LoadedShaderFields& saved, const std::string& diskText, bool diskOk);

std::string ShaderFileChangedNotice(const std::string& locator);
std::string ShaderFileMissingNotice(const std::string& locator);

const char* UnappliedDraftNoticeText();
std::string UnappliedDraftNotice(bool editorBoundToShader, const std::string& appliedSource, const std::string& editorText);

struct SceneSavePlan {
    std::vector<std::string> outputPaths;
    std::string notice;
};

// The only output is the scene file. Save Scene does not write a .frag.
SceneSavePlan PlanSceneSave(const std::string& scenePath, bool editorBoundToShader, const std::string& appliedSource, const std::string& editorText);
bool WritePlannedFiles(const SceneSavePlan& plan, const std::string& contents, std::string& error);
