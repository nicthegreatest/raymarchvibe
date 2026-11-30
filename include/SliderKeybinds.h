#pragma once

// Perform-panel keyboard binds and hold-to-ramp. No GLFW, OpenGL, or ImGui.
// Key codes match GLFW 3 so the app can pass glfw key codes through.
// Letter keys are matched case-insensitively (stored as A–Z).

#include "SliderGroups.h"

#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <vector>

inline constexpr int kBindKeySpace = 32;
inline constexpr int kBindKeyA = 65;
inline constexpr int kBindKeyZ = 90;
inline constexpr int kBindKeyEscape = 256;
inline constexpr int kBindKeyEnter = 257;
inline constexpr int kBindKeyTab = 258;
inline constexpr int kBindKeyBackspace = 259;
inline constexpr int kBindKeyDelete = 261;
inline constexpr int kBindKeyRight = 262;
inline constexpr int kBindKeyLeft = 263;
inline constexpr int kBindKeyDown = 264;
inline constexpr int kBindKeyUp = 265;
inline constexpr int kBindKeyF1 = 290;
inline constexpr int kBindKeyF2 = 291;
inline constexpr int kBindKeyF7 = 296;
inline constexpr int kBindKeyF11 = 300;
inline constexpr int kBindKeyF12 = 301;
inline constexpr int kBindKeyLeftShift = 340;
inline constexpr int kBindKeyLeftControl = 341;
inline constexpr int kBindKeyLeftAlt = 342;
inline constexpr int kBindKeyLeftSuper = 343;
inline constexpr int kBindKeyRightShift = 344;
inline constexpr int kBindKeyRightControl = 345;
inline constexpr int kBindKeyRightAlt = 346;
inline constexpr int kBindKeyRightSuper = 347;

// A full slider range takes this many seconds with no modifier.
inline constexpr float kRampFullRangeSeconds = 3.0f;
inline constexpr float kRampShiftDivisor = 10.0f;
inline constexpr float kRampCtrlMultiplier = 4.0f;
// Integers step by this many units when Ctrl is held. Shift does not change the step size.
inline constexpr int kIntRampCtrlStep = 10;

inline constexpr int kSuggestedPairCount = 5;

struct KeyPair {
    int down = 0;
    int up = 0;
};

struct SliderKeyPair {
    int down = 0;
    int up = 0;
    std::string displayName;
};

struct KeybindRow {
    std::string uniformName;
    std::string displayName;
    int down = 0;
    int up = 0;
};

int NormalizeBindKey(int key);

// W A S D, Escape, Space, Tab, Enter, Backspace, Delete, Shift, Ctrl, Alt, Super,
// F1–F7, F11, and F12. F8–F10 stay free. Letters match either case.
bool IsReservedBindKey(int key);
bool IsCameraReservedKey(int key);

// "Q", "Space", "F2", "Shift". Unknown codes are "Key" plus the number.
std::string KeyToken(int key);
std::optional<int> KeyFromToken(const std::string& token);

// "W is reserved for the camera". Anything else reserved: "Space is reserved".
std::string ReservedKeyMessage(int key);
std::string AlreadyBoundMessage(int key, const std::string& otherDisplayName);

class SliderKeybindTable;

// Q/E, R/F, T/G, Y/H, U/J. The first pair whose keys are free on this node.
// A pair is skipped when either key is reserved or already used on the node.
// Empty when all five are taken.
std::optional<KeyPair> NextSuggestedPair(const SliderKeybindTable& table, int nodeId);

// Bindings for every node the table holds. Clash checks look at one node id only.
class SliderKeybindTable {
public:
    std::optional<SliderKeyPair> Find(int nodeId, const std::string& uniformName) const;

    // Replaces this slider's pair. Frees its previous keys first, so they are not a self-clash.
    // Rejects a reserved key, the same key twice, an empty name, or a key owned by another
    // uniform of the same node. A key used on a different node is allowed.
    bool Assign(int nodeId, const std::string& uniformName, int down, int up, const std::string& displayName);

    void SetDisplayName(int nodeId, const std::string& uniformName, const std::string& displayName);

    // Display name of the other uniform on this node that uses `key`. Empty if it is free.
    // `exceptUniform` is ignored, so a slider does not clash with itself.
    std::string OwnerDisplayName(int nodeId, int key, const std::string& exceptUniform) const;

    void Retain(int nodeId, const std::vector<std::string>& namesStillPresent);
    std::vector<KeybindRow> Rows(int nodeId) const;

private:
    struct Key {
        int nodeId = 0;
        std::string uniformName;
        bool operator<(const Key& other) const;
    };
    // std::map keeps uniform names in a stable order for the scene file.
    std::map<Key, SliderKeyPair> m_binds;
};

enum class BindPhase {
    Idle,
    ListeningDown,
    ListeningUp
};

struct BindOffer {
    bool consumed = false;
    bool committed = false;
    bool cancelled = false;
    std::string status;
};

// One slider at a time. Idle → ListeningDown → ListeningUp → bound.
// A reserved key, a same-node clash, or the same key twice is refused and the session
// stays on the current step. Escape cancels back to Idle and does not commit.
class BindSession {
public:
    BindPhase Phase() const { return m_phase; }
    bool Listening() const { return m_phase != BindPhase::Idle; }
    int NodeId() const { return m_nodeId; }
    const std::string& UniformName() const { return m_uniformName; }
    const std::string& DisplayName() const { return m_displayName; }
    int PendingDown() const { return m_pendingDown; }

    std::string Begin(int nodeId, const std::string& uniformName, const std::string& displayName);
    std::string Cancel();
    BindOffer OnKeyPress(int key, SliderKeybindTable& table);

    // Binds the next free suggested pair immediately, or reports that the five are in use.
    // Does not cancel an in-progress listen when no pair is free.
    std::string UseNextPair(int nodeId, const std::string& uniformName, const std::string& displayName, SliderKeybindTable& table);

private:
    BindPhase m_phase = BindPhase::Idle;
    int m_nodeId = 0;
    std::string m_uniformName;
    std::string m_displayName;
    int m_pendingDown = 0;
};

// direction > 0 moves up, < 0 moves down, 0 does nothing.
// Locked or text input leaves the value and, for ints, the accumulator.
struct FloatRamp {
    float value = 0.0f;
    bool changed = false;
};

struct IntRamp {
    int value = 0;
    float accumulated = 0.0f;
    bool changed = false;
};

struct ComponentRamp {
    bool changed = false;
};

// Rate is (max-min) / kRampFullRangeSeconds per second.
// Shift divides that rate by kRampShiftDivisor. Ctrl multiplies it by kRampCtrlMultiplier.
// When the modifier is Ctrl, Shift is not also applied (Ctrl wins, same as the wheel).
FloatRamp RampFloat(float value, float minValue, float maxValue, NudgeModifier modifier, int direction, float deltaTime,
    bool locked, bool textInput);

// Whole steps. One step of 1 is due every kRampFullRangeSeconds / (max-min) seconds.
// Ctrl applies kIntRampCtrlStep units per step at that same interval.
// Shift waits kRampShiftDivisor times longer and still steps by 1.
// Ctrl wins over Shift. Leftover time stays in `accumulated`. Hitting the end drops the leftover.
IntRamp RampInt(int value, int minValue, int maxValue, NudgeModifier modifier, int direction, float deltaTime,
    float accumulated, bool locked, bool textInput);

// componentIndex < 0 ramps every component. Otherwise that index, when it is in range.
ComponentRamp RampFloatComponents(float* values, int count, int componentIndex, float minValue, float maxValue,
    NudgeModifier modifier, int direction, float deltaTime, bool locked, bool textInput);

// No wheel memory yet: the first component. A remembered -1 is every component (colour editor).
inline int RampComponentToUse(bool wheelTouched, int rememberedComponent) {
    if (!wheelTouched)
        return 0;
    return rememberedComponent;
}

// A press, not a hold. Down sets false. Up sets true. Both on one frame ends on true.
enum class BoolKeyPress {
    None,
    Down,
    Up,
    Both
};

bool ApplyBoolPress(bool value, BoolKeyPress press);

std::string FormatRampNumber(float value);
std::string FormatMovedStatus(const std::string& displayName, const std::string& valueText, int key);
std::string FormatListenDownStatus(const std::string& displayName);
std::string FormatListenUpStatus(const std::string& displayName, int downKey);
std::string FormatBoundStatus(const std::string& displayName, int downKey, int upKey);
std::string FormatCancelStatus();
std::string FormatSameKeyStatus();
std::string FormatNoSuggestedPairStatus();

// { "uniformName": { "down": "Q", "up": "E" } }. Empty object when this node has no binds.
nlohmann::json KeybindsToJson(const SliderKeybindTable& table, int nodeId);

// Ignores a non-object, a bad entry, a reserved key, the same key twice, an unknown token,
// a name that is not in `knownUniforms`, and a key already taken on this node.
// Does not throw.
void LoadKeybindsFromJson(SliderKeybindTable& table, int nodeId, const nlohmann::json& keybinds,
    const std::vector<std::string>& knownUniforms);

// Missing "keybinds" leaves the table unchanged. A present but unusable value is ignored.
void LoadKeybindsFromEffectJson(SliderKeybindTable& table, int nodeId, const nlohmann::json& effect,
    const std::vector<std::string>& knownUniforms);
