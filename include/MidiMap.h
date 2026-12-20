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
//
// Pitch bend (status 0xE0, 14 bit, one channel per fader on Mackie-style mixers)
// is a second absolute source: 0..16383 maps as min + (v / 16383) * (max - min).
// It is keyed by channel only.
//
// A CC bind has an encoder. Absolute is the default and the only one an older
// bind file has. The three relative encoders read an endless knob as signed steps:
//   RelativeSignedBit      1..63 = +n, 65..127 = -(n - 64)   ("relative 2", M-Vave SMC)
//   RelativeTwosComplement 1..63 = +n, 64..127 = n - 128     (127 = -1)
//   RelativeOffset         n - 64                            (65 = +1, 63 = -1)
// A slider can also have button binds: up to four notes, one per action (set to max,
// set to min, reset to default, toggle lock). They fire on note-on with velocity
// above 0 and ignore note-off. Mackie fader touch notes 104..112 are not learned
// by a number slider's M, because a touch is not a button press.
//
// LED feedback goes to the output port that matches the input port. See MidiLedMirror.
//
// One step moves a float or colour by (max - min) / 100 * sensitivity, then clamps.
// Sensitivity is a global in perform.json. The step lands on the target, so Glide
// still eases the picture.

#include <nlohmann/json.hpp>

#include <array>
#include <functional>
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
// Pitch bend is 14 bit. The half point is the bool threshold.
inline constexpr int kMidiBendMax = 16383;
inline constexpr int kMidiBendHalf = 8192;

enum class MidiEventKind {
    Cc,
    NoteOn,
    NoteOff,
    PitchBend,
    // Aftertouch, program change, channel pressure. Shown in the MIDI window only.
    Other
};

struct MidiEvent {
    MidiEventKind kind = MidiEventKind::Cc;
    int channel = kMidiChannelMin; // 1–16
    int number = 0;                // CC or note, 0–127. Other: first data byte. PitchBend: 0
    int value = 0;                 // CC value or velocity, 0–127. PitchBend: 0–16383
    // The bytes as they arrived, for the MIDI window. Empty for an event built by hand.
    std::array<unsigned char, 3> raw{};
    int rawSize = 0;
};

// Ignores a short buffer, a non-status byte, and system messages. Reads CC, note-on,
// note-off and pitch bend, and reports aftertouch, program change and channel
// pressure as Other so they can be seen. Note-on with velocity 0 is note-off.
// Does not throw.
std::optional<MidiEvent> ParseMidiBytes(const unsigned char* data, int size);

// "ALSA:Port Name 24:0" -> "ALSA:Port Name". RtMidi appends the client and port
// number, which can change when a device is unplugged and plugged back in.
std::string StripMidiPortAddress(const std::string& portName);

// Mackie fader touch notes. A number slider's learn skips them.
inline constexpr int kMidiTouchNoteMin = 104;
inline constexpr int kMidiTouchNoteMax = 112;
bool IsMidiTouchNote(int note);

enum class MidiButtonAction {
    SetMax,
    SetMin,
    Reset,
    ToggleLock
};
inline constexpr int kMidiButtonActionCount = 4;
const char* MidiButtonActionName(MidiButtonAction action);      // "Set to max"
const char* MidiButtonActionJsonName(MidiButtonAction action);  // "max"
const char* MidiButtonActionMark(MidiButtonAction action);      // "max", "min", "rst", "lock" for badges
// A button fires on note-on with velocity above 0 only.
bool MidiButtonFires(const MidiEvent& event);

enum class MidiEncoder {
    Absolute,
    RelativeSignedBit,
    RelativeTwosComplement,
    RelativeOffset
};

bool MidiEncoderIsRelative(MidiEncoder encoder);
// Signed step count for one CC value. 0 for Absolute or a value that means no move.
int DecodeRelativeSteps(MidiEncoder encoder, int value);
// A first CC value that looks like an endless knob: 1..8 or 65..72 is signed bit,
// 121..127 is two's complement. Anything else is Absolute.
MidiEncoder GuessEncoderFromValue(int value);
const char* MidiEncoderName(MidiEncoder encoder);       // "Absolute", "Relative"...
const char* MidiEncoderJsonName(MidiEncoder encoder);   // "absolute", "relative"...
MidiEncoder MidiEncoderFromJsonName(const std::string& name); // unknown -> Absolute

// "1:16". Channel is already 1–16.
std::string FormatCcBadge(int channel, int cc);
// "1:N48".
std::string FormatNoteBadge(int channel, int note);
// "1:PB".
std::string FormatBendBadge(int channel);
// "CC 16  ch 1  value 64", "Note 48  ch 1  value 100", "Note off 48  ch 1  value 0",
// "PitchBend  ch 1  value 8192". Adds "  [B0 10 40]" when the raw bytes are known.
std::string FormatLastMidiMessage(const MidiEvent& event);

// Inverted or non-finite ranges become 0..1 before the map.
float MapCcToFloat(int cc, float minValue, float maxValue);
// Inverted ranges become 0..100. Rounds, then clamps to the int range.
int MapCcToInt(int cc, int minValue, int maxValue);
bool MapCcToBool(int cc);

// Same maps for a normalised position 0..1 (clamped), and for 14-bit pitch bend.
float MapNormToFloat(float t, float minValue, float maxValue);
int MapNormToInt(float t, int minValue, int maxValue);
float CcToNorm(int cc);
float BendToNorm(int bend);
bool MapBendToBool(int bend);

// Relative moves. A float or colour moves (max - min) / 100 * sensitivity per step.
// An int moves round(that) per step, and at least one. Sensitivity outside 0.1..10
// is clamped. Inverted or non-finite ranges use the slider defaults.
float MidiRelativeDelta(int steps, float minValue, float maxValue, float sensitivity);
int MidiRelativeIntDelta(int steps, int minValue, int maxValue, float sensitivity);
// Locked, or no step, leaves the target unchanged and returns false. Clamps to the range.
bool ApplyRelativeFloat(float& target, int steps, float minValue, float maxValue, float sensitivity, bool locked);
bool ApplyRelativeInt(int& target, int steps, int minValue, int maxValue, float sensitivity, bool locked);

// Locked leaves the stored value unchanged and returns false.
// Unlocked writes the mapped value through SetTarget.
bool ApplyCcFloat(float& target, int cc, float minValue, float maxValue, bool locked);
bool ApplyCcInt(int& target, int cc, int minValue, int maxValue, bool locked);
// Locked, or a value that is already the mapped state, leaves it unchanged.
bool ApplyCcBool(bool& value, int cc, bool locked);
// Note-on sets the bool on. Note-off sets it off. Locked leaves it unchanged.
// Numbers are not applied here.
bool ApplyNoteBool(bool& value, bool noteOn, bool locked);

struct MidiButtonBind {
    bool has = false;
    int channel = kMidiChannelMin;
    int note = 0;
    // Set by the strip auto-bind. Cleared with the slider's value bind.
    bool autoBound = false;
};

struct MidiBinding {
    std::string displayName;
    bool hasCc = false;
    int channel = kMidiChannelMin; // CC channel, 1–16
    int cc = 0;
    bool hasNote = false;
    int noteChannel = kMidiChannelMin;
    int note = 0;
    bool hasBend = false;
    int bendChannel = kMidiChannelMin;
    // Applies to the CC only.
    MidiEncoder encoder = MidiEncoder::Absolute;
    std::array<MidiButtonBind, kMidiButtonActionCount> buttons{};
    // A colour dial bind (brightness) made by the strip auto-bind. Dropped when the strip is rebound.
    bool autoDial = false;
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
    bool hasBend = false;
    int bendChannel = kMidiChannelMin;
    MidiEncoder encoder = MidiEncoder::Absolute;
    std::array<MidiButtonBind, kMidiButtonActionCount> buttons{};
    bool autoDial = false; // a colour dial bind made by the strip auto-bind
};

// The action a note-on triggers on this binding, if any. Nothing for note-off, velocity 0, or another note.
std::optional<MidiButtonAction> MidiButtonFor(const MidiBinding& binding, const MidiEvent& event);

// MCU-style channel strip n (0..7). A fader is pitch bend on channel n + 1 and a knob
// is CC 16 + n. Nothing for a bind that is neither.
std::optional<int> MidiStripFromBinding(const MidiBinding& binding);
// The strip's button notes on channel 1: rec arm n, solo 8 + n, mute 16 + n, select 24 + n.
// They map to Reset, Set to min, Set to max and Toggle lock.
int MidiStripButtonNote(MidiButtonAction action, int strip);

// A colour control has three dials. Hue is the control's own bind (its name). Brightness and
// saturation are separate binds kept under "<name>#bright" and "<name>#sat", so one colour can
// have a knob on hue and a fader on brightness. '#' cannot be in a GLSL name.
enum class MidiColourDial { Hue, Brightness, Saturation };
std::string MidiColourDialUniform(const std::string& uniformName, MidiColourDial dial);
// True when `uniform` is a dial's bind name. `base` and `dial` are filled either way (Hue for a plain name).
bool MidiSplitColourDialUniform(const std::string& uniform, std::string& base, MidiColourDial& dial);
const char* MidiColourDialName(MidiColourDial dial); // "hue", "brightness", "saturation"

struct MidiStripButtons {
    int strip = -1;       // -1: this bind is not on a strip
    bool fader = false;   // pitch bend, else a knob
    // Colour controls: knob is hue and fader is brightness. Harmony next and previous take the Set to
    // max and Set to min slots (palettes only).
    bool colour = false;
    bool palette = false;
    bool hueOnFader = false;     // the knob's CC was in use, so the fader stays as hue
    bool brightBound = false;
    bool brightSkipped = false;
    bool bound[kMidiButtonActionCount] = {};
    bool skipped[kMidiButtonActionCount] = {};  // the note is in use somewhere else
    bool kept[kMidiButtonActionCount] = {};     // this slider already had its own button for the action
};
// "Strip 5: fader bound; M=max S=min R=reset Sel=lock" and "; skipped M (note in use)".
std::string FormatMidiStripStatus(const MidiStripButtons& result);
// "Strip 8: colour bound; knob=hue fader=bright M/S=harmony R=reset Sel=lock".
std::string FormatMidiColourStripStatus(const MidiStripButtons& result);

// Bindings for every node. Clash checks look at one node id only.
class MidiBindingTable {
public:
    std::optional<MidiBinding> Find(int nodeId, const std::string& uniformName) const;

    // Replaces this slider's CC. A matching CC on another uniform of this node moves here.
    // Keeps a note already on this slider. Drops a pitch bend on this slider (one
    // number source at a time). Rejects an empty name or a number out of range.
    // Sets the encoder, Absolute by default.
    bool AssignCc(int nodeId, const std::string& uniformName, int channel, int cc, const std::string& displayName,
        MidiEncoder encoder = MidiEncoder::Absolute);

    // Same for a pitch bend channel. Drops a CC on this slider.
    bool AssignPitchBend(int nodeId, const std::string& uniformName, int channel, const std::string& displayName);

    // One note per action. The same note on this node moves here from any other slider,
    // action or note bind. Rejects an empty name or a number out of range.
    bool AssignButton(int nodeId, const std::string& uniformName, MidiButtonAction action, int channel, int note,
        const std::string& displayName);
    // Marks a bound button as made by the strip auto-bind (or not).
    void SetButtonAuto(int nodeId, const std::string& uniformName, MidiButtonAction action, bool autoBound);
    // Drops the buttons the strip auto-bind made on this slider, and no others.
    void ClearAutoButtons(int nodeId, const std::string& uniformName);
    // True when another slider, action or note bind on this node uses this note.
    // `exceptUniform` is skipped when it is not empty.
    bool NoteInUse(int nodeId, int channel, int note, const std::string& exceptUniform) const;
    // After a value bind on a strip, binds that strip's four buttons to this slider. A button
    // already set on this slider stays, and a note in use anywhere else (here, or
    // `usedElsewhere`, for app binds) is skipped, never taken. This slider's earlier auto
    // buttons are dropped first. A bind that is not on a strip just drops them.
    // `allowedMask` has bit n set for button action n (max 0, min 1, reset 2, lock 3). A colour that is not a
    // palette has no harmony to step, so it passes 0xC.
    MidiStripButtons AutoBindStrip(int nodeId, const std::string& uniformName, const std::string& displayName,
        const std::function<bool(int channel, int note)>& usedElsewhere, unsigned allowedMask = 0xF);
    // The colour version: the knob is hue, the fader is brightness. A colour learned from a strip's fader
    // moves hue to that strip's knob (CC 16 + strip) when that CC is free, and the fader becomes brightness.
    // Then the buttons as above. Nothing in use anywhere else is taken, the bind for brightness included.
    // `ccUsedElsewhere` is the same idea for app binds on a CC. A brightness or saturation bind the user made
    // by hand is kept.
    MidiStripButtons AutoBindColourStrip(int nodeId, const std::string& uniformName, const std::string& displayName, bool palette,
        const std::function<bool(int channel, int note)>& noteUsedElsewhere,
        const std::function<bool(int channel, int cc)>& ccUsedElsewhere);
    // True when another uniform on this node uses this CC, or pitch bend channel.
    bool CcInUse(int nodeId, int channel, int cc, const std::string& exceptUniform) const;
    bool BendInUse(int nodeId, int channel, const std::string& exceptUniform) const;
    // Marks a bind as a strip auto-bind dial bind (or not).
    void SetDialAuto(int nodeId, const std::string& uniformName, bool autoDial);
    // Drops this colour's automatic brightness bind (not one made by hand).
    void ClearAutoDials(int nodeId, const std::string& uniformName);
    // Drops the colour's brightness and saturation binds and returns true when any existed.
    bool ClearColourDials(int nodeId, const std::string& uniformName);
    // True when that button was bound.
    bool ClearButton(int nodeId, const std::string& uniformName, MidiButtonAction action);

    // False when this slider has no binding.
    bool SetEncoder(int nodeId, const std::string& uniformName, MidiEncoder encoder);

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
    MidiEncoder encoder = MidiEncoder::Absolute;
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

    // boolSlider false (a number slider) skips fader touch notes 104..112 while listening,
    // and takes any other note. A button learn takes any note-on.
    std::string Begin(int nodeId, const std::string& uniformName, const std::string& displayName, bool boolSlider = true);
    // Learns one button action for this slider. Only a note-on commits.
    std::string BeginButton(int nodeId, const std::string& uniformName, const std::string& displayName, MidiButtonAction action);
    bool ListeningForButton() const { return Listening() && m_buttonLearn; }
    std::string Cancel();

    // The next CC, pitch bend or accepted note-on commits. Note-off does not. A bad
    // channel or number leaves the session listening and does not change the table.
    // A CC is bound with GuessEncoderFromValue(value).
    MidiLearnOffer OnEvent(const MidiEvent& event, MidiBindingTable& table);

    // After a CC bind that guessed a relative encoder, the next few messages from
    // that control are watched. A value in 9..56 or 73..120 is a sweep, so the bind
    // becomes Absolute. A 125..127 while signed bit makes it two's complement.
    // Returns a status line when the encoder changed, otherwise empty.
    bool Verifying() const { return m_verifying; }
    int VerifyNodeId() const { return m_verifyNode; }
    std::string Observe(const MidiEvent& event, MidiBindingTable& table);
    void StopVerifying() { m_verifying = false; }

private:
    bool m_boolSlider = true;
    bool m_buttonLearn = false;
    MidiButtonAction m_buttonAction = MidiButtonAction::SetMax;
    bool m_verifying = false;
    int m_verifyNode = 0;
    std::string m_verifyUniform;
    std::string m_verifyDisplay;
    int m_verifyChannel = 0;
    int m_verifyCc = 0;
    int m_verifyCount = 0;
    MidiLearnPhase m_phase = MidiLearnPhase::Idle;
    int m_nodeId = 0;
    std::string m_uniformName;
    std::string m_displayName;
};

std::string FormatMidiListenStatus(const std::string& displayName);
std::string FormatMidiBoundCcStatus(const std::string& displayName, int channel, int cc);
std::string FormatMidiBoundNoteStatus(const std::string& displayName, int channel, int note);
std::string FormatMidiBoundButtonStatus(const std::string& displayName, MidiButtonAction action, int channel, int note);
std::string FormatMidiBoundBendStatus(const std::string& displayName, int channel);
// "Glow bound to MIDI 1:19 (relative)". Absolute adds nothing.
std::string FormatMidiBoundCcStatus(const std::string& displayName, int channel, int cc, MidiEncoder encoder);
std::string FormatMidiEncoderStatus(const std::string& displayName, MidiEncoder encoder);
std::string FormatMidiCancelStatus();
std::string FormatMidiClearedStatus(const std::string& displayName);
std::string FormatMidiNoneStatus(const std::string& displayName);

// { "uniform": { "channel": 1, "cc": 16 } }. A note adds "note". A pitch bend is
// "pitchBend": 1 (a channel, no "channel" needed). A relative CC adds "encoder":
// "relative" | "relativeTwos" | "relativeOffset". Absolute writes no key, so a file
// from before encoders loads as Absolute.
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

// ---- LED feedback ---------------------------------------------------------
//
// A lit LED is a note-on at velocity 127 and a dark one is velocity 0 on the same
// channel and note as the bind. The LED under a strip's knob is driven by one of the
// candidates below, picked in View > MIDI. The mirror
// remembers what it last sent, so each frame's wanted state only sends the changes.

struct MidiLedKey {
    bool cc = false;        // false: a note. true: a control change.
    bool pressure = false;  // channel pressure (MCU meter). number is the strip, value is the level 0..15.
    int channel = kMidiChannelMin;
    int number = 0;
    bool operator<(const MidiLedKey& other) const;
    bool operator==(const MidiLedKey& other) const;
};

struct MidiLedMessage {
    MidiLedKey key;
    int value = 0; // 0 is dark
};

inline constexpr int kMidiLedNoteLit = 127;

// Ways the LED under a strip's knob might be driven, tried by hand in View > MIDI. The
// message for strip n is on channel 1 with number base + n, except a channel pressure meter,
// whose one data byte is (n << 4) | level.
inline constexpr int kMidiLedCandidateCount = 14;
// The best guess for the SMC: a channel pressure meter at level 0x0C.
inline constexpr int kMidiLedCandidateDefault = 0;
// strip 0..7. Lit or dark. An out of range index or strip gives an empty message (value 0 note 0).
MidiLedMessage MidiLedCandidateMessage(int candidate, int strip, bool lit);
// "Channel pressure meter D0 0C" for strip 1. Empty for an out of range index.
std::string MidiLedCandidateLabel(int candidate, int strip);

class MidiLedMirror {
public:
    // Wanted value per LED. Returns only what differs from the last send, including a
    // dark message for an LED that was lit and is no longer wanted.
    std::vector<MidiLedMessage> Update(const std::map<MidiLedKey, int>& wanted);
    // Forget what was sent, so the next Update sends every wanted LED again (connect, new scene).
    void Forget();
    // Forget only the lit channel pressure meters, so they are sent again. A meter decays on its own.
    void ForgetMeters();
    // Forget one LED, so the next Update sends its wanted value again even when it did not change.
    // The controller may have changed the LED itself, e.g. turning a button's LED off on release.
    void ForgetKey(const MidiLedKey& key);
    // Dark messages for every LED last sent lit, and forgets everything.
    std::vector<MidiLedMessage> AllOff();

private:
    std::map<MidiLedKey, int> m_sent;
};

// Wire bytes for one LED message. Channel pressure is two bytes, the rest are three.
std::array<unsigned char, 3> MidiLedBytes(const MidiLedMessage& message);
int MidiLedByteCount(const MidiLedMessage& message);

// Note, channel 1-16, number and value for a button action bind, as saved.
nlohmann::json MidiButtonBindToJson(int channel, int note);
