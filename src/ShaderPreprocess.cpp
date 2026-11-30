#include "ShaderPreprocess.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <nlohmann/json.hpp>

namespace {

bool IsSpace(unsigned char c) {
    return std::isspace(c) != 0;
}

bool IsIdentStart(unsigned char c) {
    return std::isalpha(c) != 0 || c == '_';
}

bool IsIdentChar(unsigned char c) {
    return std::isalnum(c) != 0 || c == '_';
}

std::string Trim(const std::string& text) {
    const char* whitespace = " \t\n\r\f\v";
    const auto first = text.find_first_not_of(whitespace);
    if (first == std::string::npos)
        return "";
    const auto last = text.find_last_not_of(whitespace);
    return text.substr(first, last - first + 1);
}

bool ReadIdentifier(const std::string& text, size_t& index, std::string& name) {
    if (index >= text.size() || !IsIdentStart(static_cast<unsigned char>(text[index])))
        return false;
    const size_t start = index;
    ++index;
    while (index < text.size() && IsIdentChar(static_cast<unsigned char>(text[index])))
        ++index;
    name = text.substr(start, index - start);
    return true;
}

bool ExactNameAt(const std::string& text, size_t pos, const std::string& name) {
    if (name.empty() || pos + name.size() > text.size() || text.compare(pos, name.size(), name) != 0)
        return false;
    if (pos > 0 && IsIdentChar(static_cast<unsigned char>(text[pos - 1])))
        return false;
    const size_t end = pos + name.size();
    if (end < text.size() && IsIdentChar(static_cast<unsigned char>(text[end])))
        return false;
    return true;
}

// Names the app must not guess. The driver, the GL headers, or the injected
// prelude may define them. The user source does not tell us which.
bool AlwaysUnresolvable(const std::string& name) {
    return name == "GEMINI_SHADER_HELPERS" || name.rfind("GL_", 0) == 0 || name.rfind("__", 0) == 0;
}

bool ParseIntegerLiteral(const std::string& text, long long& out) {
    const std::string trimmed = Trim(text);
    if (trimmed.empty())
        return false;
    size_t index = 0;
    if (trimmed[0] == '+' || trimmed[0] == '-') {
        if (trimmed.size() == 1)
            return false;
        index = 1;
    }
    if (!std::isdigit(static_cast<unsigned char>(trimmed[index])))
        return false;
    for (size_t i = index; i < trimmed.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(trimmed[i])))
            return false;
    }
    try {
        size_t used = 0;
        out = std::stoll(trimmed, &used, 10);
        return used == trimmed.size();
    } catch (const std::exception&) {
        return false;
    }
}

struct LineRec {
    std::string text;
    std::string ending;
    std::string code;
    bool commentOnly = false;
    bool inBlockComment = false;
    bool startsInBlock = false;
    LineState state = LineState::Active;
};

std::vector<LineRec> SplitLines(const std::string& source) {
    std::vector<LineRec> lines;
    std::string current;
    for (size_t i = 0; i < source.size(); ++i) {
        if (source[i] != '\n') {
            current.push_back(source[i]);
            continue;
        }
        LineRec line;
        if (!current.empty() && current.back() == '\r') {
            current.pop_back();
            line.ending = "\r\n";
        } else {
            line.ending = "\n";
        }
        line.text = std::move(current);
        current.clear();
        lines.push_back(std::move(line));
    }
    if (!current.empty()) {
        LineRec line;
        line.text = std::move(current);
        lines.push_back(std::move(line));
    }
    return lines;
}

std::string JoinLines(const std::vector<LineRec>& lines) {
    std::string out;
    for (const LineRec& line : lines) {
        out += line.text;
        out += line.ending;
    }
    return out;
}

// Comments are removed from `code`. A `//` ends the code. A block comment
// does not, and a `//` inside a block comment is not a line comment.
void ScanComments(std::vector<LineRec>& lines) {
    bool inBlock = false;
    for (LineRec& line : lines) {
        line.startsInBlock = inBlock;
        bool sawCode = false;
        bool touchedBlock = inBlock;
        std::string code;
        for (size_t i = 0; i < line.text.size();) {
            if (inBlock) {
                touchedBlock = true;
                if (i + 1 < line.text.size() && line.text[i] == '*' && line.text[i + 1] == '/') {
                    inBlock = false;
                    i += 2;
                } else {
                    ++i;
                }
                continue;
            }
            if (i + 1 < line.text.size() && line.text[i] == '/' && line.text[i + 1] == '*') {
                inBlock = true;
                touchedBlock = true;
                i += 2;
                continue;
            }
            if (i + 1 < line.text.size() && line.text[i] == '/' && line.text[i + 1] == '/')
                break;
            const unsigned char c = static_cast<unsigned char>(line.text[i]);
            if (!IsSpace(c))
                sawCode = true;
            code.push_back(line.text[i]);
            ++i;
        }
        line.code = std::move(code);
        line.commentOnly = !sawCode;
        line.inBlockComment = !sawCode && touchedBlock;
    }
}

bool PositionInComment(const std::string& text, size_t pos, bool startsInBlock) {
    bool inBlock = startsInBlock;
    for (size_t i = 0; i < pos && i < text.size();) {
        if (inBlock) {
            if (i + 1 < text.size() && text[i] == '*' && text[i + 1] == '/') {
                inBlock = false;
                i += 2;
            } else {
                ++i;
            }
            continue;
        }
        if (i + 1 < text.size() && text[i] == '/' && text[i + 1] == '*') {
            inBlock = true;
            i += 2;
            continue;
        }
        if (i + 1 < text.size() && text[i] == '/' && text[i + 1] == '/')
            return true;
        ++i;
    }
    return inBlock;
}

enum class DirectiveKind {
    None,
    If,
    Ifdef,
    Ifndef,
    Elif,
    Else,
    Endif,
    Define,
    Undef,
    Other
};

struct Directive {
    DirectiveKind kind = DirectiveKind::None;
    std::string argument;
};

Directive ParseDirective(const std::string& code) {
    size_t index = 0;
    while (index < code.size() && IsSpace(static_cast<unsigned char>(code[index])))
        ++index;
    if (index >= code.size() || code[index] != '#')
        return {};
    ++index;
    while (index < code.size() && IsSpace(static_cast<unsigned char>(code[index])))
        ++index;
    const size_t start = index;
    while (index < code.size() && IsIdentChar(static_cast<unsigned char>(code[index])))
        ++index;
    const std::string keyword = code.substr(start, index - start);
    while (index < code.size() && IsSpace(static_cast<unsigned char>(code[index])))
        ++index;
    Directive directive;
    directive.argument = Trim(code.substr(index));
    if (keyword == "if")
        directive.kind = DirectiveKind::If;
    else if (keyword == "ifdef")
        directive.kind = DirectiveKind::Ifdef;
    else if (keyword == "ifndef")
        directive.kind = DirectiveKind::Ifndef;
    else if (keyword == "elif")
        directive.kind = DirectiveKind::Elif;
    else if (keyword == "else")
        directive.kind = DirectiveKind::Else;
    else if (keyword == "endif")
        directive.kind = DirectiveKind::Endif;
    else if (keyword == "define")
        directive.kind = DirectiveKind::Define;
    else if (keyword == "undef")
        directive.kind = DirectiveKind::Undef;
    else if (!keyword.empty())
        directive.kind = DirectiveKind::Other;
    return directive;
}

enum class Cond {
    True,
    False,
    Unknown
};

struct Macro {
    bool defined = false;
    bool unresolvable = false;
    bool integer = false;
    long long value = 0;
};

struct MacroChange {
    int line = 0;
    std::string name;
    bool hadPrevious = false;
    Macro previous;
};

using MacroTable = std::unordered_map<std::string, Macro>;

void Poison(MacroTable& macros, const std::string& name) {
    if (name.empty())
        return;
    Macro poisoned;
    poisoned.unresolvable = true;
    macros[name] = poisoned;
}

Cond DefinedStatus(const MacroTable& macros, const std::string& name) {
    if (AlwaysUnresolvable(name))
        return Cond::Unknown;
    const auto it = macros.find(name);
    if (it == macros.end())
        return Cond::False;
    if (it->second.unresolvable)
        return Cond::Unknown;
    return it->second.defined ? Cond::True : Cond::False;
}

bool StartsWithKeyword(const std::string& text, const char* keyword) {
    const size_t length = std::char_traits<char>::length(keyword);
    if (text.size() < length || text.compare(0, length, keyword) != 0)
        return false;
    if (text.size() > length && IsIdentChar(static_cast<unsigned char>(text[length])))
        return false;
    return true;
}

// `defined(NAME)` or `defined NAME`. Anything else is not this form.
bool ParseDefinedCall(const std::string& text, std::string& name) {
    if (!StartsWithKeyword(text, "defined"))
        return false;
    const std::string rest = Trim(text.substr(7));
    if (rest.empty())
        return false;
    size_t index = 0;
    if (rest[0] == '(') {
        index = 1;
        while (index < rest.size() && IsSpace(static_cast<unsigned char>(rest[index])))
            ++index;
        if (!ReadIdentifier(rest, index, name))
            return false;
        while (index < rest.size() && IsSpace(static_cast<unsigned char>(rest[index])))
            ++index;
        if (index >= rest.size() || rest[index] != ')')
            return false;
        ++index;
        while (index < rest.size() && IsSpace(static_cast<unsigned char>(rest[index])))
            ++index;
        return index == rest.size();
    }
    if (!ReadIdentifier(rest, index, name))
        return false;
    return index == rest.size();
}

Cond EvalIntegerMacro(const MacroTable& macros, const std::string& name) {
    if (AlwaysUnresolvable(name))
        return Cond::Unknown;
    const auto it = macros.find(name);
    if (it == macros.end() || it->second.unresolvable || !it->second.integer)
        return Cond::Unknown;
    return it->second.value != 0 ? Cond::True : Cond::False;
}

// Understood forms: integer literal, integer macro, defined(NAME), !defined(NAME).
// Comparisons, arithmetic, &&, ||, and anything else are Unknown.
Cond EvalIfExpression(const std::string& expression, const MacroTable& macros) {
    const std::string text = Trim(expression);
    if (text.empty())
        return Cond::Unknown;
    if (text[0] == '!') {
        const std::string rest = Trim(text.substr(1));
        std::string name;
        if (!ParseDefinedCall(rest, name))
            return Cond::Unknown;
        const Cond status = DefinedStatus(macros, name);
        if (status == Cond::Unknown)
            return Cond::Unknown;
        return status == Cond::True ? Cond::False : Cond::True;
    }
    std::string definedName;
    if (ParseDefinedCall(text, definedName))
        return DefinedStatus(macros, definedName);
    long long number = 0;
    if (ParseIntegerLiteral(text, number))
        return number != 0 ? Cond::True : Cond::False;
    size_t index = 0;
    std::string name;
    if (ReadIdentifier(text, index, name) && index == text.size())
        return EvalIntegerMacro(macros, name);
    return Cond::Unknown;
}

Cond EvalIfdef(const std::string& argument, bool negated, const MacroTable& macros) {
    const std::string text = Trim(argument);
    size_t index = 0;
    std::string name;
    if (!ReadIdentifier(text, index, name) || index != text.size())
        return Cond::Unknown;
    const Cond status = DefinedStatus(macros, name);
    if (status == Cond::Unknown)
        return Cond::Unknown;
    const bool defined = status == Cond::True;
    const bool taken = negated ? !defined : defined;
    return taken ? Cond::True : Cond::False;
}

std::string FirstIdentifier(const std::string& text) {
    size_t index = 0;
    while (index < text.size() && IsSpace(static_cast<unsigned char>(text[index])))
        ++index;
    std::string name;
    if (!ReadIdentifier(text, index, name))
        return "";
    return name;
}

struct DefineBinding {
    std::string name;
    bool functionLike = false;
    bool hasInteger = false;
    long long value = 0;
    bool valid = false;
};

DefineBinding ParseDefineBinding(const std::string& argument) {
    DefineBinding binding;
    size_t index = 0;
    if (!ReadIdentifier(argument, index, binding.name))
        return binding;
    binding.valid = true;
    if (index < argument.size() && argument[index] == '(') {
        binding.functionLike = true;
        return binding;
    }
    while (index < argument.size() && IsSpace(static_cast<unsigned char>(argument[index])))
        ++index;
    const std::string rest = Trim(argument.substr(index));
    if (rest.empty())
        return binding;
    long long number = 0;
    if (ParseIntegerLiteral(rest, number)) {
        binding.hasInteger = true;
        binding.value = number;
    }
    return binding;
}

void PoisonDirectives(const LineRec& line, MacroTable& macros) {
    const Directive directive = ParseDirective(line.code);
    if (directive.kind != DirectiveKind::Define && directive.kind != DirectiveKind::Undef)
        return;
    const std::string name = directive.kind == DirectiveKind::Define
        ? ParseDefineBinding(directive.argument).name
        : FirstIdentifier(directive.argument);
    Poison(macros, name);
}

void RevertRange(std::vector<MacroChange>& history, MacroTable& macros, int fromExclusive, int throughInclusive) {
    for (int i = static_cast<int>(history.size()) - 1; i >= 0; --i) {
        if (history[static_cast<size_t>(i)].line <= fromExclusive || history[static_cast<size_t>(i)].line > throughInclusive)
            continue;
        const MacroChange change = history[static_cast<size_t>(i)];
        if (change.hadPrevious)
            macros[change.name] = change.previous;
        else
            macros.erase(change.name);
        history.erase(history.begin() + i);
    }
}

struct Frame {
    int startLine = 0;
    LineState outer = LineState::Active;
    LineState body = LineState::Active;
    bool chainUnknown = false;
    bool taken = false;
};

LineState CurrentState(const std::vector<Frame>& stack) {
    if (stack.empty())
        return LineState::Active;
    return stack.back().body;
}

// An expression we cannot decide makes this branch and the branches already
// seen in the same chain Unknown. Defines inside that range are unresolvable
// afterwards, because we no longer know whether the compiler saw them.
void PoisonChain(Frame& frame, int throughLine, std::vector<LineRec>& lines, std::vector<MacroChange>& history, MacroTable& macros) {
    frame.chainUnknown = true;
    frame.body = LineState::Unknown;
    frame.taken = false;
    RevertRange(history, macros, frame.startLine, throughLine);
    for (int i = frame.startLine + 1; i <= throughLine && i < static_cast<int>(lines.size()); ++i) {
        lines[static_cast<size_t>(i)].state = LineState::Unknown;
        PoisonDirectives(lines[static_cast<size_t>(i)], macros);
    }
}

void PushFrame(std::vector<Frame>& stack, int lineIndex, Cond cond) {
    Frame frame;
    frame.startLine = lineIndex;
    frame.outer = CurrentState(stack);
    if (frame.outer == LineState::Inactive) {
        frame.body = LineState::Inactive;
        frame.chainUnknown = cond == Cond::Unknown;
    } else if (frame.outer == LineState::Unknown || cond == Cond::Unknown) {
        frame.body = LineState::Unknown;
        frame.chainUnknown = true;
    } else if (cond == Cond::True) {
        frame.body = LineState::Active;
        frame.taken = true;
    } else {
        frame.body = LineState::Inactive;
    }
    stack.push_back(frame);
}

void OnElif(Frame& frame, Cond cond, int lineIndex, std::vector<LineRec>& lines, std::vector<MacroChange>& history, MacroTable& macros) {
    if (frame.outer == LineState::Inactive) {
        frame.body = LineState::Inactive;
        if (cond == Cond::Unknown)
            frame.chainUnknown = true;
        return;
    }
    if (cond == Cond::Unknown) {
        PoisonChain(frame, lineIndex, lines, history, macros);
        return;
    }
    if (frame.chainUnknown || frame.outer == LineState::Unknown) {
        frame.body = LineState::Unknown;
        frame.chainUnknown = true;
        return;
    }
    if (frame.taken) {
        frame.body = LineState::Inactive;
        return;
    }
    if (cond == Cond::True) {
        frame.body = LineState::Active;
        frame.taken = true;
        return;
    }
    frame.body = LineState::Inactive;
}

void OnElse(Frame& frame) {
    if (frame.outer == LineState::Inactive) {
        frame.body = LineState::Inactive;
        return;
    }
    if (frame.chainUnknown || frame.outer == LineState::Unknown) {
        frame.body = LineState::Unknown;
        frame.chainUnknown = true;
        return;
    }
    if (frame.taken) {
        frame.body = LineState::Inactive;
        return;
    }
    frame.body = LineState::Active;
    frame.taken = true;
}

void Remember(std::vector<MacroChange>& history, MacroTable& macros, int line, const std::string& name, const Macro* next) {
    MacroChange change;
    change.line = line;
    change.name = name;
    const auto it = macros.find(name);
    change.hadPrevious = it != macros.end();
    if (change.hadPrevious)
        change.previous = it->second;
    history.push_back(change);
    if (next != nullptr)
        macros[name] = *next;
    else
        macros.erase(name);
}

void ApplyMacro(int lineIndex, LineState state, const Directive& directive, std::vector<MacroChange>& history, MacroTable& macros) {
    if (state == LineState::Inactive)
        return;
    if (directive.kind == DirectiveKind::Define) {
        const DefineBinding binding = ParseDefineBinding(directive.argument);
        if (!binding.valid)
            return;
        if (state == LineState::Unknown || AlwaysUnresolvable(binding.name)) {
            Poison(macros, binding.name);
            return;
        }
        Macro macro;
        macro.defined = true;
        if (binding.hasInteger && !binding.functionLike) {
            macro.integer = true;
            macro.value = binding.value;
        }
        Remember(history, macros, lineIndex, binding.name, &macro);
        return;
    }
    const std::string name = FirstIdentifier(directive.argument);
    if (name.empty())
        return;
    if (state == LineState::Unknown || AlwaysUnresolvable(name)) {
        Poison(macros, name);
        return;
    }
    Remember(history, macros, lineIndex, name, nullptr);
}

std::vector<LineRec> Analyze(const std::string& source) {
    std::vector<LineRec> lines = SplitLines(source);
    ScanComments(lines);

    std::vector<Frame> stack;
    std::vector<MacroChange> history;
    MacroTable macros;
    bool forceUnknown = false;

    for (int index = 0; index < static_cast<int>(lines.size()); ++index) {
        LineRec& line = lines[static_cast<size_t>(index)];
        if (forceUnknown)
            line.state = LineState::Unknown;
        else
            line.state = CurrentState(stack);

        const Directive directive = ParseDirective(line.code);
        if (directive.kind == DirectiveKind::None || directive.kind == DirectiveKind::Other)
            continue;

        if (forceUnknown) {
            if (directive.kind == DirectiveKind::Define || directive.kind == DirectiveKind::Undef)
                ApplyMacro(index, LineState::Unknown, directive, history, macros);
            continue;
        }

        if (directive.kind == DirectiveKind::If || directive.kind == DirectiveKind::Elif) {
            const Cond cond = EvalIfExpression(directive.argument, macros);
            if (directive.kind == DirectiveKind::If) {
                PushFrame(stack, index, cond);
            } else if (stack.empty()) {
                forceUnknown = true;
                line.state = LineState::Unknown;
            } else {
                OnElif(stack.back(), cond, index, lines, history, macros);
            }
            continue;
        }
        if (directive.kind == DirectiveKind::Ifdef || directive.kind == DirectiveKind::Ifndef) {
            const Cond cond = EvalIfdef(directive.argument, directive.kind == DirectiveKind::Ifndef, macros);
            PushFrame(stack, index, cond);
            continue;
        }
        if (directive.kind == DirectiveKind::Else) {
            if (stack.empty()) {
                forceUnknown = true;
                line.state = LineState::Unknown;
            } else {
                OnElse(stack.back());
            }
            continue;
        }
        if (directive.kind == DirectiveKind::Endif) {
            if (stack.empty()) {
                forceUnknown = true;
                line.state = LineState::Unknown;
            } else {
                stack.pop_back();
            }
            continue;
        }
        if (directive.kind == DirectiveKind::Define || directive.kind == DirectiveKind::Undef)
            ApplyMacro(index, line.state, directive, history, macros);
    }

    // A missing #endif is the compiler's error. The open region is Unknown
    // so we do not pretend a branch was taken.
    if (!stack.empty()) {
        const int from = stack.front().startLine;
        RevertRange(history, macros, from, static_cast<int>(lines.size()) - 1);
        for (int index = from; index < static_cast<int>(lines.size()); ++index) {
            lines[static_cast<size_t>(index)].state = LineState::Unknown;
            if (index != from)
                PoisonDirectives(lines[static_cast<size_t>(index)], macros);
        }
    }
    return lines;
}

const std::regex& UniformRegex() {
    static const std::regex pattern(
        R"(uniform\s+(float|int|bool|vec2|vec3|vec4)\s+([a-zA-Z_][a-zA-Z0-9_]*)(?:\s*=\s*([^;]+))?;\s*//\s*(\{.*\}))");
    return pattern;
}

const std::regex& DefineRegex() {
    static const std::regex pattern(R"(^\s*(//)?\s*#define\s+([a-zA-Z_][a-zA-Z0-9_]*)(?:\s+(.*))?)");
    return pattern;
}

std::string HiddenSliderWarning(const std::string& name, const std::vector<int>& lineNumbers) {
    std::ostringstream out;
    out << "Control \"" << name << "\" is declared in more than one #if branch that the app can't tell apart (lines ";
    for (size_t i = 0; i < lineNumbers.size(); ++i) {
        if (i > 0 && i + 1 == lineNumbers.size())
            out << (lineNumbers.size() == 2 ? " and " : ", and ");
        else if (i > 0)
            out << ", ";
        out << lineNumbers[i];
    }
    out << "). Its slider is hidden.";
    return out.str();
}

bool ReplaceValueToken(std::string& line, const std::string& name, const std::string& formatted, std::string& error) {
    const size_t definePos = line.find("#define");
    if (definePos == std::string::npos) {
        error = "Define line has no #define.";
        return false;
    }
    size_t index = definePos + 7;
    while (index < line.size() && IsSpace(static_cast<unsigned char>(line[index])))
        ++index;
    if (!ExactNameAt(line, index, name)) {
        error = "Define line does not declare that name.";
        return false;
    }
    index += name.size();
    while (index < line.size() && IsSpace(static_cast<unsigned char>(line[index])))
        ++index;
    if (index >= line.size() || (index + 1 < line.size() && line.compare(index, 2, "//") == 0)) {
        error = "Define line has no value.";
        return false;
    }
    size_t tokenEnd = index;
    while (tokenEnd < line.size() && !IsSpace(static_cast<unsigned char>(line[tokenEnd])))
        ++tokenEnd;
    line.replace(index, tokenEnd - index, formatted);
    return true;
}

bool DefineOnLine(const std::string& line, const std::string& name, bool& enabled) {
    const std::string trimmed = Trim(line);
    std::smatch match;
    if (!std::regex_match(trimmed, match, DefineRegex()))
        return false;
    if (match[2].str() != name)
        return false;
    enabled = !match[1].matched;
    return true;
}

DefineEdit StaleEdit(const std::string& source) {
    DefineEdit edit;
    edit.stale = true;
    edit.text = source;
    edit.error = "Define control is stale. The source changed.";
    return edit;
}

bool KeyMatches(const std::string& source, const DefineKey& key, std::vector<LineRec>& lines) {
    if (SourceRevision(source) != key.revision)
        return false;
    lines = SplitLines(source);
    if (key.lineIndex < 0 || key.lineIndex >= static_cast<int>(lines.size()))
        return false;
    return lines[static_cast<size_t>(key.lineIndex)].text == key.lineText;
}

} // namespace

ClassifiedSource ClassifyLines(const std::string& source) {
    const std::vector<LineRec> analyzed = Analyze(source);
    ClassifiedSource classified;
    classified.lines.reserve(analyzed.size());
    for (const LineRec& line : analyzed) {
        ClassifiedLine out;
        out.state = line.state;
        out.commentOnly = line.commentOnly;
        out.inBlockComment = line.inBlockComment;
        classified.lines.push_back(out);
    }
    return classified;
}

uint64_t SourceRevision(const std::string& source) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : source) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    return hash;
}

UniformSelection SelectUniformDeclarations(const std::string& source) {
    const std::vector<LineRec> lines = Analyze(source);
    std::vector<std::string> order;
    std::unordered_map<std::string, std::vector<UniformMatch>> grouped;
    for (int index = 0; index < static_cast<int>(lines.size()); ++index) {
        const LineRec& line = lines[static_cast<size_t>(index)];
        if (line.state == LineState::Inactive)
            continue;
        size_t searchFrom = 0;
        while (searchFrom < line.text.size()) {
            const std::string rest = line.text.substr(searchFrom);
            std::smatch match;
            if (!std::regex_search(rest, match, UniformRegex()))
                break;
            const size_t pos = searchFrom + static_cast<size_t>(match.position(0));
            if (PositionInComment(line.text, pos, line.startsInBlock)) {
                searchFrom = pos + 1;
                continue;
            }
            UniformMatch found;
            found.lineIndex = index;
            found.type = match[1].str();
            found.name = match[2].str();
            if (match[3].matched) {
                found.defaultText = Trim(match[3].str());
                found.hasDefault = !found.defaultText.empty();
            }
            found.jsonText = match[4].str();
            if (grouped.find(found.name) == grouped.end())
                order.push_back(found.name);
            grouped[found.name].push_back(found);
            searchFrom = pos + static_cast<size_t>(match.length(0));
            if (searchFrom == pos)
                ++searchFrom;
        }
    }

    UniformSelection selection;
    for (const std::string& name : order) {
        const std::vector<UniformMatch>& matches = grouped[name];
        if (matches.size() == 1) {
            selection.kept.push_back(matches[0]);
            continue;
        }
        std::vector<int> lineNumbers;
        lineNumbers.reserve(matches.size());
        for (const UniformMatch& match : matches)
            lineNumbers.push_back(match.lineIndex + 1);
        selection.warnings.push_back(HiddenSliderWarning(name, lineNumbers));
    }
    return selection;
}

DefineKey AbsentDefineKey(const std::string& name) {
    DefineKey key;
    key.name = name;
    key.absent = true;
    key.lineIndex = -1;
    return key;
}

std::vector<DefineDeclaration> ScanDefineDeclarations(const std::string& source) {
    const std::vector<LineRec> lines = Analyze(source);
    const uint64_t revision = SourceRevision(source);
    std::vector<DefineDeclaration> declarations;
    for (int index = 0; index < static_cast<int>(lines.size()); ++index) {
        const LineRec& line = lines[static_cast<size_t>(index)];
        if (line.state == LineState::Inactive || line.inBlockComment)
            continue;
        const std::string trimmed = Trim(line.text);
        std::smatch match;
        if (!std::regex_match(trimmed, match, DefineRegex()))
            continue;
        DefineDeclaration decl;
        decl.name = match[2].str();
        decl.isEnabled = !match[1].matched;
        decl.originalLine = index + 1;
        decl.key.revision = revision;
        decl.key.lineIndex = index;
        decl.key.name = decl.name;
        decl.key.lineText = line.text;
        decl.key.absent = false;
        decl.displayLabel = decl.name;
        if (match[3].matched) {
            const std::string rest = match[3].str();
            const size_t commentPos = rest.find("//");
            std::string jsonText;
            if (commentPos != std::string::npos) {
                decl.originalValueString = Trim(rest.substr(0, commentPos));
                jsonText = Trim(rest.substr(commentPos + 2));
            } else {
                decl.originalValueString = Trim(rest);
            }
            decl.hasValue = !decl.originalValueString.empty();
            if (decl.hasValue) {
                try {
                    decl.floatValue = std::stof(decl.originalValueString);
                } catch (const std::exception&) {
                }
            }
            if (!jsonText.empty()) {
                try {
                    const nlohmann::json metadata = nlohmann::json::parse(jsonText);
                    decl.hasMetadata = true;
                    decl.metadataText = jsonText;
                    if (metadata.is_object() && metadata.contains("label") && metadata["label"].is_string()) {
                        const std::string label = metadata["label"].get<std::string>();
                        if (!label.empty())
                            decl.displayLabel = label;
                    }
                } catch (const std::exception&) {
                }
            }
        }
        declarations.push_back(std::move(decl));
    }
    std::sort(declarations.begin(), declarations.end(), [](const DefineDeclaration& a, const DefineDeclaration& b) {
        if (a.name != b.name)
            return a.name < b.name;
        return a.key.lineIndex < b.key.lineIndex;
    });
    for (size_t i = 0; i < declarations.size();) {
        size_t j = i + 1;
        while (j < declarations.size() && declarations[j].name == declarations[i].name)
            ++j;
        if (j - i > 1) {
            for (size_t k = i; k < j; ++k)
                declarations[k].displayLabel += " (line " + std::to_string(declarations[k].originalLine) + ")";
        }
        i = j;
    }
    return declarations;
}

std::string FormatDefineFloat(float value) {
    std::ostringstream out;
    out << value;
    return out.str();
}

DefineEdit EditDefineValue(const std::string& source, const DefineKey& key, float newValue) {
    if (key.absent) {
        DefineEdit edit;
        edit.text = source;
        edit.error = "Define value edit needs a declaration line.";
        return edit;
    }
    std::vector<LineRec> lines;
    if (!KeyMatches(source, key, lines))
        return StaleEdit(source);
    std::string error;
    std::string updated = lines[static_cast<size_t>(key.lineIndex)].text;
    if (!ReplaceValueToken(updated, key.name, FormatDefineFloat(newValue), error)) {
        DefineEdit edit;
        edit.text = source;
        edit.error = error;
        return edit;
    }
    lines[static_cast<size_t>(key.lineIndex)].text = std::move(updated);
    DefineEdit edit;
    edit.ok = true;
    edit.text = JoinLines(lines);
    return edit;
}

DefineEdit ToggleDefine(const std::string& source, const DefineKey& key, bool enable, const std::string& originalValue) {
    if (key.absent) {
        DefineEdit edit;
        edit.ok = true;
        edit.text = source;
        if (enable) {
            std::string line = "#define " + key.name;
            if (!originalValue.empty())
                line += " " + originalValue;
            edit.text = line + "\n" + source;
        }
        return edit;
    }
    std::vector<LineRec> lines;
    if (!KeyMatches(source, key, lines))
        return StaleEdit(source);
    LineRec& line = lines[static_cast<size_t>(key.lineIndex)];
    bool enabled = false;
    if (!DefineOnLine(line.text, key.name, enabled)) {
        DefineEdit edit;
        edit.text = source;
        edit.error = "Define line does not declare that name.";
        return edit;
    }
    if (enable && !enabled) {
        const size_t commentPos = line.text.find("//");
        if (commentPos != std::string::npos) {
            line.text.erase(commentPos, 2);
            line.text = Trim(line.text);
        }
    } else if (!enable && enabled) {
        line.text = "//" + line.text;
    }
    DefineEdit edit;
    edit.ok = true;
    edit.text = JoinLines(lines);
    return edit;
}
