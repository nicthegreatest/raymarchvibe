#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Minimal view of the user shader source (not the injected prelude).
// This is not a full preprocessor. Anything it cannot decide is Unknown.

enum class LineState {
    Active,
    Inactive,
    Unknown
};

struct ClassifiedLine {
    LineState state = LineState::Active;
    bool commentOnly = false;
    bool inBlockComment = false;
};

struct ClassifiedSource {
    std::vector<ClassifiedLine> lines;
};

ClassifiedSource ClassifyLines(const std::string& source);

// FNV-1a 64 of the exact source text a control was read from.
uint64_t SourceRevision(const std::string& source);

struct UniformMatch {
    int lineIndex = 0;
    std::string type;
    std::string name;
    std::string defaultText;
    bool hasDefault = false;
    std::string jsonText;
};

struct UniformSelection {
    std::vector<UniformMatch> kept;
    std::vector<std::string> warnings;
};

// Inactive declarations are dropped. One candidate becomes the control.
// Two or more candidates (an Unknown branch) produce a warning and no control.
UniformSelection SelectUniformDeclarations(const std::string& source);

struct DefineKey {
    uint64_t revision = 0;
    int lineIndex = -1;
    std::string name;
    std::string lineText;
    bool absent = false;
};

// The old "insert #define at the top" path. A stale key must not use this.
DefineKey AbsentDefineKey(const std::string& name);

struct DefineDeclaration {
    DefineKey key;
    std::string name;
    std::string originalValueString;
    float floatValue = 0.0f;
    bool hasValue = false;
    bool isEnabled = true;
    int originalLine = -1;
    std::string metadataText;
    bool hasMetadata = false;
    std::string displayLabel;
};

// Active and Unknown `#define` / `//#define` lines. Inactive lines are omitted.
// Sorted by name, then by line. Repeated names are labelled `NAME (line N)`.
std::vector<DefineDeclaration> ScanDefineDeclarations(const std::string& source);

struct DefineEdit {
    bool ok = false;
    bool stale = false;
    std::string text;
    std::string error;
};

// Same formatting the old editor used: `ostringstream << float`.
std::string FormatDefineFloat(float value);

// Replaces only the value token. A revision or line-text mismatch is stale
// and leaves `text` equal to `source`.
DefineEdit EditDefineValue(const std::string& source, const DefineKey& key, float newValue);

// Changes only the keyed line. Disable prefixes `//`. Enable removes the first
// `//` and trims, matching the previous single-line behaviour.
// An absent key inserts `#define NAME [value]` at the top when enabling.
DefineEdit ToggleDefine(const std::string& source, const DefineKey& key, bool enable, const std::string& originalValue);
