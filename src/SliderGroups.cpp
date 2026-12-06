#include "SliderGroups.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <set>

namespace {

std::string LowerAscii(std::string text) {
    for (char& ch : text) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return text;
}

std::string TrimAscii(const std::string& text) {
    size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0)
        ++begin;
    size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
        --end;
    return text.substr(begin, end - begin);
}

void FlushToken(std::string& current, std::vector<std::string>& tokens) {
    if (current.empty())
        return;
    tokens.push_back(current);
    current.clear();
}

std::vector<std::string> Tokens(const std::string& text) {
    std::vector<std::string> tokens;
    std::string current;
    bool prevWasLower = false;
    for (unsigned char unit : text) {
        if (std::isalnum(unit) == 0) {
            FlushToken(current, tokens);
            prevWasLower = false;
            continue;
        }
        if (std::isupper(unit) != 0 && prevWasLower)
            FlushToken(current, tokens);
        current.push_back(static_cast<char>(std::tolower(unit)));
        prevWasLower = std::islower(unit) != 0;
    }
    FlushToken(current, tokens);
    return tokens;
}

bool ContainsAny(const std::string& nameLower, const std::string& labelLower, std::initializer_list<const char*> needles) {
    for (const char* needle : needles) {
        const std::string key(needle);
        if (nameLower.find(key) != std::string::npos || labelLower.find(key) != std::string::npos)
            return true;
    }
    return false;
}

bool HasToken(const std::vector<std::string>& tokens, const char* token) {
    const std::string key(token);
    return std::find(tokens.begin(), tokens.end(), key) != tokens.end();
}

bool HasAnyToken(const std::vector<std::string>& tokens, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        if (HasToken(tokens, name))
            return true;
    }
    return false;
}

bool MatchesColour(const std::string& nameLower, const std::string& labelLower) {
    return ContainsAny(nameLower, labelLower,
        {"colour", "color", "palette", "rgb", "tint", "hue", "saturation", "chroma", "glow"});
}

bool MatchesAudio(const std::string& nameLower, const std::string& labelLower, const std::vector<std::string>& tokens) {
    if (ContainsAny(nameLower, labelLower, {"audio", "bass", "pulse", "beat", "fft", "treble", "volume", "react", "amplitude"}))
        return true;
    return HasAnyToken(tokens, {"mid", "mids", "amp"});
}

bool MatchesMotion(const std::string& nameLower, const std::string& labelLower, const std::vector<std::string>& tokens) {
    if (ContainsAny(nameLower, labelLower, {"speed", "warp", "rotate", "zoom", "spin", "orbit", "twist", "flow", "scroll", "frequency"}))
        return true;
    return HasAnyToken(tokens, {"time", "pan", "angle"});
}

bool MatchesQuality(const std::string& nameLower, const std::string& labelLower, const std::vector<std::string>& tokens) {
    if (ContainsAny(nameLower, labelLower, {"steps", "iteration", "quality", "detail", "epsilon", "sample", "march"}))
        return true;
    return HasToken(tokens, "lod");
}

bool MatchesCamera(const std::string& nameLower, const std::string& labelLower, const std::vector<std::string>& tokens) {
    if (ContainsAny(nameLower, labelLower, {"camera", "fov"}))
        return true;
    return HasToken(tokens, "cam");
}

bool MatchesDebug(const std::string& nameLower, const std::string& labelLower, const std::vector<std::string>& tokens) {
    if (ContainsAny(nameLower, labelLower, {"debug", "shownormal", "show_normal"}))
        return true;
    return HasToken(tokens, "show") && HasAnyToken(tokens, {"normal", "normals"});
}

bool KnownGroup(const std::string& text, SliderGroup& out) {
    if (text == "colour" || text == "color") {
        out = SliderGroup::Colour;
        return true;
    }
    if (text == "motion") {
        out = SliderGroup::Motion;
        return true;
    }
    if (text == "audio") {
        out = SliderGroup::Audio;
        return true;
    }
    if (text == "quality") {
        out = SliderGroup::Quality;
        return true;
    }
    if (text == "other") {
        out = SliderGroup::Other;
        return true;
    }
    if (text == "look") {
        out = SliderGroup::Look;
        return true;
    }
    if (text == "shape") {
        out = SliderGroup::Shape;
        return true;
    }
    if (text == "camera") {
        out = SliderGroup::Camera;
        return true;
    }
    if (text == "debug") {
        out = SliderGroup::Debug;
        return true;
    }
    return false;
}

float ClampFloat(float value, float minValue, float maxValue) {
    if (value < minValue)
        return minValue;
    if (value > maxValue)
        return maxValue;
    return value;
}

} // namespace

const char* SliderGroupLabel(SliderGroup group) {
    switch (group) {
    case SliderGroup::Colour:
        return "Colour";
    case SliderGroup::Motion:
        return "Motion";
    case SliderGroup::Audio:
        return "Audio";
    case SliderGroup::Quality:
        return "Quality";
    case SliderGroup::Other:
        return "Other";
    case SliderGroup::Look:
        return "Look";
    case SliderGroup::Shape:
        return "Shape";
    case SliderGroup::Camera:
        return "Camera";
    case SliderGroup::Debug:
        return "Debug";
    }
    return "Other";
}

SliderGroup ResolveSliderGroup(const std::string& name, const std::string& label, const std::string& glslType,
    bool isColor, bool isPalette, const std::string& explicitGroup) {
    (void)glslType;
    SliderGroup chosen = SliderGroup::Other;
    if (KnownGroup(LowerAscii(TrimAscii(explicitGroup)), chosen))
        return chosen;

    if (isColor || isPalette)
        return SliderGroup::Colour;

    const std::string nameLower = LowerAscii(name);
    const std::string labelLower = LowerAscii(label);
    std::vector<std::string> tokens = Tokens(name);
    const std::vector<std::string> labelTokens = Tokens(label);
    tokens.insert(tokens.end(), labelTokens.begin(), labelTokens.end());

    // Colour, then Debug, then Audio, then Camera, then Motion, then Quality.
    // Display order is different. An audio word still wins a clash with a motion word.
    // Camera beats Motion so camSpeed is Camera, not Motion. Look and Shape are
    // assigned only by the explicit "group" key.
    if (MatchesColour(nameLower, labelLower))
        return SliderGroup::Colour;
    if (MatchesDebug(nameLower, labelLower, tokens))
        return SliderGroup::Debug;
    if (MatchesAudio(nameLower, labelLower, tokens))
        return SliderGroup::Audio;
    if (MatchesCamera(nameLower, labelLower, tokens))
        return SliderGroup::Camera;
    if (MatchesMotion(nameLower, labelLower, tokens))
        return SliderGroup::Motion;
    if (MatchesQuality(nameLower, labelLower, tokens))
        return SliderGroup::Quality;
    return SliderGroup::Other;
}

std::vector<SliderGroup> GroupsWithMembers(const std::vector<SliderGroup>& resolvedInDeclarationOrder) {
    bool present[kSliderGroupCount] = {};
    for (SliderGroup group : resolvedInDeclarationOrder) {
        const int index = static_cast<int>(group);
        if (index >= 0 && index < kSliderGroupCount)
            present[index] = true;
    }
    std::vector<SliderGroup> shown;
    for (SliderGroup group : kSliderGroupOrder) {
        if (present[static_cast<int>(group)])
            shown.push_back(group);
    }
    return shown;
}

std::vector<size_t> MemberIndices(const std::vector<SliderGroup>& resolvedInDeclarationOrder, SliderGroup group) {
    std::vector<size_t> indexes;
    for (size_t index = 0; index < resolvedInDeclarationOrder.size(); ++index) {
        if (resolvedInDeclarationOrder[index] == group)
            indexes.push_back(index);
    }
    return indexes;
}

NudgeModifier NudgeModifierFromKeys(bool shift, bool ctrl) {
    if (ctrl)
        return NudgeModifier::Ctrl;
    if (shift)
        return NudgeModifier::Shift;
    return NudgeModifier::None;
}

int WheelNotches(float wheel) {
    if (wheel == 0.0f)
        return 0;
    const long rounded = std::lround(static_cast<double>(wheel));
    if (rounded > 0)
        return static_cast<int>(rounded);
    if (rounded < 0)
        return static_cast<int>(rounded);
    return wheel > 0.0f ? 1 : -1;
}

float NudgeFloat(float value, float minValue, float maxValue, NudgeModifier modifier, int notches) {
    if (notches == 0 || !(maxValue > minValue))
        return value;
    float fraction = 0.01f;
    if (modifier == NudgeModifier::Ctrl)
        fraction = 0.10f;
    else if (modifier == NudgeModifier::Shift)
        fraction = 0.001f;
    const float stepped = value + (maxValue - minValue) * fraction * static_cast<float>(notches);
    return ClampFloat(stepped, minValue, maxValue);
}

int NudgeInt(int value, int minValue, int maxValue, NudgeModifier modifier, int notches) {
    if (notches == 0 || maxValue < minValue)
        return value;
    const int step = modifier == NudgeModifier::Ctrl ? 10 : 1;
    const long long next = static_cast<long long>(value) + static_cast<long long>(step) * static_cast<long long>(notches);
    if (next < static_cast<long long>(minValue))
        return minValue;
    if (next > static_cast<long long>(maxValue))
        return maxValue;
    return static_cast<int>(next);
}

void NudgeFloatComponents(float* values, int count, int componentIndex, float minValue, float maxValue,
    NudgeModifier modifier, int notches) {
    if (values == nullptr || count <= 0)
        return;
    if (componentIndex < 0) {
        for (int index = 0; index < count; ++index)
            values[index] = NudgeFloat(values[index], minValue, maxValue, modifier, notches);
        return;
    }
    if (componentIndex >= count)
        return;
    values[componentIndex] = NudgeFloat(values[componentIndex], minValue, maxValue, modifier, notches);
}

bool NudgeBool(bool value, int notches) {
    if (notches == 0)
        return value;
    return !value;
}

void ApplyDeclaredSliderValue(SliderValueState& live, const SliderValueState& declared) {
    live = declared;
}

bool SliderLockSet::Key::operator<(const Key& other) const {
    if (nodeId != other.nodeId)
        return nodeId < other.nodeId;
    return uniformName < other.uniformName;
}

bool SliderLockSet::IsLocked(int nodeId, const std::string& uniformName) const {
    return m_locked.find(Key{nodeId, uniformName}) != m_locked.end();
}

void SliderLockSet::SetLocked(int nodeId, const std::string& uniformName, bool locked) {
    const Key key{nodeId, uniformName};
    if (locked)
        m_locked.insert(key);
    else
        m_locked.erase(key);
}

bool SliderLockSet::Toggle(int nodeId, const std::string& uniformName) {
    const bool locked = !IsLocked(nodeId, uniformName);
    SetLocked(nodeId, uniformName, locked);
    return locked;
}

void SliderLockSet::Retain(int nodeId, const std::vector<std::string>& namesStillPresent) {
    std::set<std::string> live(namesStillPresent.begin(), namesStillPresent.end());
    for (auto it = m_locked.begin(); it != m_locked.end();) {
        if (it->nodeId == nodeId && live.find(it->uniformName) == live.end())
            it = m_locked.erase(it);
        else
            ++it;
    }
}
