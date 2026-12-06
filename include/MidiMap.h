#pragma once

// Perform-panel MIDI mapping and learn. No RtMidi, ALSA, GLFW, OpenGL, or ImGui.
//
// Channel numbers here, in the badge, and in the scene file are 1–16.
// A MIDI status nibble is 0–15; ParseMidiBytes adds 1.
//
// CC value v (0–127) maps as min + (v / 127) * (max - min), then clamps.
// An integer is rounded with std::round (half away from zero) and then clamped.
// A missing or inverted range uses the slider defaults: float 0–1, int 0–100.
// A bool is off for 0–63 and on for 64–127.
//
// One slider listens at a time. The next CC or note-on commits. Escape or Cancel
// returns to idle and does not change the table. Listening on another slider
// drops the previous listen first. A CC or note already used on this node moves
// to the new slider. The same message on a different node is allowed.
//
// A note-on / note-off drives a checkbox (on / off). A number follows a CC only.

#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <vector>

inline constexpr int kMidiChannelMin = 1;
inline constexpr int kMidiChannelMax = 16;
inline constexpr int kMidiCcMin = 0;
inline constexpr int kMidiCcMax = 127;
// 0–63 off, 64–127 on.
inline constexpr int kMidiBoolOnThreshold = 64;

enum class MidiEventKind {
    Cc,
    NoteOn,
    NoteOff
};

struct MidiEvent {
    MidiEventKind kind = MidiEventKind::Cc;
    int channel = kMidiChannelMin; // 1–16
    int number = 0;                // CC or note, 0–127
    int value = 0;                 // CC value or velocity, 0–127
};

// Ignores a short buffer, a non-status byte, and anything that is not CC, note-on,
// or note-off. Note-on with velocity 0 is note-off. Does not throw.
std::optional<MidiEvent> ParseMidiBytes(const unsigned char* data, int size);

// "1:16". Channel is already 1–16.
std::string FormatCcBadge(int channel, int cc);
// "1:N48".
std::string FormatNoteBadge(int channel, int note);
// "CC 16  ch 1  value 64", "Note 48  ch 1  value 100", or "Note off 48  ch 1  value 0".
std::string FormatLastMidiMessage(const MidiEvent& event);

// Inverted or non-finite ranges become 0..1 before the map.
float MapCcToFloat(int cc, float minValue, float maxValue);
// Inverted ranges become 0..100. Rounds, then clamps to the int range.
int MapCcToInt(int cc, int minValue, int maxValue);
bool MapCcToBool(int cc);

// Locked leaves the stored value unchanged and returns false.
// Unlocked writes the mapped value through SetTarget.
bool ApplyCcFloat(float& target, int cc, float minValue, float maxValue, bool locked);
bool ApplyCcInt(int& target, int cc, int minValue, int maxValue, bool locked);
// Locked, or a value that is already the mapped state, leaves it unchanged.
bool ApplyCcBool(bool& value, int cc, bool locked);
// Note-on sets the bool on. Note-off sets it off. Locked leaves it unchanged.
// Numbers are not applied here.
bool ApplyNoteBool(bool& value, bool noteOn, bool locked);

struct MidiBinding {
    std::string displayName;
    bool hasCc = false;
    int channel = kMidiChannelMin; // CC channel, 1–16
    int cc = 0;
    bool hasNote = false;
    int noteChannel = kMidiChannelMin;
    int note = 0;
};

struct MidiBindRow {
    std::string uniformName;
    std::string displayName;
    bool hasCc = false;
    int channel = kMidiChannelMin;
    int cc = 0;
    bool hasNote = false;
    int noteChannel = kMidiChannelMin;
    int note = 0;
};

// Bindings for every node. Clash checks look at one node id only.
class MidiBindingTable {
public:
    std::optional<MidiBinding> Find(int nodeId, const std::string& uniformName) const;

    // Replaces this slider's CC. A matching CC on another uniform of this node moves here.
    // Keeps a note already on this slider. Rejects an empty name or a number out of range.
    bool AssignCc(int nodeId, const std::string& uniformName, int channel, int cc, const std::string& displayName);

    // Same for a note. Keeps a CC already on this slider.
    bool AssignNote(int nodeId, const std::string& uniformName, int channel, int note, const std::string& displayName);

    void SetDisplayName(int nodeId, const std::string& uniformName, const std::string& displayName);

    // True when a binding was removed.
    bool Clear(int nodeId, const std::string& uniformName);

    void Retain(int nodeId, const std::vector<std::string>& namesStillPresent);
    std::vector<MidiBindRow> Rows(int nodeId) const;

private:
    struct Key {
        int nodeId = 0;
        std::string uniformName;
        bool operator<(const Key& other) const;
    };
    std::map<Key, MidiBinding> m_binds;
};

enum class MidiLearnPhase {
    Idle,
    Listening
};

struct MidiLearnOffer {
    bool committed = false;
    bool cancelled = false;
    std::string status;
};

// Idle → Listening → bound or cancelled.
// Begin on the slider that is already listening cancels and does not bind.
class MidiLearnSession {
public:
    MidiLearnPhase Phase() const { return m_phase; }
    bool Listening() const { return m_phase == MidiLearnPhase::Listening; }
    int NodeId() const { return m_nodeId; }
    const std::string& UniformName() const { return m_uniformName; }
    const std::string& DisplayName() const { return m_displayName; }

    std::string Begin(int nodeId, const std::string& uniformName, const std::string& displayName);
    std::string Cancel();

    // The next CC or note-on commits. Note-off does not. A bad channel or number
    // leaves the session listening and does not change the table.
    MidiLearnOffer OnEvent(const MidiEvent& event, MidiBindingTable& table);

private:
    MidiLearnPhase m_phase = MidiLearnPhase::Idle;
    int m_nodeId = 0;
    std::string m_uniformName;
    std::string m_displayName;
};

std::string FormatMidiListenStatus(const std::string& displayName);
std::string FormatMidiBoundCcStatus(const std::string& displayName, int channel, int cc);
std::string FormatMidiBoundNoteStatus(const std::string& displayName, int channel, int note);
std::string FormatMidiCancelStatus();
std::string FormatMidiClearedStatus(const std::string& displayName);
std::string FormatMidiNoneStatus(const std::string& displayName);

// { "uniform": { "channel": 1, "cc": 16 } }. A note adds "note".
// Empty object when this node has no bindings.
nlohmann::json MidiBindingsToJson(const MidiBindingTable& table, int nodeId);

// Ignores a non-object, a bad entry, an unknown uniform, and a channel or CC
// outside 1–16 / 0–127. Does not throw. A missing object leaves the table unchanged.
void LoadMidiBindingsFromJson(MidiBindingTable& table, int nodeId, const nlohmann::json& midiBindings,
    const std::vector<std::string>& knownUniforms);

// Missing "midiBindings" leaves the table unchanged. ShaderEffect starts from an
// empty table on load, so an older scene has no MIDI binds.
void LoadMidiBindingsFromEffectJson(MidiBindingTable& table, int nodeId, const nlohmann::json& effect,
    const std::vector<std::string>& knownUniforms);

// Top-level scene field "midiDevice". Missing, non-string, or empty reads as "".
// Does not throw. An empty name removes the field.
std::string ReadSceneMidiDevice(const nlohmann::json& scene);
void WriteSceneMidiDevice(nlohmann::json& scene, const std::string& name);
