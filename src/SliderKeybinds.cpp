#include "SliderKeybinds.h"

#include <cmath>
#include <cstdio>

namespace {

struct NamedKey {
    int code;
    const char* token;
};

const NamedKey kNamedKeys[] = {
    {kBindKeySpace, "Space"},
    {kBindKeyEscape, "Escape"},
    {kBindKeyEnter, "Enter"},
    {kBindKeyTab, "Tab"},
    {kBindKeyBackspace, "Backspace"},
    {kBindKeyDelete, "Delete"},
    {kBindKeyRight, "Right"},
    {kBindKeyLeft, "Left"},
    {kBindKeyDown, "Down"},
    {kBindKeyUp, "Up"},
    {kBindKeyLeftShift, "Shift"},
    {kBindKeyRightShift, "Shift"},
    {kBindKeyLeftControl, "Ctrl"},
    {kBindKeyRightControl, "Ctrl"},
    {kBindKeyLeftAlt, "Alt"},
    {kBindKeyRightAlt, "Alt"},
    {kBindKeyLeftSuper, "Super"},
    {kBindKeyRightSuper, "Super"},
};

const int kSuggestedDown[kSuggestedPairCount] = {'Q', 'R', 'T', 'Y', 'U'};
const int kSuggestedUp[kSuggestedPairCount] = {'E', 'F', 'G', 'H', 'J'};

bool SameToken(const std::string& text, const char* literal) {
    std::size_t index = 0;
    for (; literal[index] != '\0'; ++index) {
        if (index >= text.size())
            return false;
        unsigned char left = static_cast<unsigned char>(text[index]);
        unsigned char right = static_cast<unsigned char>(literal[index]);
        if (left >= 'A' && left <= 'Z')
            left = static_cast<unsigned char>(left - 'A' + 'a');
        if (right >= 'A' && right <= 'Z')
            right = static_cast<unsigned char>(right - 'A' + 'a');
        if (left != right)
            return false;
    }
    return index == text.size();
}

bool IsLetter(int key) {
    return (key >= 'A' && key <= 'Z') || (key >= 'a' && key <= 'z');
}

float ClampFloat(float value, float minValue, float maxValue) {
    if (value < minValue)
        return minValue;
    if (value > maxValue)
        return maxValue;
    return value;
}

} // namespace

bool SliderKeybindTable::Key::operator<(const Key& other) const {
    if (nodeId != other.nodeId)
        return nodeId < other.nodeId;
    return uniformName < other.uniformName;
}

int NormalizeBindKey(int key) {
    if (key >= 'a' && key <= 'z')
        return key - 'a' + 'A';
    return key;
}

bool IsCameraReservedKey(int key) {
    key = NormalizeBindKey(key);
    return key == 'W' || key == 'A' || key == 'S' || key == 'D';
}

bool IsReservedBindKey(int key) {
    key = NormalizeBindKey(key);
    if (IsCameraReservedKey(key))
        return true;
    if (key >= kBindKeyF1 && key <= kBindKeyF7)
        return true;
    if (key == kBindKeyF11 || key == kBindKeyF12)
        return true;
    switch (key) {
    case kBindKeyEscape:
    case kBindKeySpace:
    case kBindKeyTab:
    case kBindKeyEnter:
    case kBindKeyBackspace:
    case kBindKeyDelete:
    case kBindKeyLeftShift:
    case kBindKeyRightShift:
    case kBindKeyLeftControl:
    case kBindKeyRightControl:
    case kBindKeyLeftAlt:
    case kBindKeyRightAlt:
    case kBindKeyLeftSuper:
    case kBindKeyRightSuper:
        return true;
    default:
        return false;
    }
}

std::string KeyToken(int key) {
    key = NormalizeBindKey(key);
    for (const NamedKey& named : kNamedKeys) {
        if (named.code == key)
            return named.token;
    }
    if (key >= 'A' && key <= 'Z')
        return std::string(1, static_cast<char>(key));
    if (key >= '0' && key <= '9')
        return std::string(1, static_cast<char>(key));
    if (key >= kBindKeyF1 && key <= kBindKeyF1 + 24)
        return "F" + std::to_string(key - kBindKeyF1 + 1);
    return "Key" + std::to_string(key);
}

std::optional<int> KeyFromToken(const std::string& token) {
    if (token.empty())
        return std::nullopt;
    for (const NamedKey& named : kNamedKeys) {
        if (SameToken(token, named.token))
            return named.code;
    }
    if ((token[0] == 'F' || token[0] == 'f') && token.size() > 1) {
        int number = 0;
        bool digits = true;
        for (std::size_t index = 1; index < token.size(); ++index) {
            const unsigned char digit = static_cast<unsigned char>(token[index]);
            if (digit < '0' || digit > '9') {
                digits = false;
                break;
            }
            number = number * 10 + static_cast<int>(digit - '0');
        }
        if (digits && number >= 1 && number <= 25)
            return kBindKeyF1 + (number - 1);
    }
    if (token.size() > 3 && (token[0] == 'K' || token[0] == 'k') && (token[1] == 'e' || token[1] == 'E') && (token[2] == 'y' || token[2] == 'Y')) {
        int number = 0;
        bool digits = token.size() > 3;
        for (std::size_t index = 3; index < token.size(); ++index) {
            const unsigned char digit = static_cast<unsigned char>(token[index]);
            if (digit < '0' || digit > '9') {
                digits = false;
                break;
            }
            number = number * 10 + static_cast<int>(digit - '0');
        }
        if (digits)
            return number;
    }
    if (token.size() == 1) {
        const unsigned char character = static_cast<unsigned char>(token[0]);
        if (IsLetter(character) || (character >= '0' && character <= '9'))
            return NormalizeBindKey(static_cast<int>(character));
    }
    return std::nullopt;
}

std::string ReservedKeyMessage(int key) {
    const std::string token = KeyToken(key);
    if (IsCameraReservedKey(key))
        return token + " is reserved for the camera";
    return token + " is reserved";
}

std::string AlreadyBoundMessage(int key, const std::string& otherDisplayName) {
    return KeyToken(key) + " is already bound to " + otherDisplayName;
}

std::optional<SliderKeyPair> SliderKeybindTable::Find(int nodeId, const std::string& uniformName) const {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found == m_binds.end())
        return std::nullopt;
    return found->second;
}

std::string SliderKeybindTable::OwnerDisplayName(int nodeId, int key, const std::string& exceptUniform) const {
    key = NormalizeBindKey(key);
    if (key == 0)
        return {};
    for (const auto& entry : m_binds) {
        if (entry.first.nodeId != nodeId || entry.first.uniformName == exceptUniform)
            continue;
        if (entry.second.down == key || entry.second.up == key)
            return entry.second.displayName.empty() ? entry.first.uniformName : entry.second.displayName;
    }
    return {};
}

bool SliderKeybindTable::Assign(int nodeId, const std::string& uniformName, int down, int up, const std::string& displayName) {
    down = NormalizeBindKey(down);
    up = NormalizeBindKey(up);
    if (uniformName.empty() || down == 0 || up == 0 || down == up)
        return false;
    if (IsReservedBindKey(down) || IsReservedBindKey(up))
        return false;
    if (!OwnerDisplayName(nodeId, down, uniformName).empty() || !OwnerDisplayName(nodeId, up, uniformName).empty())
        return false;
    SliderKeyPair pair;
    pair.down = down;
    pair.up = up;
    pair.displayName = displayName.empty() ? uniformName : displayName;
    m_binds[Key{nodeId, uniformName}] = pair;
    return true;
}

void SliderKeybindTable::SetDisplayName(int nodeId, const std::string& uniformName, const std::string& displayName) {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found == m_binds.end() || displayName.empty())
        return;
    found->second.displayName = displayName;
}

void SliderKeybindTable::Retain(int nodeId, const std::vector<std::string>& namesStillPresent) {
    std::map<std::string, bool> live;
    for (const std::string& name : namesStillPresent)
        live[name] = true;
    for (auto it = m_binds.begin(); it != m_binds.end();) {
        if (it->first.nodeId == nodeId && live.find(it->first.uniformName) == live.end())
            it = m_binds.erase(it);
        else
            ++it;
    }
}

std::vector<KeybindRow> SliderKeybindTable::Rows(int nodeId) const {
    std::vector<KeybindRow> rows;
    for (const auto& entry : m_binds) {
        if (entry.first.nodeId != nodeId)
            continue;
        KeybindRow row;
        row.uniformName = entry.first.uniformName;
        row.displayName = entry.second.displayName.empty() ? entry.first.uniformName : entry.second.displayName;
        row.down = entry.second.down;
        row.up = entry.second.up;
        rows.push_back(row);
    }
    return rows;
}

std::optional<KeyPair> NextSuggestedPair(const SliderKeybindTable& table, int nodeId) {
    for (int index = 0; index < kSuggestedPairCount; ++index) {
        const int down = kSuggestedDown[index];
        const int up = kSuggestedUp[index];
        if (IsReservedBindKey(down) || IsReservedBindKey(up))
            continue;
        if (!table.OwnerDisplayName(nodeId, down, "").empty() || !table.OwnerDisplayName(nodeId, up, "").empty())
            continue;
        KeyPair pair;
        pair.down = down;
        pair.up = up;
        return pair;
    }
    return std::nullopt;
}

std::string BindSession::Begin(int nodeId, const std::string& uniformName, const std::string& displayName) {
    m_phase = BindPhase::ListeningDown;
    m_nodeId = nodeId;
    m_uniformName = uniformName;
    m_displayName = displayName.empty() ? uniformName : displayName;
    m_pendingDown = 0;
    return FormatListenDownStatus(m_displayName);
}

std::string BindSession::Cancel() {
    m_phase = BindPhase::Idle;
    m_pendingDown = 0;
    return FormatCancelStatus();
}

BindOffer BindSession::OnKeyPress(int key, SliderKeybindTable& table) {
    BindOffer offer;
    if (m_phase == BindPhase::Idle)
        return offer;

    key = NormalizeBindKey(key);
    offer.consumed = true;
    if (key == kBindKeyEscape) {
        offer.cancelled = true;
        offer.status = Cancel();
        return offer;
    }
    if (IsReservedBindKey(key)) {
        offer.status = ReservedKeyMessage(key);
        return offer;
    }
    const std::string owner = table.OwnerDisplayName(m_nodeId, key, m_uniformName);
    if (!owner.empty()) {
        offer.status = AlreadyBoundMessage(key, owner);
        return offer;
    }
    if (m_phase == BindPhase::ListeningUp && key == m_pendingDown) {
        offer.status = FormatSameKeyStatus();
        return offer;
    }
    if (m_phase == BindPhase::ListeningDown) {
        m_pendingDown = key;
        m_phase = BindPhase::ListeningUp;
        offer.status = FormatListenUpStatus(m_displayName, key);
        return offer;
    }
    if (!table.Assign(m_nodeId, m_uniformName, m_pendingDown, key, m_displayName)) {
        offer.status = AlreadyBoundMessage(key, m_displayName);
        return offer;
    }
    m_phase = BindPhase::Idle;
    m_pendingDown = 0;
    offer.committed = true;
    const std::optional<SliderKeyPair> saved = table.Find(m_nodeId, m_uniformName);
    if (saved.has_value())
        offer.status = FormatBoundStatus(saved->displayName, saved->down, saved->up);
    else
        offer.status = FormatBoundStatus(m_displayName, key, key);
    return offer;
}

std::string BindSession::UseNextPair(int nodeId, const std::string& uniformName, const std::string& displayName, SliderKeybindTable& table) {
    const std::optional<KeyPair> pair = NextSuggestedPair(table, nodeId);
    if (!pair.has_value())
        return FormatNoSuggestedPairStatus();
    const std::string shown = displayName.empty() ? uniformName : displayName;
    if (!table.Assign(nodeId, uniformName, pair->down, pair->up, shown))
        return FormatNoSuggestedPairStatus();
    m_phase = BindPhase::Idle;
    m_pendingDown = 0;
    m_nodeId = nodeId;
    m_uniformName = uniformName;
    m_displayName = shown;
    return FormatBoundStatus(shown, pair->down, pair->up);
}

FloatRamp RampFloat(float value, float minValue, float maxValue, NudgeModifier modifier, int direction, float deltaTime,
    bool locked, bool textInput) {
    FloatRamp result;
    result.value = value;
    if (locked || textInput || direction == 0 || !(deltaTime > 0.0f) || !std::isfinite(deltaTime))
        return result;
    if (!(maxValue > minValue) || !std::isfinite(value))
        return result;
    float rate = (maxValue - minValue) / kRampFullRangeSeconds;
    if (modifier == NudgeModifier::Ctrl)
        rate *= kRampCtrlMultiplier;
    else if (modifier == NudgeModifier::Shift)
        rate /= kRampShiftDivisor;
    const float step = rate * deltaTime * (direction > 0 ? 1.0f : -1.0f);
    const float next = ClampFloat(value + step, minValue, maxValue);
    result.value = next;
    result.changed = next != value;
    return result;
}

IntRamp RampInt(int value, int minValue, int maxValue, NudgeModifier modifier, int direction, float deltaTime,
    float accumulated, bool locked, bool textInput) {
    IntRamp result;
    result.value = value;
    result.accumulated = accumulated;
    if (locked || textInput || direction == 0 || !(deltaTime > 0.0f) || !std::isfinite(deltaTime))
        return result;
    if (maxValue < minValue)
        return result;
    if (maxValue == minValue) {
        result.accumulated = 0.0f;
        return result;
    }
    if (direction > 0 && value >= maxValue) {
        result.value = maxValue;
        result.accumulated = 0.0f;
        return result;
    }
    if (direction < 0 && value <= minValue) {
        result.value = minValue;
        result.accumulated = 0.0f;
        return result;
    }

    const long long span = static_cast<long long>(maxValue) - static_cast<long long>(minValue);
    float interval = kRampFullRangeSeconds / static_cast<float>(span);
    int step = 1;
    if (modifier == NudgeModifier::Ctrl)
        step = kIntRampCtrlStep;
    else if (modifier == NudgeModifier::Shift)
        interval *= kRampShiftDivisor;
    if (!(interval > 0.0f))
        return result;

    const double total = static_cast<double>(accumulated) + static_cast<double>(deltaTime);
    int steps = static_cast<int>(std::floor(total / static_cast<double>(interval)));
    if (steps < 0)
        steps = 0;
    const int room = direction > 0 ? maxValue - value : value - minValue;
    const int maxSteps = step > 0 ? (room + step - 1) / step : 0;
    bool hitRail = false;
    if (steps >= maxSteps) {
        steps = maxSteps;
        hitRail = true;
    }
    const long long delta = static_cast<long long>(step) * static_cast<long long>(steps);
    long long next = static_cast<long long>(value) + (direction > 0 ? delta : -delta);
    if (next < static_cast<long long>(minValue))
        next = minValue;
    if (next > static_cast<long long>(maxValue))
        next = maxValue;
    result.value = static_cast<int>(next);
    result.changed = result.value != value;
    if (hitRail)
        result.accumulated = 0.0f;
    else
        result.accumulated = static_cast<float>(total - static_cast<double>(steps) * static_cast<double>(interval));
    if (result.accumulated < 0.0f)
        result.accumulated = 0.0f;
    return result;
}

ComponentRamp RampFloatComponents(float* values, int count, int componentIndex, float minValue, float maxValue,
    NudgeModifier modifier, int direction, float deltaTime, bool locked, bool textInput) {
    ComponentRamp result;
    if (values == nullptr || count <= 0)
        return result;
    const auto applyOne = [&](int index) {
        const FloatRamp ramp = RampFloat(values[index], minValue, maxValue, modifier, direction, deltaTime, locked, textInput);
        values[index] = ramp.value;
        if (ramp.changed)
            result.changed = true;
    };
    if (componentIndex < 0) {
        for (int index = 0; index < count; ++index)
            applyOne(index);
        return result;
    }
    if (componentIndex >= count)
        return result;
    applyOne(componentIndex);
    return result;
}

bool ApplyBoolPress(bool value, BoolKeyPress press) {
    if (press == BoolKeyPress::Down)
        return false;
    if (press == BoolKeyPress::Up || press == BoolKeyPress::Both)
        return true;
    return value;
}

std::string FormatRampNumber(float value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.4g", static_cast<double>(value));
    return buffer;
}

std::string FormatMovedStatus(const std::string& displayName, const std::string& valueText, int key) {
    return displayName + "  " + valueText + "  " + KeyToken(key);
}

std::string FormatListenDownStatus(const std::string& displayName) {
    return "Press the down key for " + displayName + ", or Esc to cancel";
}

std::string FormatListenUpStatus(const std::string& displayName, int downKey) {
    return "Press the up key for " + displayName + " (down is " + KeyToken(downKey) + "), or Esc to cancel";
}

std::string FormatBoundStatus(const std::string& displayName, int downKey, int upKey) {
    return displayName + " bound to " + KeyToken(downKey) + " / " + KeyToken(upKey);
}

std::string FormatCancelStatus() {
    return "Bind cancelled";
}

std::string FormatSameKeyStatus() {
    return "A slider needs two different keys";
}

std::string FormatNoSuggestedPairStatus() {
    return "The suggested pairs are already in use";
}

nlohmann::json KeybindsToJson(const SliderKeybindTable& table, int nodeId) {
    nlohmann::json object = nlohmann::json::object();
    for (const KeybindRow& row : table.Rows(nodeId)) {
        object[row.uniformName] = {
            {"down", KeyToken(row.down)},
            {"up", KeyToken(row.up)}
        };
    }
    return object;
}

void LoadKeybindsFromJson(SliderKeybindTable& table, int nodeId, const nlohmann::json& keybinds,
    const std::vector<std::string>& knownUniforms) {
    if (!keybinds.is_object())
        return;
    std::map<std::string, bool> known;
    for (const std::string& name : knownUniforms)
        known[name] = true;
    for (auto it = keybinds.begin(); it != keybinds.end(); ++it) {
        const std::string name = it.key();
        if (known.find(name) == known.end())
            continue;
        if (!it.value().is_object())
            continue;
        const nlohmann::json& entry = it.value();
        if (!entry.contains("down") || !entry.contains("up"))
            continue;
        if (!entry["down"].is_string() || !entry["up"].is_string())
            continue;
        const std::optional<int> down = KeyFromToken(entry["down"].get<std::string>());
        const std::optional<int> up = KeyFromToken(entry["up"].get<std::string>());
        if (!down.has_value() || !up.has_value())
            continue;
        table.Assign(nodeId, name, *down, *up, name);
    }
}

void LoadKeybindsFromEffectJson(SliderKeybindTable& table, int nodeId, const nlohmann::json& effect,
    const std::vector<std::string>& knownUniforms) {
    if (!effect.is_object() || !effect.contains("keybinds"))
        return;
    LoadKeybindsFromJson(table, nodeId, effect["keybinds"], knownUniforms);
}
