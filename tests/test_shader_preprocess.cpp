#include "check.h"

#include "ShaderCandidate.h"
#include "ShaderPreprocess.h"
#include "ShaderStateIO.h"
#include "Utils.h"

#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace {

const char* kU1 = R"(#define MODE_A
#ifdef MODE_A
uniform float u_gain = 0.2; // {"label":"Gain","min":0.0,"max":1.0}
#else
uniform float u_gain = 0.8; // {"label":"Gain","min":0.0,"max":1.0}
#endif
void main() {}
)";

const char* kU2 = R"(//#define MODE_A
#ifdef MODE_A
uniform float u_gain = 0.2; // {"label":"Gain","min":0.0,"max":1.0}
#else
uniform float u_gain = 0.8; // {"label":"Gain","min":0.0,"max":1.0}
#endif
void main() {}
)";

const char* kU3 = R"(#define QUALITY 2
#if QUALITY > 1
uniform float u_gain = 0.2; // {"label":"Gain"}
#else
uniform float u_gain = 0.8; // {"label":"Gain"}
#endif
uniform float u_keep = 0.5; // {"label":"Keep"}
void main() {}
)";

const char* kU4 = R"(// uniform float u_old = 1.0; // {"label":"Old"}
/* uniform float u_blk = 1.0; // {"label":"Blk"} */
/*
uniform float u_multi = 1.0; // {"label":"Multi"}
*/
uniform float u_live = 0.25; // {"label":"Live"}
void main() {}
)";

const char* kU5 = R"(#define OUTER
#define INNER
#undef INNER
#ifdef OUTER
  #ifndef INNER
  uniform vec3 u_tint = vec3(1.0, 0.5, 0.0); // {"widget":"color"}
  #else
  uniform vec3 u_tint = vec3(0.0); // {"widget":"color"}
  #endif
#endif
void main() {}
)";

const char* kStandard = R"(uniform float uGain = 0.25; // {"label":"Gain"}
uniform int uCount = 3; // {"label":"Count"}
uniform bool uOn = false; // {"label":"On"}
uniform vec2 uOffset = vec2(0.25, 0.5); // {"label":"Offset"}
uniform vec3 uColor = vec3(1.0, 0.5, 0.0); // {"label":"Color","type":"color","palette":true}
uniform vec4 uQuad = vec4(0.0, 0.25, 0.5, 1.0); // {"label":"Quad"}
void main() {}
)";

const char* kD1 = R"(#define HIGH_QUALITY
#ifdef HIGH_QUALITY
#define SCALE 2.0 // {"widget":"slider","min":0.0,"max":4.0}
#else
#define SCALE 0.5 // {"widget":"slider","min":0.0,"max":4.0}
#endif
void main() {}
)";

const char* kD3 = R"(#define SHADOWS
#define SHADOWS_SOFT
void main() {}
)";

const char* kDebugBranches = R"(#define LEVEL 2
#if LEVEL > 1
//#define DEBUG
#else
//#define DEBUG
#endif
void main() {}
)";

const char* kD5 = "#define VIGNETTE_RADIUS 0.5    // {\"widget\":\"slider\", \"min\": 0.0, \"max\": 1.0, \"step\": 0.01, \"label\": \"Radius\"}";

const char* kHiddenGain =
    "Control \"u_gain\" is declared in more than one #if branch that the app can't tell apart (lines 3 and 5). Its slider is hidden.";

std::vector<std::string> LinesOf(const std::string& text) {
    std::vector<std::string> lines;
    std::string current;
    for (char c : text) {
        if (c != '\n') {
            current.push_back(c);
            continue;
        }
        if (!current.empty() && current.back() == '\r')
            current.pop_back();
        lines.push_back(current);
        current.clear();
    }
    if (!current.empty())
        lines.push_back(std::move(current));
    return lines;
}

const ShaderControlState* FindControl(const std::vector<ShaderControlState>& controls, const std::string& name) {
    for (const ShaderControlState& control : controls) {
        if (control.name == name)
            return &control;
    }
    return nullptr;
}

const DefineDeclaration* FindDefine(const std::vector<DefineDeclaration>& declarations, const std::string& name, int lineIndex) {
    for (const DefineDeclaration& decl : declarations) {
        if (decl.name == name && decl.key.lineIndex == lineIndex)
            return &decl;
    }
    return nullptr;
}

int CountName(const std::vector<ShaderControlState>& controls, const std::string& name) {
    int count = 0;
    for (const ShaderControlState& control : controls) {
        if (control.name == name)
            ++count;
    }
    return count;
}

void ExpectScannersAgree(const std::string& source) {
    const ControlParse parsed = ParseUniformControls(source);
    const UniformSelection selected = SelectUniformDeclarations(source);
    CHECK(parsed.ok);
    CHECK(parsed.controls.size() == selected.kept.size());
    CHECK(parsed.warnings.size() == selected.warnings.size());
    for (size_t i = 0; i < parsed.warnings.size(); ++i)
        CHECK(parsed.warnings[i] == selected.warnings[i]);
    for (size_t i = 0; i < parsed.controls.size(); ++i) {
        CHECK(parsed.controls[i].name == selected.kept[i].name);
        CHECK(parsed.controls[i].type == selected.kept[i].type);
    }
}

std::string ReplaceOnce(const std::string& text, const std::string& from, const std::string& to) {
    const size_t pos = text.find(from);
    CHECK(pos != std::string::npos);
    std::string copy = text;
    if (pos != std::string::npos)
        copy.replace(pos, from.size(), to);
    return copy;
}

// --- Literal copies of the pre-change scanners and editors. ShaderParser is not in this target. ---

std::string TrimBefore(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return "";
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::vector<float> ExtractNumbersBefore(const std::string& text, int count) {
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

void ApplyGlslDefaultBefore(ShaderControlState& control, const std::string& fallback) {
    if (fallback.empty())
        return;
    try {
        if (control.type == "float") {
            control.fValue = std::stof(fallback);
        } else if (control.type == "int") {
            control.iValue = std::stoi(fallback);
        } else if (control.type == "bool") {
            const std::string lower = TrimBefore(fallback);
            if (lower == "true")
                control.bValue = true;
            else if (lower == "false")
                control.bValue = false;
            else
                control.bValue = std::stoi(lower) != 0;
            control.iValue = control.bValue ? 1 : 0;
        } else if (control.type == "vec2") {
            const auto numbers = ExtractNumbersBefore(fallback, 2);
            control.v2[0] = numbers[0];
            control.v2[1] = numbers[1];
        } else if (control.type == "vec3") {
            const auto numbers = ExtractNumbersBefore(fallback, 3);
            control.v3[0] = numbers[0];
            control.v3[1] = numbers[1];
            control.v3[2] = numbers[2];
        } else if (control.type == "vec4") {
            const auto numbers = ExtractNumbersBefore(fallback, 4);
            control.v4[0] = numbers[0];
            control.v4[1] = numbers[1];
            control.v4[2] = numbers[2];
            control.v4[3] = numbers[3];
        }
    } catch (const std::exception&) {
    }
}

bool MetadataFieldOkBefore(const nlohmann::json& metadata, std::string& error) {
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

ControlParse ParseUniformControlsBeforeFix(const std::string& source) {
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
        const std::string fallback = match[3].matched ? TrimBefore(match[3].str()) : "";
        ApplyGlslDefaultBefore(control, fallback);
        try {
            const nlohmann::json metadata = nlohmann::json::parse(match[4].str());
            if (!metadata.is_object()) {
                parsed.ok = false;
                parsed.error = "Shader control metadata for '" + control.name + "' must be a JSON object.";
                parsed.controls.clear();
                return parsed;
            }
            if (!MetadataFieldOkBefore(metadata, parsed.error)) {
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

struct DefineSeenBefore {
    std::string name;
    int line = 0;
    bool enabled = true;
    bool hasValue = false;
    float floatValue = 0.0f;
    std::string metadata;
};

std::vector<DefineSeenBefore> ScanDefinesBeforeFix(const std::string& shaderCode) {
    std::vector<DefineSeenBefore> controls;
    std::istringstream iss(shaderCode);
    std::string line;
    int currentLineNumber = 0;
    std::regex defineRegex(R"(^\s*(//)?\s*#define\s+([a-zA-Z_][a-zA-Z0-9_]*)(?:\s+(.*))?)");
    std::smatch match;
    while (std::getline(iss, line)) {
        currentLineNumber++;
        const std::string trimmedLine = Utils::Trim(line);
        if (!std::regex_match(trimmedLine, match, defineRegex))
            continue;
        DefineSeenBefore seen;
        seen.name = match[2].str();
        seen.enabled = !match[1].matched;
        seen.line = currentLineNumber;
        if (match[3].matched) {
            const std::string restOfLine = match[3].str();
            const size_t commentPos = restOfLine.find("//");
            std::string value;
            if (commentPos != std::string::npos) {
                value = Utils::Trim(restOfLine.substr(0, commentPos));
                seen.metadata = Utils::Trim(restOfLine.substr(commentPos + 2));
            } else {
                value = Utils::Trim(restOfLine);
            }
            seen.hasValue = !value.empty();
            if (seen.hasValue) {
                try {
                    seen.floatValue = std::stof(value);
                } catch (const std::exception&) {
                }
            }
        }
        controls.push_back(seen);
    }
    std::sort(controls.begin(), controls.end(), [](const DefineSeenBefore& a, const DefineSeenBefore& b) {
        return a.name < b.name;
    });
    return controls;
}

std::string UpdateDefineValueBeforeFix(const std::string& shaderCode, const std::string& defineName, float newValue) {
    std::vector<std::string> lines;
    std::istringstream iss(shaderCode);
    std::string line;
    while (std::getline(iss, line))
        lines.push_back(line);

    std::regex defineLineRegex(R"(^(\s*#define\s+)" + defineName + R"(\s+)(.*))");
    std::smatch match;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (std::regex_match(lines[i], match, defineLineRegex)) {
            std::ostringstream oss;
            oss << match[1].str() << newValue;
            lines[i] = oss.str();
            break;
        }
    }
    std::ostringstream oss;
    for (const auto& l : lines)
        oss << l << '\n';
    return oss.str();
}

std::string ToggleDefineBeforeFix(const std::string& shaderCode, const std::string& defineName, bool enable, const std::string& originalValue) {
    std::vector<std::string> lines;
    std::istringstream iss(shaderCode);
    std::string line;
    while (std::getline(iss, line))
        lines.push_back(line);

    bool found = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string trimmedLine = Utils::Trim(lines[i]);
        std::regex defineLineRegex(R"(^\s*(//)?\s*#define\s+)" + defineName + R"((?:\s+[^\n\r]*)?.*)");
        std::smatch match;
        if (std::regex_match(trimmedLine, match, defineLineRegex)) {
            const bool currentlyEnabled = !match[1].matched;
            if (enable && !currentlyEnabled) {
                const size_t commentPos = lines[i].find("//");
                if (commentPos != std::string::npos) {
                    lines[i].erase(commentPos, 2);
                    lines[i] = Utils::Trim(lines[i]);
                }
            } else if (!enable && currentlyEnabled) {
                lines[i] = "//" + lines[i];
            }
            found = true;
        }
    }
    if (!found && enable) {
        std::string newDefineLine = "#define " + defineName;
        if (!originalValue.empty())
            newDefineLine += " " + originalValue;
        lines.insert(lines.begin(), newDefineLine);
    }
    std::ostringstream oss;
    for (const auto& l : lines)
        oss << l << '\n';
    return oss.str();
}

struct FakeCompiler {
    int next = 1;
    int creates = 0;
    int releases = 0;
    std::vector<int> released;

    CompileOutput compile(const std::string& source, bool) {
        if (source.find("COMPILE_FAIL") != std::string::npos)
            return {false, 0, "compile failed"};
        const int handle = next++;
        ++creates;
        if (source.find("LINK_FAIL") != std::string::npos)
            return {false, handle, "link failed"};
        return {true, handle, ""};
    }

    void release(int handle) {
        ++releases;
        released.push_back(handle);
    }
};

int Locate(int program, const std::string& name) {
    return program * 100 + static_cast<int>(name.size());
}

std::string D2From(const std::string& d1) {
    const size_t first = d1.find('\n');
    const size_t second = d1.find('\n', first + 1);
    return std::string("#define LEVEL 2\n#if LEVEL > 1\n") + d1.substr(second + 1);
}

void TestUniforms() {
    {
        const ControlParse parsed = ParseUniformControls(kU1);
        const ControlParse activeLine = ParseUniformControls(LinesOf(kU1)[2] + "\n");
        CHECK(parsed.ok);
        CHECK(parsed.warnings.empty());
        CHECK(parsed.controls.size() == 1);
        CHECK(parsed.controls[0].name == "u_gain");
        CHECK(parsed.controls[0].type == "float");
        CHECK(parsed.controls[0].fValue == activeLine.controls[0].fValue);
        ExpectScannersAgree(kU1);

        const ControlParse before = ParseUniformControlsBeforeFix(kU1);
        CHECK(before.controls.size() == 2);
        CHECK(before.controls[0].name == "u_gain");
        CHECK(before.controls[1].name == "u_gain");
        CHECK(before.controls[0].fValue == activeLine.controls[0].fValue);
        CHECK(before.controls[1].fValue == ParseUniformControlsBeforeFix(LinesOf(kU1)[4] + "\n").controls[0].fValue);
    }
    {
        const ControlParse parsed = ParseUniformControls(kU2);
        const ControlParse elseLine = ParseUniformControls(LinesOf(kU2)[4] + "\n");
        CHECK(parsed.ok);
        CHECK(parsed.warnings.empty());
        CHECK(CountName(parsed.controls, "u_gain") == 1);
        CHECK(parsed.controls[0].fValue == elseLine.controls[0].fValue);
        CHECK(parsed.controls[0].fValue != ParseUniformControls(LinesOf(kU2)[2] + "\n").controls[0].fValue);
    }
    {
        const ControlParse parsed = ParseUniformControls(kU3);
        CHECK(parsed.ok);
        CHECK(parsed.warnings.size() == 1);
        CHECK(parsed.warnings[0] == kHiddenGain);
        CHECK(FindControl(parsed.controls, "u_gain") == nullptr);
        const ShaderControlState* keep = FindControl(parsed.controls, "u_keep");
        CHECK(keep != nullptr);
        const ControlParse keepLine = ParseUniformControls(LinesOf(kU3)[6] + "\n");
        CHECK(keep->fValue == keepLine.controls[0].fValue);
        CHECK(keep->type == "float");

        FakeCompiler compiler;
        ShaderBundle live;
        live.source = "void main() {}\n";
        live.shadertoyMode = false;
        live.pinCount = 1;
        live.programHandle = 3;
        live.controls = ParseUniformControls(live.source).controls;
        const CandidateResult result = ApplyCandidate(
            live, kU3,
            [&compiler](const std::string& source, bool mode) { return compiler.compile(source, mode); },
            ControlValuePolicy::SourceDefaults,
            [&compiler](int handle) { compiler.release(handle); },
            Locate);
        CHECK(result.committed);
        CHECK(result.errorLog.empty());
        CHECK(FindControl(result.live.controls, "u_gain") == nullptr);
        CHECK(FindControl(result.live.controls, "u_keep") != nullptr);
        if (result.committed && live.programHandle != 0 && live.programHandle != result.live.programHandle)
            compiler.release(live.programHandle);
    }
    {
        const ControlParse parsed = ParseUniformControls(kU4);
        CHECK(parsed.ok);
        CHECK(parsed.warnings.empty());
        CHECK(parsed.controls.size() == 1);
        CHECK(parsed.controls[0].name == "u_live");
        CHECK(FindControl(parsed.controls, "u_old") == nullptr);
        CHECK(FindControl(parsed.controls, "u_blk") == nullptr);
        CHECK(FindControl(parsed.controls, "u_multi") == nullptr);
        const ControlParse liveLine = ParseUniformControls(LinesOf(kU4)[5] + "\n");
        CHECK(parsed.controls[0].fValue == liveLine.controls[0].fValue);

        const ClassifiedSource classified = ClassifyLines(kU4);
        CHECK(classified.lines.size() >= 6);
        CHECK(classified.lines[0].commentOnly);
        CHECK(!classified.lines[0].inBlockComment);
        CHECK(classified.lines[1].inBlockComment);
        CHECK(classified.lines[1].commentOnly);
        CHECK(classified.lines[3].inBlockComment);
        CHECK(!classified.lines[5].commentOnly);
        CHECK(classified.lines[5].state == LineState::Active);

        const ControlParse before = ParseUniformControlsBeforeFix(kU4);
        CHECK(FindControl(before.controls, "u_old") != nullptr);
        CHECK(FindControl(before.controls, "u_blk") != nullptr);
        CHECK(FindControl(before.controls, "u_multi") != nullptr);
        CHECK(before.controls.size() == 4);
    }
    {
        const ControlParse parsed = ParseUniformControls(kU5);
        const std::string line6 = LinesOf(kU5)[5];
        const ControlParse alone = ParseUniformControls(line6 + "\n");
        CHECK(parsed.ok);
        CHECK(parsed.warnings.empty());
        CHECK(parsed.controls.size() == 1);
        CHECK(parsed.controls[0].name == "u_tint");
        CHECK(parsed.controls[0].type == "vec3");
        CHECK(parsed.controls[0].v3[0] == alone.controls[0].v3[0]);
        CHECK(parsed.controls[0].v3[1] == alone.controls[0].v3[1]);
        CHECK(parsed.controls[0].v3[2] == alone.controls[0].v3[2]);
        const ControlParse other = ParseUniformControls(LinesOf(kU5)[7] + "\n");
        CHECK(parsed.controls[0].v3[0] != other.controls[0].v3[0] || parsed.controls[0].v3[1] != other.controls[0].v3[1]);
    }
    {
        const ControlParse now = ParseUniformControls(kStandard);
        const ControlParse before = ParseUniformControlsBeforeFix(kStandard);
        CHECK(now.ok);
        CHECK(before.ok);
        CHECK(now.warnings.empty());
        CHECK(now.controls.size() == before.controls.size());
        for (size_t i = 0; i < now.controls.size(); ++i)
            CHECK(now.controls[i] == before.controls[i]);
        ExpectScannersAgree(kStandard);
    }
}

void TestDefines() {
    const std::string scaleLine = "#define SCALE 2.0 // {\"widget\":\"slider\",\"min\":0.0,\"max\":4.0}";
    const std::string editedScale = std::string("#define SCALE ") + FormatDefineFloat(3.0f) + " // {\"widget\":\"slider\",\"min\":0.0,\"max\":4.0}";
    {
        const std::vector<DefineDeclaration> decls = ScanDefineDeclarations(kD1);
        const DefineDeclaration* scale = FindDefine(decls, "SCALE", 2);
        CHECK(scale != nullptr);
        CHECK(FindDefine(decls, "SCALE", 4) == nullptr);
        int scaleCount = 0;
        for (const DefineDeclaration& decl : decls) {
            if (decl.name == "SCALE")
                ++scaleCount;
        }
        CHECK(scaleCount == 1);
        CHECK(scale->key.lineIndex == 2);
        CHECK(scale->key.revision == SourceRevision(kD1));
        CHECK(scale->key.lineText == scaleLine);
        CHECK(scale->hasValue);
        CHECK(scale->originalValueString == "2.0");
        CHECK(scale->floatValue == std::stof(scale->originalValueString));
        CHECK(scale->displayLabel == "SCALE");
        CHECK(scale->isEnabled);

        const DefineEdit edited = EditDefineValue(kD1, scale->key, 3.0f);
        CHECK(edited.ok);
        CHECK(!edited.stale);
        CHECK(edited.text == ReplaceOnce(kD1, scaleLine, editedScale));

        const std::vector<DefineSeenBefore> before = ScanDefinesBeforeFix(kD1);
        int beforeScale = 0;
        for (const DefineSeenBefore& seen : before) {
            if (seen.name == "SCALE")
                ++beforeScale;
        }
        CHECK(beforeScale == 2);
        // Sorted by name only: HIGH_QUALITY, then the two SCALE rows, which share one name.
        CHECK(before.size() >= 3);
        CHECK(before[1].name == "SCALE");
        CHECK(before[2].name == "SCALE");
        const std::string dropped = UpdateDefineValueBeforeFix(kD1, "SCALE", 3.0f);
        CHECK(LinesOf(dropped)[2] == std::string("#define SCALE ") + FormatDefineFloat(3.0f));
        CHECK(LinesOf(dropped)[2].find("widget") == std::string::npos);
        CHECK(LinesOf(dropped)[4].find("widget") != std::string::npos);
    }
    {
        const std::string d2 = D2From(kD1);
        CHECK(LinesOf(d2)[2] == scaleLine);
        CHECK(LinesOf(d2)[4] == "#define SCALE 0.5 // {\"widget\":\"slider\",\"min\":0.0,\"max\":4.0}");
        const std::vector<DefineDeclaration> decls = ScanDefineDeclarations(d2);
        const DefineDeclaration* first = FindDefine(decls, "SCALE", 2);
        const DefineDeclaration* second = FindDefine(decls, "SCALE", 4);
        CHECK(first != nullptr);
        CHECK(second != nullptr);
        CHECK(first->displayLabel == "SCALE (line 3)");
        CHECK(second->displayLabel == "SCALE (line 5)");
        CHECK(first->key.lineIndex != second->key.lineIndex);
        const std::string secondOriginal = second->key.lineText;
        const DefineEdit edited = EditDefineValue(d2, second->key, 3.0f);
        CHECK(edited.ok);
        CHECK(!edited.stale);
        const std::string secondEdited = std::string("#define SCALE ") + FormatDefineFloat(3.0f) + " // {\"widget\":\"slider\",\"min\":0.0,\"max\":4.0}";
        CHECK(edited.text == ReplaceOnce(d2, secondOriginal, secondEdited));
        CHECK(LinesOf(edited.text)[2] == LinesOf(d2)[2]);

        const std::string before = UpdateDefineValueBeforeFix(d2, "SCALE", 3.0f);
        CHECK(LinesOf(before)[2] != LinesOf(d2)[2]);
        CHECK(LinesOf(before)[4] == LinesOf(d2)[4]);
    }
    {
        const std::vector<DefineDeclaration> shadowDecls = ScanDefineDeclarations(kD3);
        const DefineDeclaration* shadows = FindDefine(shadowDecls, "SHADOWS", 0);
        CHECK(shadows != nullptr);
        const DefineEdit disabled = ToggleDefine(kD3, shadows->key, false, shadows->originalValueString);
        CHECK(disabled.ok);
        CHECK(!disabled.stale);
        CHECK(disabled.text == ReplaceOnce(kD3, "#define SHADOWS\n", "//#define SHADOWS\n"));
        CHECK(LinesOf(disabled.text)[1] == "#define SHADOWS_SOFT");

        const std::string before = ToggleDefineBeforeFix(kD3, "SHADOWS", false, "");
        CHECK(LinesOf(before)[0] == "//#define SHADOWS");
        CHECK(LinesOf(before)[1] == "//#define SHADOWS_SOFT");
    }
    {
        const std::vector<DefineDeclaration> decls = ScanDefineDeclarations(kDebugBranches);
        const DefineDeclaration* first = FindDefine(decls, "DEBUG", 2);
        const DefineDeclaration* second = FindDefine(decls, "DEBUG", 4);
        CHECK(first != nullptr);
        CHECK(second != nullptr);
        CHECK(first->displayLabel == "DEBUG (line 3)");
        CHECK(second->displayLabel == "DEBUG (line 5)");
        CHECK(!first->isEnabled);
        const DefineEdit enabled = ToggleDefine(kDebugBranches, first->key, true, "");
        CHECK(enabled.ok);
        CHECK(enabled.text == ReplaceOnce(kDebugBranches, "//#define DEBUG", "#define DEBUG"));
        CHECK(LinesOf(enabled.text)[4] == "//#define DEBUG");

        const std::string before = ToggleDefineBeforeFix(kDebugBranches, "DEBUG", true, "");
        int stillCommented = 0;
        for (const std::string& line : LinesOf(before)) {
            if (line == "//#define DEBUG")
                ++stillCommented;
        }
        CHECK(stillCommented == 0);
    }
    {
        const DefineDeclaration scale = *FindDefine(ScanDefineDeclarations(kD1), "SCALE", 2);
        const uint64_t r1 = scale.key.revision;
        CHECK(r1 == SourceRevision(kD1));
        const std::string r2 = std::string("// note\n") + kD1;
        const DefineEdit stale = EditDefineValue(r2, scale.key, 3.0f);
        CHECK(stale.stale);
        CHECK(!stale.ok);
        CHECK(stale.text == r2);
        const DefineEdit staleToggle = ToggleDefine(r2, scale.key, false, "");
        CHECK(staleToggle.stale);
        CHECK(staleToggle.text == r2);

        const DefineDeclaration fresh = *FindDefine(ScanDefineDeclarations(r2), "SCALE", 3);
        CHECK(fresh.key.revision == SourceRevision(r2));
        CHECK(fresh.key.revision != r1);
        const DefineEdit applied = EditDefineValue(r2, fresh.key, 3.0f);
        CHECK(applied.ok);
        CHECK(!applied.stale);
        CHECK(applied.text != r2);
        CHECK(LinesOf(applied.text)[0] == "// note");

        const DefineEdit again = EditDefineValue(kD1, scale.key, 3.0f);
        CHECK(again.ok);
        CHECK(!again.stale);

        const DefineEdit inserted = ToggleDefine("void main() {}\n", AbsentDefineKey("NEW_FLAG"), true, "1");
        CHECK(inserted.ok);
        CHECK(!inserted.stale);
        CHECK(inserted.text == "#define NEW_FLAG 1\nvoid main() {}\n");
    }
    {
        const std::vector<DefineDeclaration> decls = ScanDefineDeclarations(kD5);
        CHECK(decls.size() == 1);
        const DefineEdit edited = EditDefineValue(kD5, decls[0].key, 0.75f);
        const std::string expected = std::string("#define VIGNETTE_RADIUS ") + FormatDefineFloat(0.75f) +
            "    // {\"widget\":\"slider\", \"min\": 0.0, \"max\": 1.0, \"step\": 0.01, \"label\": \"Radius\"}";
        CHECK(edited.ok);
        CHECK(edited.text == expected);
        const std::vector<DefineDeclaration> again = ScanDefineDeclarations(edited.text);
        CHECK(again.size() == 1);
        CHECK(again[0].displayLabel == "Radius");
        CHECK(again[0].hasMetadata);
        const nlohmann::json metadata = nlohmann::json::parse(again[0].metadataText);
        CHECK(metadata["widget"] == "slider");
        CHECK(metadata["label"] == "Radius");
    }
    {
        const char* simple = "#define SHADOWS\n#define VIGNETTE_RADIUS 0.5 // {\"widget\":\"slider\", \"label\": \"Radius\"}\nvoid main() {}\n";
        const std::vector<DefineDeclaration> now = ScanDefineDeclarations(simple);
        const std::vector<DefineSeenBefore> before = ScanDefinesBeforeFix(simple);
        CHECK(now.size() == before.size());
        for (size_t i = 0; i < now.size(); ++i) {
            CHECK(now[i].name == before[i].name);
            CHECK(now[i].originalLine == before[i].line);
            CHECK(now[i].isEnabled == before[i].enabled);
            CHECK(now[i].hasValue == before[i].hasValue);
            CHECK(now[i].floatValue == before[i].floatValue);
            CHECK(now[i].displayLabel.find(" (line ") == std::string::npos);
        }
        CHECK(now[1].displayLabel == "Radius");
    }
}

void TestValuesAndCompile() {
    {
        const std::string intSource = "uniform int u_amt = 2; // {\"label\":\"Amt\"}\n";
        ControlParse parsed = ParseUniformControls(intSource);
        const int sourceDefault = parsed.controls[0].iValue;
        bool threw = false;
        try {
            ApplyLegacyControlValues(parsed.controls, nlohmann::json{{"u_amt", 0.7}});
        } catch (...) {
            threw = true;
        }
        CHECK(!threw);
        CHECK(parsed.controls[0].iValue == sourceDefault);

        const std::string tintSource = "uniform vec3 u_tint = vec3(1.0, 0.5, 0.0); // {\"label\":\"Tint\"}\n";
        ControlParse tint = ParseUniformControls(tintSource);
        const ControlParse tintDefault = ParseUniformControls(tintSource);
        threw = false;
        try {
            ApplyLegacyControlValues(tint.controls, nlohmann::json{{"u_tint", 0.5}});
        } catch (...) {
            threw = true;
        }
        CHECK(!threw);
        CHECK(tint.controls[0] == tintDefault.controls[0]);

        const std::string gainSource = "uniform float u_gain = 0.2; // {\"label\":\"Gain\"}\n";
        ControlParse gain = ParseUniformControls(gainSource);
        const nlohmann::json savedGain = nlohmann::json{{"u_gain", 0.7}};
        ApplyLegacyControlValues(gain.controls, savedGain);
        CHECK(gain.controls[0].fValue == savedGain["u_gain"].get<float>());

        nlohmann::json oldAmt = nlohmann::json::object();
        oldAmt["u_amt"] = 0.7;
        const int truncated = oldAmt["u_amt"];
        CHECK(truncated == 0);
        nlohmann::json oldTint = nlohmann::json::object();
        oldTint["u_tint"] = 0.5;
        bool oldThrew = false;
        try {
            std::vector<float> values = oldTint["u_tint"];
            (void)values;
        } catch (const nlohmann::json::type_error&) {
            oldThrew = true;
        }
        CHECK(oldThrew);
    }
    {
        const std::string source = "uniform float u_amt = 2.0; // {\"label\":\"Amt\"}\n";
        const ControlParse parsed = ParseUniformControls(source);
        ShaderControlState saved;
        saved.name = "u_amt";
        saved.type = "vec3";
        saved.v3[0] = 0.7f;
        saved.v3[1] = 0.1f;
        saved.v3[2] = 0.2f;
        const std::vector<ShaderControlState> carried = CarryControlValues(parsed.controls, {saved});
        CHECK(carried.size() == 1);
        CHECK(carried[0] == parsed.controls[0]);
    }
    {
        const std::vector<DefineDeclaration> decls = ScanDefineDeclarations(kD1);
        const DefineDeclaration* scale = FindDefine(decls, "SCALE", 2);
        CHECK(scale != nullptr);
        const uint64_t r1 = scale->key.revision;
        const DefineEdit edited = EditDefineValue(kD1, scale->key, 3.0f);
        CHECK(edited.ok);
        ShaderBundle live;
        live.source = kD1;
        live.shadertoyMode = false;
        live.pinCount = 1;
        live.programHandle = 4;
        live.controls = ParseUniformControls(kD1).controls;
        FakeCompiler compiler;
        const CandidateResult result = ApplyCandidate(
            live, edited.text,
            [&compiler](const std::string& source, bool mode) {
                return compiler.compile(source + "\nCOMPILE_FAIL", mode);
            },
            ControlValuePolicy::SourceDefaults,
            [&compiler](int handle) { compiler.release(handle); },
            Locate);
        CHECK(!result.committed);
        CHECK(result.live == live);
        CHECK(result.draftText == edited.text);
        const std::vector<DefineDeclaration> after = ScanDefineDeclarations(result.live.source);
        const DefineDeclaration* still = FindDefine(after, "SCALE", 2);
        CHECK(still != nullptr);
        CHECK(still->key.revision == r1);
        CHECK(still->key.lineText == scale->key.lineText);
        CHECK(SourceRevision(result.live.source) == r1);
    }
}

void TestGrammar() {
    {
        const char* source = R"(#if 0
uniform float u_a = 0.1; // {"label":"A"}
#elif 1
uniform float u_b = 0.2; // {"label":"B"}
#else
uniform float u_c = 0.3; // {"label":"C"}
#endif
void main() {}
)";
        const ControlParse parsed = ParseUniformControls(source);
        CHECK(parsed.warnings.empty());
        CHECK(parsed.controls.size() == 1);
        CHECK(parsed.controls[0].name == "u_b");
        const ClassifiedSource classified = ClassifyLines(source);
        CHECK(classified.lines[1].state == LineState::Inactive);
        CHECK(classified.lines[3].state == LineState::Active);
        CHECK(classified.lines[5].state == LineState::Inactive);
    }
    {
        const char* source = R"(#if 1
uniform float u_same = 0.2; // {"label":"S"}
#elif LEVEL > 1
uniform float u_same = 0.8; // {"label":"S"}
#endif
void main() {}
)";
        const ControlParse parsed = ParseUniformControls(source);
        CHECK(FindControl(parsed.controls, "u_same") == nullptr);
        CHECK(parsed.warnings.size() == 1);
        CHECK(parsed.warnings[0].find("u_same") != std::string::npos);
        CHECK(parsed.warnings[0].find("lines 2 and 4") != std::string::npos);
        const ClassifiedSource classified = ClassifyLines(source);
        CHECK(classified.lines[1].state == LineState::Unknown);
        CHECK(classified.lines[3].state == LineState::Unknown);
    }
    {
        const char* source = R"(#if 1
#define FOO
#elif LEVEL > 1
#endif
#ifdef FOO
uniform float u_on = 0.2; // {"label":"On"}
#else
uniform float u_off = 0.8; // {"label":"Off"}
#endif
void main() {}
)";
        const ControlParse parsed = ParseUniformControls(source);
        CHECK(FindControl(parsed.controls, "u_on") != nullptr);
        CHECK(FindControl(parsed.controls, "u_off") != nullptr);
        const ClassifiedSource classified = ClassifyLines(source);
        CHECK(classified.lines[5].state == LineState::Unknown);
        CHECK(classified.lines[7].state == LineState::Unknown);
    }
    {
        const char* source = R"(#ifdef GL_ES
uniform float u_a = 1.0; // {"label":"A"}
#else
uniform float u_a = 2.0; // {"label":"A"}
#endif
#ifdef __VERSION__
uniform float u_b = 1.0; // {"label":"B"}
#else
uniform float u_c = 1.0; // {"label":"C"}
#endif
#ifndef GEMINI_SHADER_HELPERS
uniform float u_g = 1.0; // {"label":"G"}
#endif
void main() {}
)";
        const ControlParse parsed = ParseUniformControls(source);
        CHECK(FindControl(parsed.controls, "u_a") == nullptr);
        CHECK(FindControl(parsed.controls, "u_b") != nullptr);
        CHECK(FindControl(parsed.controls, "u_c") != nullptr);
        CHECK(FindControl(parsed.controls, "u_g") != nullptr);
        CHECK(!parsed.warnings.empty());
        const ClassifiedSource classified = ClassifyLines(source);
        CHECK(classified.lines[1].state == LineState::Unknown);
        CHECK(classified.lines[3].state == LineState::Unknown);
        CHECK(classified.lines[6].state == LineState::Unknown);
        CHECK(classified.lines[8].state == LineState::Unknown);
        CHECK(classified.lines[11].state == LineState::Unknown);
    }
    {
        const char* extra = R"(#define A
#ifdef A
uniform float u_a = 0.2; // {"label":"A"}
#endif
#endif
uniform float u_b = 0.8; // {"label":"B"}
void main() {}
)";
        const ClassifiedSource classified = ClassifyLines(extra);
        CHECK(classified.lines[2].state == LineState::Active);
        CHECK(classified.lines[5].state == LineState::Unknown);
        const ControlParse parsed = ParseUniformControls(extra);
        CHECK(FindControl(parsed.controls, "u_a") != nullptr);
        CHECK(FindControl(parsed.controls, "u_b") != nullptr);
        CHECK(parsed.warnings.empty());

        const char* open = R"(#if 1
uniform float u_a = 0.2; // {"label":"A"}
void main() {}
)";
        const ClassifiedSource unclosed = ClassifyLines(open);
        CHECK(unclosed.lines[0].state == LineState::Unknown);
        CHECK(unclosed.lines[1].state == LineState::Unknown);
        CHECK(ParseUniformControls(open).controls.size() == 1);
    }
    {
        const char* ifdefMissing = R"(#ifdef NOT_YET
uniform float u_a = 0.2; // {"label":"A"}
#else
uniform float u_b = 0.8; // {"label":"B"}
#endif
)";
        const ControlParse parsed = ParseUniformControls(ifdefMissing);
        CHECK(FindControl(parsed.controls, "u_a") == nullptr);
        CHECK(FindControl(parsed.controls, "u_b") != nullptr);

        const char* ifMissing = R"(#if NOT_YET
uniform float u_a = 0.2; // {"label":"A"}
#else
uniform float u_b = 0.8; // {"label":"B"}
#endif
)";
        const ClassifiedSource classified = ClassifyLines(ifMissing);
        CHECK(classified.lines[1].state == LineState::Unknown);
        CHECK(classified.lines[3].state == LineState::Unknown);

        const char* definedNo = R"(#if defined(NOT_YET)
uniform float u_a = 0.2; // {"label":"A"}
#else
uniform float u_b = 0.8; // {"label":"B"}
#endif
)";
        CHECK(FindControl(ParseUniformControls(definedNo).controls, "u_b") != nullptr);
        CHECK(FindControl(ParseUniformControls(definedNo).controls, "u_a") == nullptr);

        const char* definedWord = R"(#if defined NOT_YET
uniform float u_a = 0.2; // {"label":"A"}
#else
uniform float u_b = 0.8; // {"label":"B"}
#endif
)";
        CHECK(ParseUniformControls(definedWord).controls[0].name == "u_b");

        const char* notDefined = R"(#if !defined(NOT_YET)
uniform float u_a = 0.2; // {"label":"A"}
#else
uniform float u_b = 0.8; // {"label":"B"}
#endif
)";
        CHECK(ParseUniformControls(notDefined).controls[0].name == "u_a");
    }
    {
        const char* zero = R"(#define N 0
#if N
uniform float u_a = 0.2; // {"label":"A"}
#else
uniform float u_b = 0.8; // {"label":"B"}
#endif
)";
        CHECK(ParseUniformControls(zero).controls[0].name == "u_b");
        const char* one = R"(#define N 1
#if N
uniform float u_a = 0.2; // {"label":"A"}
#else
uniform float u_b = 0.8; // {"label":"B"}
#endif
)";
        CHECK(ParseUniformControls(one).controls[0].name == "u_a");
    }
    {
        const char* hidden = R"(/*
#define HIDDEN
*/
#ifdef HIDDEN
uniform float u_a = 0.2; // {"label":"A"}
#else
uniform float u_b = 0.8; // {"label":"B"}
#endif
void main() {}
)";
        const ControlParse parsed = ParseUniformControls(hidden);
        CHECK(FindControl(parsed.controls, "u_a") == nullptr);
        CHECK(FindControl(parsed.controls, "u_b") != nullptr);
        bool sawHidden = false;
        for (const DefineDeclaration& decl : ScanDefineDeclarations(hidden)) {
            if (decl.name == "HIDDEN")
                sawHidden = true;
        }
        CHECK(!sawHidden);
    }
    {
        const char* inner = R"(#if 1
#if QUALITY > 1
uniform float u_gain = 0.2; // {"label":"Gain"}
#else
uniform float u_gain = 0.8; // {"label":"Gain"}
#endif
uniform float u_keep = 0.5; // {"label":"Keep"}
#endif
void main() {}
)";
        const ControlParse parsed = ParseUniformControls(inner);
        CHECK(FindControl(parsed.controls, "u_gain") == nullptr);
        CHECK(FindControl(parsed.controls, "u_keep") != nullptr);
        CHECK(ClassifyLines(inner).lines[6].state == LineState::Active);
        CHECK(!parsed.warnings.empty());
    }
}

} // namespace

void TestShaderPreprocess() {
    TestUniforms();
    TestDefines();
    TestValuesAndCompile();
    TestGrammar();
}
