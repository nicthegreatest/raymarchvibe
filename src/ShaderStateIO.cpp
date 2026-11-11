#include "ShaderStateIO.h"

#include "Utils.h"

#include <regex>
#include <sstream>

namespace {

std::string TypeError(const std::string& field, const char* expected) {
    return field + " must be " + expected + ". The scene was not replaced.";
}

std::string Trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return "";
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::vector<float> ExtractNumbers(const std::string& text, int count) {
    std::vector<float> numbers;
    std::string search = text;
    const auto open = text.find('(');
    if (open != std::string::npos)
        search = text.substr(open + 1);
    static const std::regex number(R"([-+]?[0-9]*\.?[0-9]+)");
    for (auto it = std::sregex_iterator(search.begin(), search.end(), number); it != std::sregex_iterator(); ++it) {
        if (static_cast<int>(numbers.size()) >= count)
            break;
        try {
            numbers.push_back(std::stof((*it).str()));
        } catch (const std::exception&) {
            numbers.push_back(0.0f);
        }
    }
    while (static_cast<int>(numbers.size()) < count)
        numbers.push_back(0.0f);
    return numbers;
}

void ApplyGlslDefault(ShaderControlState& control, const std::string& fallback) {
    if (fallback.empty())
        return;
    try {
        if (control.type == "float") {
            control.fValue = std::stof(fallback);
        } else if (control.type == "int") {
            control.iValue = std::stoi(fallback);
        } else if (control.type == "bool") {
            const std::string lower = Trim(fallback);
            if (lower == "true")
                control.bValue = true;
            else if (lower == "false")
                control.bValue = false;
            else
                control.bValue = std::stoi(lower) != 0;
            control.iValue = control.bValue ? 1 : 0;
        } else if (control.type == "vec2") {
            const auto numbers = ExtractNumbers(fallback, 2);
            control.v2[0] = numbers[0];
            control.v2[1] = numbers[1];
        } else if (control.type == "vec3") {
            const auto numbers = ExtractNumbers(fallback, 3);
            control.v3[0] = numbers[0];
            control.v3[1] = numbers[1];
            control.v3[2] = numbers[2];
        } else if (control.type == "vec4") {
            const auto numbers = ExtractNumbers(fallback, 4);
            control.v4[0] = numbers[0];
            control.v4[1] = numbers[1];
            control.v4[2] = numbers[2];
            control.v4[3] = numbers[3];
        }
    } catch (const std::exception&) {
    }
}

bool KnownControlType(const std::string& type) {
    return type == "float" || type == "int" || type == "bool" || type == "vec2" || type == "vec3" || type == "vec4";
}

bool ReadColorList(const nlohmann::json& value, const char* field, std::vector<std::array<float, 3>>& colors, std::string& error) {
    if (!value.is_array()) {
        error = TypeError(field, "an array");
        return false;
    }
    colors.clear();
    for (const auto& entry : value) {
        if (!entry.is_array() || entry.size() != 3) {
            error = TypeError(field, "arrays of three numbers");
            return false;
        }
        std::array<float, 3> color{{0.0f, 0.0f, 0.0f}};
        for (int channel = 0; channel < 3; ++channel) {
            if (!entry[channel].is_number()) {
                error = TypeError(field, "arrays of three numbers");
                return false;
            }
            color[static_cast<size_t>(channel)] = entry[channel].get<float>();
        }
        colors.push_back(color);
    }
    return true;
}

bool ReadOneControl(const std::string& name, const nlohmann::json& value, ShaderControlState& control, std::string& error) {
    control = ShaderControlState{};
    control.name = name;
    control.location = -1;
    if (!value.is_object()) {
        error = TypeError("control_state " + name, "an object");
        return false;
    }
    if (!value.contains("type") || !value["type"].is_string()) {
        error = TypeError("control_state type", "a string");
        return false;
    }
    control.type = value["type"].get<std::string>();
    if (!KnownControlType(control.type)) {
        error = "control_state type must be float, int, bool, vec2, vec3, or vec4. The scene was not replaced.";
        return false;
    }
    if (!value.contains("value")) {
        error = TypeError("control_state value", "present");
        return false;
    }
    const nlohmann::json& stored = value["value"];
    if (control.type == "float") {
        if (!stored.is_number()) {
            error = TypeError("control_state value", "a number");
            return false;
        }
        control.fValue = stored.get<float>();
    } else if (control.type == "int") {
        if (!stored.is_number_integer()) {
            error = TypeError("control_state value", "an integer");
            return false;
        }
        control.iValue = stored.get<int>();
    } else if (control.type == "bool") {
        if (!stored.is_boolean()) {
            error = TypeError("control_state value", "a boolean");
            return false;
        }
        control.bValue = stored.get<bool>();
        control.iValue = control.bValue ? 1 : 0;
    } else {
        const int count = control.type == "vec2" ? 2 : control.type == "vec3" ? 3 : 4;
        if (!stored.is_array() || static_cast<int>(stored.size()) != count) {
            error = TypeError("control_state value", "an array of the vector's components");
            return false;
        }
        float* destination = control.type == "vec2" ? control.v2 : control.type == "vec3" ? control.v3 : control.v4;
        for (int index = 0; index < count; ++index) {
            if (!stored[index].is_number()) {
                error = TypeError("control_state value", "an array of numbers");
                return false;
            }
            destination[index] = stored[index].get<float>();
        }
    }

    if (value.contains("paletteMode")) {
        if (!value["paletteMode"].is_number_integer()) {
            error = TypeError("paletteMode", "an integer");
            return false;
        }
        control.paletteMode = value["paletteMode"].get<int>();
    }
    if (value.contains("harmony")) {
        if (!value["harmony"].is_number_integer()) {
            error = TypeError("harmony", "an integer");
            return false;
        }
        control.harmony = value["harmony"].get<int>();
    }
    if (value.contains("gradientMode")) {
        if (!value["gradientMode"].is_boolean()) {
            error = TypeError("gradientMode", "a boolean");
            return false;
        }
        control.gradientMode = value["gradientMode"].get<bool>();
    }
    if (value.contains("generated") && !ReadColorList(value["generated"], "generated", control.generated, error))
        return false;
    if (value.contains("gradient") && !ReadColorList(value["gradient"], "gradient", control.gradient, error))
        return false;
    return true;
}

nlohmann::json ColorListToJson(const std::vector<std::array<float, 3>>& colors) {
    nlohmann::json array = nlohmann::json::array();
    for (const auto& color : colors)
        array.push_back({color[0], color[1], color[2]});
    return array;
}

bool MetadataFieldOk(const nlohmann::json& metadata, std::string& error) {
    if (metadata.contains("palette") && !metadata["palette"].is_boolean()) {
        error = "Shader control metadata palette must be a boolean.";
        return false;
    }
    if (metadata.contains("smooth") && !metadata["smooth"].is_boolean()) {
        error = "Shader control metadata smooth must be a boolean.";
        return false;
    }
    if (metadata.contains("widget") && !metadata["widget"].is_string()) {
        error = "Shader control metadata widget must be a string.";
        return false;
    }
    if (metadata.contains("type") && !metadata["type"].is_string()) {
        error = "Shader control metadata type must be a string.";
        return false;
    }
    if (metadata.contains("label") && !metadata["label"].is_string()) {
        error = "Shader control metadata label must be a string.";
        return false;
    }
    return true;
}

} // namespace

bool ShaderControlState::operator==(const ShaderControlState& other) const {
    if (name != other.name || type != other.type || iValue != other.iValue || bValue != other.bValue)
        return false;
    if (fValue != other.fValue || location != other.location || isPalette != other.isPalette)
        return false;
    if (paletteMode != other.paletteMode || harmony != other.harmony || gradientMode != other.gradientMode)
        return false;
    for (int index = 0; index < 2; ++index) {
        if (v2[index] != other.v2[index])
            return false;
    }
    for (int index = 0; index < 3; ++index) {
        if (v3[index] != other.v3[index])
            return false;
    }
    for (int index = 0; index < 4; ++index) {
        if (v4[index] != other.v4[index])
            return false;
    }
    return generated == other.generated && gradient == other.gradient;
}

ControlParse ParseUniformControls(const std::string& source) {
    ControlParse parsed;
    parsed.ok = true;
    static const std::regex uniformControl(R"(uniform\s+(float|int|bool|vec2|vec3|vec4)\s+([a-zA-Z_][a-zA-Z0-9_]*)(?:\s*=\s*([^;]+))?;\s*//\s*(\{.*\}))");
    std::istringstream lines(source);
    std::string line;
    while (std::getline(lines, line)) {
        std::smatch match;
        if (!std::regex_search(line, match, uniformControl))
            continue;
        ShaderControlState control;
        control.type = match[1].str();
        control.name = match[2].str();
        const std::string fallback = match[3].matched ? Trim(match[3].str()) : "";
        ApplyGlslDefault(control, fallback);
        try {
            const nlohmann::json metadata = nlohmann::json::parse(match[4].str());
            if (!metadata.is_object()) {
                parsed.ok = false;
                parsed.error = "Shader control metadata for '" + control.name + "' must be a JSON object.";
                parsed.controls.clear();
                return parsed;
            }
            if (!MetadataFieldOk(metadata, parsed.error)) {
                parsed.ok = false;
                parsed.controls.clear();
                return parsed;
            }
            const bool isColor = metadata.value("widget", "") == "color" || metadata.value("type", "") == "color";
            control.isPalette = isColor && metadata.value("palette", false);
        } catch (const nlohmann::json::exception& exception) {
            parsed.ok = false;
            parsed.error = "Shader control metadata for '" + control.name + "' did not parse. " + exception.what();
            parsed.controls.clear();
            return parsed;
        }
        parsed.controls.push_back(control);
    }
    return parsed;
}

std::vector<ShaderControlState> CarryControlValues(const std::vector<ShaderControlState>& parsed,
                                                    const std::vector<ShaderControlState>& previous) {
    std::vector<ShaderControlState> carried = parsed;
    for (ShaderControlState& control : carried) {
        for (const ShaderControlState& old : previous) {
            if (old.name != control.name || old.type != control.type)
                continue;
            const int location = control.location;
            const bool isPalette = control.isPalette;
            control = old;
            control.location = location;
            control.isPalette = isPalette;
            break;
        }
    }
    return carried;
}

void ApplyLegacyControlValues(std::vector<ShaderControlState>& controls, const nlohmann::json& values) {
    if (!values.is_object())
        return;
    for (ShaderControlState& control : controls) {
        if (!values.contains(control.name))
            continue;
        const nlohmann::json& value = values[control.name];
        if (control.type == "float" && value.is_number()) {
            control.fValue = value.get<float>();
        } else if ((control.type == "int" || control.type == "bool") && value.is_number_integer()) {
            control.iValue = value.get<int>();
        } else if (control.type == "vec3" && value.is_array() && value.size() >= 3) {
            control.v3[0] = value[0].get<float>();
            control.v3[1] = value[1].get<float>();
            control.v3[2] = value[2].get<float>();
        }
    }
}

nlohmann::json ControlsToJson(const std::vector<ShaderControlState>& controls) {
    nlohmann::json object = nlohmann::json::object();
    for (const ShaderControlState& control : controls) {
        nlohmann::json entry;
        entry["type"] = control.type;
        if (control.type == "float")
            entry["value"] = control.fValue;
        else if (control.type == "int")
            entry["value"] = control.iValue;
        else if (control.type == "bool")
            entry["value"] = control.bValue;
        else if (control.type == "vec2")
            entry["value"] = {control.v2[0], control.v2[1]};
        else if (control.type == "vec3")
            entry["value"] = {control.v3[0], control.v3[1], control.v3[2]};
        else if (control.type == "vec4")
            entry["value"] = {control.v4[0], control.v4[1], control.v4[2], control.v4[3]};
        entry["paletteMode"] = control.paletteMode;
        entry["harmony"] = control.harmony;
        entry["gradientMode"] = control.gradientMode;
        entry["generated"] = ColorListToJson(control.generated);
        entry["gradient"] = ColorListToJson(control.gradient);
        object[control.name] = entry;
    }
    return object;
}

bool ControlsFromJson(const nlohmann::json& value, std::vector<ShaderControlState>& controls, std::string& error) {
    controls.clear();
    if (!value.is_object()) {
        error = TypeError("control_state", "an object");
        return false;
    }
    for (auto it = value.begin(); it != value.end(); ++it) {
        ShaderControlState control;
        if (!ReadOneControl(it.key(), it.value(), control, error)) {
            controls.clear();
            return false;
        }
        controls.push_back(control);
    }
    return true;
}

bool ValidateOptionalShaderFields(const nlohmann::json& effect, std::string& error) {
    if (effect.contains("appliedSource") && !effect["appliedSource"].is_string()) {
        error = TypeError("appliedSource", "a string");
        return false;
    }
    if (effect.contains("shaderOrigin")) {
        ShaderOrigin origin;
        if (!OriginFromJson(effect["shaderOrigin"], origin, error))
            return false;
    }
    if (effect.contains("control_state")) {
        std::vector<ShaderControlState> controls;
        if (!ControlsFromJson(effect["control_state"], controls, error))
            return false;
    }
    return true;
}

LoadedShaderFields ReadShaderFields(const nlohmann::json& effect) {
    LoadedShaderFields loaded;
    if (!ValidateOptionalShaderFields(effect, loaded.error))
        return loaded;
    loaded.ok = true;
    if (effect.contains("sourceFilePath") && effect["sourceFilePath"].is_string())
        loaded.locator = effect["sourceFilePath"].get<std::string>();
    loaded.origin = OriginFromLocator(loaded.locator);
    if (effect.contains("shaderOrigin")) {
        std::string ignored;
        ShaderOrigin extra;
        if (OriginFromJson(effect["shaderOrigin"], extra, ignored)) {
            if (!extra.passName.empty())
                loaded.origin.passName = extra.passName;
            if (!extra.remoteId.empty())
                loaded.origin.remoteId = extra.remoteId;
            if (effect["shaderOrigin"].contains("kind"))
                loaded.origin.kind = extra.kind;
            if (loaded.origin.locator.empty())
                loaded.origin.locator = extra.locator;
        }
    }
    if (effect.contains("appliedSource")) {
        loaded.hasSnapshot = true;
        loaded.appliedSource = effect["appliedSource"].get<std::string>();
    }
    if (effect.contains("sourceCode") && effect["sourceCode"].is_string())
        loaded.inlineSource = effect["sourceCode"].get<std::string>();
    if (effect.contains("control_state")) {
        loaded.hasControlState = true;
        std::string ignored;
        ControlsFromJson(effect["control_state"], loaded.controls, ignored);
    }
    if (effect.contains("control_values") && effect["control_values"].is_object()) {
        loaded.hasLegacyControls = true;
        loaded.legacyControls = effect["control_values"];
    }
    return loaded;
}

std::string ShaderFileChangedNotice(const std::string& locator) {
    return "Shader file has changed on disk; keeping the saved snapshot for '" + locator + "'.";
}

std::string ShaderFileMissingNotice(const std::string& locator) {
    return "Shader file is missing; keeping the saved snapshot for '" + locator + "'.";
}

SnapshotPlan PlanSnapshotLoad(const LoadedShaderFields& saved, const std::string& diskText, bool diskOk) {
    SnapshotPlan plan;
    const bool fileBacked = HotReloadEligible(saved.origin) || (!saved.locator.empty() && saved.origin.kind == ShaderOriginKind::File);
    if (saved.hasSnapshot) {
        plan.action = SnapshotPlan::Action::UseSnapshot;
        plan.source = saved.appliedSource;
        if (fileBacked && !diskOk)
            plan.notice = ShaderFileMissingNotice(saved.locator);
        else if (fileBacked && diskOk && diskText != saved.appliedSource)
            plan.notice = ShaderFileChangedNotice(saved.locator);
        return plan;
    }
    if (!saved.inlineSource.empty()) {
        plan.action = SnapshotPlan::Action::UseInlineSource;
        plan.source = saved.inlineSource;
        return plan;
    }
    if (fileBacked || (!saved.locator.empty() && saved.origin.kind == ShaderOriginKind::File)) {
        plan.action = SnapshotPlan::Action::ReadLocator;
        return plan;
    }
    plan.action = SnapshotPlan::Action::Empty;
    return plan;
}

const char* UnappliedDraftNoticeText() {
    return "Save Scene did not include the unapplied shader editor draft.";
}

std::string UnappliedDraftNotice(bool editorBoundToShader, const std::string& appliedSource, const std::string& editorText) {
    if (!editorBoundToShader || editorText == appliedSource)
        return "";
    return UnappliedDraftNoticeText();
}

SceneSavePlan PlanSceneSave(const std::string& scenePath, bool editorBoundToShader, const std::string& appliedSource, const std::string& editorText) {
    SceneSavePlan plan;
    plan.outputPaths.push_back(scenePath);
    plan.notice = UnappliedDraftNotice(editorBoundToShader, appliedSource, editorText);
    return plan;
}

bool WritePlannedFiles(const SceneSavePlan& plan, const std::string& contents, std::string& error) {
    for (const std::string& path : plan.outputPaths) {
        if (!Utils::WriteFileAtomically(path, contents, error))
            return false;
    }
    return true;
}
