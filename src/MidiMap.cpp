#include "MidiMap.h"

#include "SliderGlide.h"
#include "SliderKeybinds.h"

#include <cmath>
#include <exception>
#include <map>

namespace {

int ClampCc(int cc) {
    if (cc < kMidiCcMin)
        return kMidiCcMin;
    if (cc > kMidiCcMax)
        return kMidiCcMax;
    return cc;
}

bool ChannelOk(int channel) {
    return channel >= kMidiChannelMin && channel <= kMidiChannelMax;
}

bool NumberOk(int number) {
    return number >= kMidiCcMin && number <= kMidiCcMax;
}

bool AnyButton(const MidiBinding& binding) {
    for (const MidiButtonBind& button : binding.buttons) {
        if (button.has)
            return true;
    }
    return false;
}

bool BindingEmpty(const MidiBinding& binding) {
    return !binding.hasCc && !binding.hasNote && !binding.hasBend && !AnyButton(binding);
}

bool ReadIntInRange(const nlohmann::json& object, const char* key, int low, int high, int& out) {
    if (!object.contains(key) || !object[key].is_number_integer())
        return false;
    const int value = object[key].get<int>();
    if (value < low || value > high)
        return false;
    out = value;
    return true;
}

} // namespace

std::optional<MidiEvent> ParseMidiBytes(const unsigned char* data, int size) {
    if (data == nullptr || size < 2)
        return std::nullopt;
    const unsigned char status = data[0];
    if ((status & 0x80u) == 0)
        return std::nullopt;
    const int high = status & 0xF0;
    // 0xF0 and up are system messages. RtMidi already drops sysex, clock and sense.
    if (high == 0xF0)
        return std::nullopt;
    // Program change and channel pressure carry one data byte. The rest carry two.
    const bool oneData = high == 0xC0 || high == 0xD0;
    if (size < (oneData ? 2 : 3))
        return std::nullopt;
    if (data[1] > 127 || (!oneData && data[2] > 127))
        return std::nullopt;
    MidiEvent event;
    // Wire channel 0–15 is shown and stored as 1–16.
    event.channel = static_cast<int>(status & 0x0F) + 1;
    event.number = static_cast<int>(data[1]);
    event.value = oneData ? 0 : static_cast<int>(data[2]);
    event.rawSize = oneData ? 2 : 3;
    event.raw[0] = data[0];
    event.raw[1] = data[1];
    event.raw[2] = oneData ? 0 : data[2];
    if (high == 0xB0) {
        event.kind = MidiEventKind::Cc;
    } else if (high == 0x90) {
        event.kind = event.value == 0 ? MidiEventKind::NoteOff : MidiEventKind::NoteOn;
    } else if (high == 0x80) {
        event.kind = MidiEventKind::NoteOff;
    } else if (high == 0xE0) {
        // LSB first, then MSB. Centre is 8192.
        event.kind = MidiEventKind::PitchBend;
        event.number = 0;
        event.value = (static_cast<int>(data[2]) << 7) | static_cast<int>(data[1]);
    } else {
        event.kind = MidiEventKind::Other;
    }
    return event;
}

std::string StripMidiPortAddress(const std::string& portName) {
    // Trailing " <digits>:<digits>".
    const size_t space = portName.find_last_of(' ');
    if (space == std::string::npos || space + 1 >= portName.size())
        return portName;
    const std::string tail = portName.substr(space + 1);
    const size_t colon = tail.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= tail.size())
        return portName;
    for (size_t index = 0; index < tail.size(); ++index) {
        if (index != colon && (tail[index] < '0' || tail[index] > '9'))
            return portName;
    }
    return portName.substr(0, space);
}

bool IsMidiTouchNote(int note) {
    return note >= kMidiTouchNoteMin && note <= kMidiTouchNoteMax;
}

const char* MidiButtonActionName(MidiButtonAction action) {
    switch (action) {
    case MidiButtonAction::SetMax: return "Set to max";
    case MidiButtonAction::SetMin: return "Set to min";
    case MidiButtonAction::Reset: return "Reset to default";
    case MidiButtonAction::ToggleLock: return "Toggle lock";
    }
    return "";
}

const char* MidiButtonActionJsonName(MidiButtonAction action) {
    switch (action) {
    case MidiButtonAction::SetMax: return "max";
    case MidiButtonAction::SetMin: return "min";
    case MidiButtonAction::Reset: return "reset";
    case MidiButtonAction::ToggleLock: return "lock";
    }
    return "";
}

const char* MidiButtonActionMark(MidiButtonAction action) {
    switch (action) {
    case MidiButtonAction::SetMax: return "max";
    case MidiButtonAction::SetMin: return "min";
    case MidiButtonAction::Reset: return "rst";
    case MidiButtonAction::ToggleLock: return "lock";
    }
    return "";
}

std::optional<int> MidiStripFromBinding(const MidiBinding& binding) {
    if (binding.hasBend && binding.bendChannel >= 1 && binding.bendChannel <= 8)
        return binding.bendChannel - 1;
    if (binding.hasCc && binding.cc >= 16 && binding.cc <= 23)
        return binding.cc - 16;
    return std::nullopt;
}

int MidiStripButtonNote(MidiButtonAction action, int strip) {
    switch (action) {
    case MidiButtonAction::Reset: return strip;           // rec arm
    case MidiButtonAction::SetMin: return 8 + strip;      // solo
    case MidiButtonAction::SetMax: return 16 + strip;     // mute
    case MidiButtonAction::ToggleLock: return 24 + strip; // select
    }
    return 0;
}

std::string MidiColourDialUniform(const std::string& uniformName, MidiColourDial dial) {
    switch (dial) {
    case MidiColourDial::Brightness: return uniformName + "#bright";
    case MidiColourDial::Saturation: return uniformName + "#sat";
    case MidiColourDial::Hue: break;
    }
    return uniformName;
}

bool MidiSplitColourDialUniform(const std::string& uniform, std::string& base, MidiColourDial& dial) {
    const size_t hash = uniform.find('#');
    if (hash == std::string::npos) {
        base = uniform;
        dial = MidiColourDial::Hue;
        return false;
    }
    base = uniform.substr(0, hash);
    const std::string tail = uniform.substr(hash + 1);
    if (tail == "bright") {
        dial = MidiColourDial::Brightness;
        return true;
    }
    if (tail == "sat") {
        dial = MidiColourDial::Saturation;
        return true;
    }
    base = uniform;
    dial = MidiColourDial::Hue;
    return false;
}

const char* MidiColourDialName(MidiColourDial dial) {
    switch (dial) {
    case MidiColourDial::Hue: return "hue";
    case MidiColourDial::Brightness: return "brightness";
    case MidiColourDial::Saturation: return "saturation";
    }
    return "hue";
}

std::string FormatMidiColourStripStatus(const MidiStripButtons& result) {
    if (result.strip < 0)
        return {};
    std::string text = "Strip " + std::to_string(result.strip + 1) + ": colour bound; ";
    text += result.hueOnFader ? "fader=hue" : "knob=hue";
    if (result.brightBound)
        text += " fader=bright";
    const auto has = [&](MidiButtonAction action) {
        const size_t index = static_cast<size_t>(action);
        return result.bound[index] || result.kept[index];
    };
    const auto skipped = [&](MidiButtonAction action) { return result.skipped[static_cast<size_t>(action)]; };
    std::string skips;
    const auto addSkip = [&skips](const char* what) {
        skips += skips.empty() ? "" : " ";
        skips += what;
    };
    if (result.brightSkipped && !result.hueOnFader)
        addSkip("fader");
    if (result.palette) {
        if (has(MidiButtonAction::SetMax) && has(MidiButtonAction::SetMin))
            text += " M/S=harmony";
        else if (has(MidiButtonAction::SetMax))
            text += " M=harmony+";
        else if (has(MidiButtonAction::SetMin))
            text += " S=harmony-";
        if (skipped(MidiButtonAction::SetMax))
            addSkip("M");
        if (skipped(MidiButtonAction::SetMin))
            addSkip("S");
    }
    if (has(MidiButtonAction::Reset))
        text += " R=reset";
    else if (skipped(MidiButtonAction::Reset))
        addSkip("R");
    if (has(MidiButtonAction::ToggleLock))
        text += " Sel=lock";
    else if (skipped(MidiButtonAction::ToggleLock))
        addSkip("Sel");
    if (!skips.empty())
        text += "; skipped " + skips + " (in use)";
    return text;
}

std::string FormatMidiStripStatus(const MidiStripButtons& result) {
    if (result.strip < 0)
        return {};
    // Button names as printed on the strip: M mute, S solo, R rec arm, Sel the square.
    struct Row { MidiButtonAction action; const char* mark; const char* what; };
    const Row rows[] = {{MidiButtonAction::SetMax, "M", "max"}, {MidiButtonAction::SetMin, "S", "min"},
        {MidiButtonAction::Reset, "R", "reset"}, {MidiButtonAction::ToggleLock, "Sel", "lock"}};
    std::string done;
    std::string skipped;
    for (const Row& row : rows) {
        const size_t index = static_cast<size_t>(row.action);
        if (result.bound[index] || result.kept[index]) {
            done += done.empty() ? "" : " ";
            done += std::string(row.mark) + "=" + row.what;
        } else if (result.skipped[index]) {
            skipped += skipped.empty() ? "" : " ";
            skipped += row.mark;
        }
    }
    std::string text = "Strip " + std::to_string(result.strip + 1) + ": " + (result.fader ? "fader" : "knob") + " bound";
    if (!done.empty())
        text += "; " + done;
    if (!skipped.empty())
        text += "; skipped " + skipped + " (note in use)";
    return text;
}

bool MidiButtonFires(const MidiEvent& event) {
    return event.kind == MidiEventKind::NoteOn && event.value > 0;
}

std::optional<MidiButtonAction> MidiButtonFor(const MidiBinding& binding, const MidiEvent& event) {
    if (!MidiButtonFires(event))
        return std::nullopt;
    for (int index = 0; index < kMidiButtonActionCount; ++index) {
        const MidiButtonBind& button = binding.buttons[static_cast<size_t>(index)];
        if (button.has && button.channel == event.channel && button.note == event.number)
            return static_cast<MidiButtonAction>(index);
    }
    return std::nullopt;
}

bool MidiEncoderIsRelative(MidiEncoder encoder) {
    return encoder != MidiEncoder::Absolute;
}

int DecodeRelativeSteps(MidiEncoder encoder, int value) {
    if (value < 0 || value > 127)
        return 0;
    switch (encoder) {
    case MidiEncoder::RelativeSignedBit:
        if (value == 0 || value == 64)
            return 0;
        return value < 64 ? value : -(value - 64);
    case MidiEncoder::RelativeTwosComplement:
        return value < 64 ? value : value - 128;
    case MidiEncoder::RelativeOffset:
        return value - 64;
    case MidiEncoder::Absolute:
        break;
    }
    return 0;
}

MidiEncoder GuessEncoderFromValue(int value) {
    if ((value >= 1 && value <= 8) || (value >= 65 && value <= 72))
        return MidiEncoder::RelativeSignedBit;
    if (value >= 121 && value <= 127)
        return MidiEncoder::RelativeTwosComplement;
    return MidiEncoder::Absolute;
}

const char* MidiEncoderName(MidiEncoder encoder) {
    switch (encoder) {
    case MidiEncoder::RelativeSignedBit: return "Relative";
    case MidiEncoder::RelativeTwosComplement: return "Relative (two's complement)";
    case MidiEncoder::RelativeOffset: return "Relative (offset 64)";
    case MidiEncoder::Absolute: break;
    }
    return "Absolute";
}

const char* MidiEncoderJsonName(MidiEncoder encoder) {
    switch (encoder) {
    case MidiEncoder::RelativeSignedBit: return "relative";
    case MidiEncoder::RelativeTwosComplement: return "relativeTwos";
    case MidiEncoder::RelativeOffset: return "relativeOffset";
    case MidiEncoder::Absolute: break;
    }
    return "absolute";
}

MidiEncoder MidiEncoderFromJsonName(const std::string& name) {
    if (name == "relative")
        return MidiEncoder::RelativeSignedBit;
    if (name == "relativeTwos")
        return MidiEncoder::RelativeTwosComplement;
    if (name == "relativeOffset")
        return MidiEncoder::RelativeOffset;
    return MidiEncoder::Absolute;
}

std::string FormatCcBadge(int channel, int cc) {
    return std::to_string(channel) + ":" + std::to_string(cc);
}

std::string FormatNoteBadge(int channel, int note) {
    return std::to_string(channel) + ":N" + std::to_string(note);
}

std::string FormatBendBadge(int channel) {
    return std::to_string(channel) + ":PB";
}

std::string FormatLastMidiMessage(const MidiEvent& event) {
    std::string text;
    if (event.kind == MidiEventKind::PitchBend) {
        text = "PitchBend  ch " + std::to_string(event.channel) + "  value " + std::to_string(event.value);
    } else if (event.kind == MidiEventKind::Other) {
        const int high = event.rawSize > 0 ? (event.raw[0] & 0xF0) : 0;
        const char* name = high == 0xA0 ? "Key pressure" : high == 0xC0 ? "Program change" : high == 0xD0 ? "Channel pressure" : "Other";
        text = std::string(name) + "  ch " + std::to_string(event.channel) + "  value " + std::to_string(high == 0xA0 ? event.value : event.number);
    } else {
        const char* kind = "CC ";
        if (event.kind == MidiEventKind::NoteOn)
            kind = "Note ";
        else if (event.kind == MidiEventKind::NoteOff)
            kind = "Note off ";
        text = std::string(kind) + std::to_string(event.number)
            + "  ch " + std::to_string(event.channel)
            + "  value " + std::to_string(event.value);
    }
    if (event.rawSize > 0) {
        static const char* digits = "0123456789ABCDEF";
        text += "  [";
        for (int index = 0; index < event.rawSize && index < 3; ++index) {
            if (index > 0)
                text += ' ';
            text += digits[(event.raw[static_cast<size_t>(index)] >> 4) & 0xF];
            text += digits[event.raw[static_cast<size_t>(index)] & 0xF];
        }
        text += ']';
    }
    return text;
}

float MapCcToFloat(int cc, float minValue, float maxValue) {
    return MapNormToFloat(static_cast<float>(ClampCc(cc)) / 127.0f, minValue, maxValue);
}

float MapNormToFloat(float t, float minValue, float maxValue) {
    float low = minValue;
    float high = maxValue;
    if (!std::isfinite(low) || !std::isfinite(high) || low > high) {
        low = 0.0f;
        high = 1.0f;
    }
    if (!(t >= 0.0f))
        t = 0.0f;
    if (t > 1.0f)
        t = 1.0f;
    const float mapped = low + t * (high - low);
    if (mapped < low)
        return low;
    if (mapped > high)
        return high;
    return mapped;
}

int MapCcToInt(int cc, int minValue, int maxValue) {
    return MapNormToInt(static_cast<float>(ClampCc(cc)) / 127.0f, minValue, maxValue);
}

int MapNormToInt(float t, int minValue, int maxValue) {
    int low = minValue;
    int high = maxValue;
    if (low > high) {
        low = 0;
        high = 100;
    }
    if (!(t >= 0.0f))
        t = 0.0f;
    if (t > 1.0f)
        t = 1.0f;
    const float mapped = static_cast<float>(low) + t * (static_cast<float>(high) - static_cast<float>(low));
    int rounded = static_cast<int>(std::round(mapped));
    if (rounded < low)
        rounded = low;
    if (rounded > high)
        rounded = high;
    return rounded;
}

bool MapCcToBool(int cc) {
    return ClampCc(cc) >= kMidiBoolOnThreshold;
}

float CcToNorm(int cc) {
    return static_cast<float>(ClampCc(cc)) / 127.0f;
}

float BendToNorm(int bend) {
    const int v = bend < 0 ? 0 : bend > kMidiBendMax ? kMidiBendMax : bend;
    return static_cast<float>(v) / static_cast<float>(kMidiBendMax);
}

bool MapBendToBool(int bend) {
    return bend >= kMidiBendHalf;
}

namespace {

float ClampSensitivity(float sensitivity) {
    if (!std::isfinite(sensitivity))
        return 1.0f;
    if (sensitivity < 0.1f)
        return 0.1f;
    if (sensitivity > 10.0f)
        return 10.0f;
    return sensitivity;
}

} // namespace

float MidiRelativeDelta(int steps, float minValue, float maxValue, float sensitivity) {
    float low = minValue;
    float high = maxValue;
    if (!std::isfinite(low) || !std::isfinite(high) || low > high) {
        low = 0.0f;
        high = 1.0f;
    }
    return static_cast<float>(steps) * ((high - low) / 100.0f) * ClampSensitivity(sensitivity);
}

int MidiRelativeIntDelta(int steps, int minValue, int maxValue, float sensitivity) {
    int low = minValue;
    int high = maxValue;
    if (low > high) {
        low = 0;
        high = 100;
    }
    if (steps == 0)
        return 0;
    const float perStep = (static_cast<float>(high) - static_cast<float>(low)) / 100.0f * ClampSensitivity(sensitivity);
    int each = static_cast<int>(std::lround(perStep));
    if (each < 1)
        each = 1;
    return steps * each;
}

bool ApplyRelativeFloat(float& target, int steps, float minValue, float maxValue, float sensitivity, bool locked) {
    if (steps == 0)
        return false;
    float low = minValue;
    float high = maxValue;
    if (!std::isfinite(low) || !std::isfinite(high) || low > high) {
        low = 0.0f;
        high = 1.0f;
    }
    float next = target + MidiRelativeDelta(steps, minValue, maxValue, sensitivity);
    if (next < low)
        next = low;
    if (next > high)
        next = high;
    return SetTarget(target, next, locked);
}

bool ApplyRelativeInt(int& target, int steps, int minValue, int maxValue, float sensitivity, bool locked) {
    if (steps == 0)
        return false;
    int low = minValue;
    int high = maxValue;
    if (low > high) {
        low = 0;
        high = 100;
    }
    long long next = static_cast<long long>(target) + MidiRelativeIntDelta(steps, minValue, maxValue, sensitivity);
    if (next < low)
        next = low;
    if (next > high)
        next = high;
    return SetTarget(target, static_cast<int>(next), locked);
}

bool ApplyCcFloat(float& target, int cc, float minValue, float maxValue, bool locked) {
    return SetTarget(target, MapCcToFloat(cc, minValue, maxValue), locked);
}

bool ApplyCcInt(int& target, int cc, int minValue, int maxValue, bool locked) {
    return SetTarget(target, MapCcToInt(cc, minValue, maxValue), locked);
}

bool ApplyCcBool(bool& value, int cc, bool locked) {
    if (locked)
        return false;
    const bool next = MapCcToBool(cc);
    if (next == value)
        return false;
    value = next;
    return true;
}

bool ApplyNoteBool(bool& value, bool noteOn, bool locked) {
    if (locked)
        return false;
    const bool next = ApplyBoolPress(value, noteOn ? BoolKeyPress::Up : BoolKeyPress::Down);
    if (next == value)
        return false;
    value = next;
    return true;
}

bool MidiBindingTable::Key::operator<(const Key& other) const {
    if (nodeId != other.nodeId)
        return nodeId < other.nodeId;
    return uniformName < other.uniformName;
}

std::optional<MidiBinding> MidiBindingTable::Find(int nodeId, const std::string& uniformName) const {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found == m_binds.end())
        return std::nullopt;
    return found->second;
}

bool MidiBindingTable::AssignButton(int nodeId, const std::string& uniformName, MidiButtonAction action, int channel, int note,
    const std::string& displayName) {
    if (uniformName.empty() || !ChannelOk(channel) || !NumberOk(note))
        return false;
    const size_t slot = static_cast<size_t>(action);
    for (auto it = m_binds.begin(); it != m_binds.end();) {
        if (it->first.nodeId != nodeId) {
            ++it;
            continue;
        }
        const bool sameSlider = it->first.uniformName == uniformName;
        for (size_t index = 0; index < it->second.buttons.size(); ++index) {
            MidiButtonBind& other = it->second.buttons[index];
            if (other.has && other.channel == channel && other.note == note && !(sameSlider && index == slot))
                other = MidiButtonBind{};
        }
        if (it->second.hasNote && it->second.noteChannel == channel && it->second.note == note)
            it->second.hasNote = false;
        if (BindingEmpty(it->second) && !sameSlider) {
            it = m_binds.erase(it);
            continue;
        }
        ++it;
    }
    MidiBinding& binding = m_binds[Key{nodeId, uniformName}];
    binding.buttons[slot].has = true;
    binding.buttons[slot].channel = channel;
    binding.buttons[slot].note = note;
    binding.buttons[slot].autoBound = false; // the strip auto-bind sets this after
    if (!displayName.empty())
        binding.displayName = displayName;
    return true;
}

bool MidiBindingTable::CcInUse(int nodeId, int channel, int cc, const std::string& exceptUniform) const {
    for (const auto& item : m_binds) {
        if (item.first.nodeId == nodeId && item.first.uniformName != exceptUniform && item.second.hasCc
            && item.second.channel == channel && item.second.cc == cc)
            return true;
    }
    return false;
}

bool MidiBindingTable::BendInUse(int nodeId, int channel, const std::string& exceptUniform) const {
    for (const auto& item : m_binds) {
        if (item.first.nodeId == nodeId && item.first.uniformName != exceptUniform && item.second.hasBend
            && item.second.bendChannel == channel)
            return true;
    }
    return false;
}

void MidiBindingTable::SetDialAuto(int nodeId, const std::string& uniformName, bool autoDial) {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found != m_binds.end())
        found->second.autoDial = autoDial;
}

void MidiBindingTable::ClearAutoDials(int nodeId, const std::string& uniformName) {
    const auto found = m_binds.find(Key{nodeId, MidiColourDialUniform(uniformName, MidiColourDial::Brightness)});
    if (found != m_binds.end() && found->second.autoDial)
        m_binds.erase(found);
}

bool MidiBindingTable::ClearColourDials(int nodeId, const std::string& uniformName) {
    bool any = m_binds.erase(Key{nodeId, MidiColourDialUniform(uniformName, MidiColourDial::Brightness)}) > 0;
    any = m_binds.erase(Key{nodeId, MidiColourDialUniform(uniformName, MidiColourDial::Saturation)}) > 0 || any;
    return any;
}

MidiStripButtons MidiBindingTable::AutoBindColourStrip(int nodeId, const std::string& uniformName, const std::string& displayName,
    bool palette, const std::function<bool(int channel, int note)>& noteUsedElsewhere,
    const std::function<bool(int channel, int cc)>& ccUsedElsewhere) {
    const std::string brightName = MidiColourDialUniform(uniformName, MidiColourDial::Brightness);
    // This colour's earlier automatic brightness bind goes first. One made by hand stays.
    ClearAutoDials(nodeId, uniformName);

    const std::optional<MidiBinding> main = Find(nodeId, uniformName);
    const std::optional<int> strip = main.has_value() ? MidiStripFromBinding(*main) : std::nullopt;
    bool hueOnFader = false;
    bool brightBound = false;
    bool brightSkipped = false;
    if (strip.has_value()) {
        if (main->hasBend) {
            // Learned from the fader: hue goes to the strip's knob when it is free.
            const int knobCc = 16 + *strip;
            const bool taken = CcInUse(nodeId, kMidiChannelMin, knobCc, uniformName)
                || (ccUsedElsewhere && ccUsedElsewhere(kMidiChannelMin, knobCc));
            if (taken)
                hueOnFader = true;
            else
                AssignCc(nodeId, uniformName, kMidiChannelMin, knobCc, displayName, MidiEncoder::RelativeSignedBit);
        }
        if (hueOnFader) {
            brightSkipped = true; // the fader is already the hue
        } else if (Find(nodeId, brightName).has_value()) {
            brightBound = true; // the user's own brightness bind stays
        } else {
            const int bendChannel = *strip + 1;
            if (BendInUse(nodeId, bendChannel, brightName)) {
                brightSkipped = true;
            } else if (AssignPitchBend(nodeId, brightName, bendChannel, displayName + " brightness")) {
                SetDialAuto(nodeId, brightName, true);
                brightBound = true;
            }
        }
    }
    MidiStripButtons result = AutoBindStrip(nodeId, uniformName, displayName, noteUsedElsewhere, palette ? 0xFu : 0xCu);
    result.colour = true;
    result.palette = palette;
    result.hueOnFader = hueOnFader;
    result.brightBound = brightBound;
    result.brightSkipped = brightSkipped;
    return result;
}

void MidiBindingTable::ClearAutoButtons(int nodeId, const std::string& uniformName) {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found == m_binds.end())
        return;
    for (MidiButtonBind& button : found->second.buttons) {
        if (button.has && button.autoBound)
            button = MidiButtonBind{};
    }
    if (BindingEmpty(found->second))
        m_binds.erase(found);
}

bool MidiBindingTable::NoteInUse(int nodeId, int channel, int note, const std::string& exceptUniform) const {
    for (const auto& item : m_binds) {
        if (item.first.nodeId != nodeId || (!exceptUniform.empty() && item.first.uniformName == exceptUniform))
            continue;
        if (item.second.hasNote && item.second.noteChannel == channel && item.second.note == note)
            return true;
        for (const MidiButtonBind& button : item.second.buttons) {
            if (button.has && button.channel == channel && button.note == note)
                return true;
        }
    }
    return false;
}

MidiStripButtons MidiBindingTable::AutoBindStrip(int nodeId, const std::string& uniformName, const std::string& displayName,
    const std::function<bool(int channel, int note)>& usedElsewhere, unsigned allowedMask) {
    MidiStripButtons result;
    ClearAutoButtons(nodeId, uniformName);
    const std::optional<MidiBinding> binding = Find(nodeId, uniformName);
    if (!binding.has_value())
        return result;
    const std::optional<int> strip = MidiStripFromBinding(*binding);
    if (!strip.has_value())
        return result;
    result.strip = *strip;
    result.fader = binding->hasBend;
    for (int index = 0; index < kMidiButtonActionCount; ++index) {
        const MidiButtonAction action = static_cast<MidiButtonAction>(index);
        if (binding->buttons[static_cast<size_t>(index)].has) {
            result.kept[index] = true;
            continue;
        }
        if (((allowedMask >> index) & 1u) == 0)
            continue;
        const int note = MidiStripButtonNote(action, *strip);
        // The slider's own other buttons count too, so one note never fires two actions.
        bool inUse = NoteInUse(nodeId, kMidiChannelMin, note, uniformName)
            || (usedElsewhere && usedElsewhere(kMidiChannelMin, note))
            || (binding->hasNote && binding->noteChannel == kMidiChannelMin && binding->note == note);
        for (const MidiButtonBind& other : binding->buttons) {
            if (other.has && other.channel == kMidiChannelMin && other.note == note)
                inUse = true;
        }
        if (inUse) {
            result.skipped[index] = true;
            continue;
        }
        if (AssignButton(nodeId, uniformName, action, kMidiChannelMin, note, displayName)) {
            m_binds[Key{nodeId, uniformName}].buttons[static_cast<size_t>(index)].autoBound = true;
            result.bound[index] = true;
        }
    }
    return result;
}

void MidiBindingTable::SetButtonAuto(int nodeId, const std::string& uniformName, MidiButtonAction action, bool autoBound) {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found != m_binds.end() && found->second.buttons[static_cast<size_t>(action)].has)
        found->second.buttons[static_cast<size_t>(action)].autoBound = autoBound;
}

bool MidiBindingTable::ClearButton(int nodeId, const std::string& uniformName, MidiButtonAction action) {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found == m_binds.end() || !found->second.buttons[static_cast<size_t>(action)].has)
        return false;
    found->second.buttons[static_cast<size_t>(action)] = MidiButtonBind{};
    if (BindingEmpty(found->second))
        m_binds.erase(found);
    return true;
}

bool MidiBindingTable::AssignCc(int nodeId, const std::string& uniformName, int channel, int cc, const std::string& displayName,
    MidiEncoder encoder) {
    if (uniformName.empty() || !ChannelOk(channel) || !NumberOk(cc))
        return false;
    for (auto it = m_binds.begin(); it != m_binds.end();) {
        const bool other = it->first.nodeId == nodeId && it->first.uniformName != uniformName;
        if (other && it->second.hasCc && it->second.channel == channel && it->second.cc == cc) {
            it->second.hasCc = false;
            if (BindingEmpty(it->second)) {
                it = m_binds.erase(it);
                continue;
            }
        }
        ++it;
    }
    MidiBinding& binding = m_binds[Key{nodeId, uniformName}];
    binding.hasCc = true;
    binding.hasBend = false;
    binding.autoDial = false; // a bind made by hand is not an automatic one
    binding.channel = channel;
    binding.cc = cc;
    binding.encoder = encoder;
    if (!displayName.empty())
        binding.displayName = displayName;
    return true;
}

bool MidiBindingTable::AssignPitchBend(int nodeId, const std::string& uniformName, int channel, const std::string& displayName) {
    if (uniformName.empty() || !ChannelOk(channel))
        return false;
    for (auto it = m_binds.begin(); it != m_binds.end();) {
        const bool other = it->first.nodeId == nodeId && it->first.uniformName != uniformName;
        if (other && it->second.hasBend && it->second.bendChannel == channel) {
            it->second.hasBend = false;
            if (BindingEmpty(it->second)) {
                it = m_binds.erase(it);
                continue;
            }
        }
        ++it;
    }
    MidiBinding& binding = m_binds[Key{nodeId, uniformName}];
    binding.hasBend = true;
    binding.hasCc = false;
    binding.autoDial = false;
    binding.bendChannel = channel;
    binding.encoder = MidiEncoder::Absolute;
    if (!displayName.empty())
        binding.displayName = displayName;
    return true;
}

bool MidiBindingTable::SetEncoder(int nodeId, const std::string& uniformName, MidiEncoder encoder) {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found == m_binds.end())
        return false;
    found->second.encoder = encoder;
    return true;
}

bool MidiBindingTable::AssignNote(int nodeId, const std::string& uniformName, int channel, int note, const std::string& displayName) {
    if (uniformName.empty() || !ChannelOk(channel) || !NumberOk(note))
        return false;
    for (auto it = m_binds.begin(); it != m_binds.end();) {
        const bool other = it->first.nodeId == nodeId && it->first.uniformName != uniformName;
        bool touched = false;
        if (it->first.nodeId == nodeId) {
            for (MidiButtonBind& button : it->second.buttons) {
                if (button.has && button.channel == channel && button.note == note) {
                    button.has = false;
                    touched = true;
                }
            }
        }
        if (other && it->second.hasNote && it->second.noteChannel == channel && it->second.note == note) {
            it->second.hasNote = false;
            touched = true;
        }
        if (touched && BindingEmpty(it->second) && it->first.uniformName != uniformName) {
            it = m_binds.erase(it);
            continue;
        }
        ++it;
    }
    MidiBinding& binding = m_binds[Key{nodeId, uniformName}];
    binding.hasNote = true;
    binding.noteChannel = channel;
    binding.note = note;
    if (!displayName.empty())
        binding.displayName = displayName;
    return true;
}

void MidiBindingTable::SetDisplayName(int nodeId, const std::string& uniformName, const std::string& displayName) {
    const auto found = m_binds.find(Key{nodeId, uniformName});
    if (found == m_binds.end())
        return;
    found->second.displayName = displayName;
}

bool MidiBindingTable::Clear(int nodeId, const std::string& uniformName) {
    return m_binds.erase(Key{nodeId, uniformName}) > 0;
}

void MidiBindingTable::Retain(int nodeId, const std::vector<std::string>& namesStillPresent) {
    std::map<std::string, bool> keep;
    for (const std::string& name : namesStillPresent)
        keep[name] = true;
    for (auto it = m_binds.begin(); it != m_binds.end();) {
        if (it->first.nodeId == nodeId && keep.find(it->first.uniformName) == keep.end())
            it = m_binds.erase(it);
        else
            ++it;
    }
}

std::vector<MidiBindRow> MidiBindingTable::Rows(int nodeId) const {
    std::vector<MidiBindRow> rows;
    for (const auto& item : m_binds) {
        if (item.first.nodeId != nodeId)
            continue;
        MidiBindRow row;
        row.uniformName = item.first.uniformName;
        row.displayName = item.second.displayName.empty() ? item.first.uniformName : item.second.displayName;
        row.hasCc = item.second.hasCc;
        row.channel = item.second.channel;
        row.cc = item.second.cc;
        row.hasNote = item.second.hasNote;
        row.noteChannel = item.second.noteChannel;
        row.note = item.second.note;
        row.hasBend = item.second.hasBend;
        row.bendChannel = item.second.bendChannel;
        row.encoder = item.second.encoder;
        row.buttons = item.second.buttons;
        row.autoDial = item.second.autoDial;
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string MidiLearnSession::BeginButton(int nodeId, const std::string& uniformName, const std::string& displayName,
    MidiButtonAction action) {
    if (uniformName.empty())
        return "MIDI learn needs a slider";
    if (m_phase == MidiLearnPhase::Listening && m_buttonLearn && m_buttonAction == action && m_nodeId == nodeId
        && m_uniformName == uniformName)
        return Cancel();
    m_verifying = false;
    m_phase = MidiLearnPhase::Listening;
    m_nodeId = nodeId;
    m_uniformName = uniformName;
    m_displayName = displayName;
    m_buttonLearn = true;
    m_buttonAction = action;
    return "Press a MIDI button for " + displayName + ": " + MidiButtonActionName(action) + ", or Esc to cancel";
}

std::string MidiLearnSession::Begin(int nodeId, const std::string& uniformName, const std::string& displayName, bool boolSlider) {
    if (uniformName.empty())
        return "MIDI learn needs a slider";
    if (m_phase == MidiLearnPhase::Listening && !m_buttonLearn && m_nodeId == nodeId && m_uniformName == uniformName)
        return Cancel();
    m_verifying = false;
    m_phase = MidiLearnPhase::Listening;
    m_nodeId = nodeId;
    m_uniformName = uniformName;
    m_displayName = displayName;
    m_boolSlider = boolSlider;
    m_buttonLearn = false;
    return FormatMidiListenStatus(displayName);
}

std::string MidiLearnSession::Cancel() {
    m_verifying = false;
    m_buttonLearn = false;
    m_phase = MidiLearnPhase::Idle;
    m_nodeId = 0;
    m_uniformName.clear();
    m_displayName.clear();
    return FormatMidiCancelStatus();
}

MidiLearnOffer MidiLearnSession::OnEvent(const MidiEvent& event, MidiBindingTable& table) {
    MidiLearnOffer offer;
    if (m_phase != MidiLearnPhase::Listening)
        return offer;
    if (m_buttonLearn) {
        // A button takes any note-on, a touch note included. Velocity 0 is a release.
        if (!MidiButtonFires(event))
            return offer;
        if (!table.AssignButton(m_nodeId, m_uniformName, m_buttonAction, event.channel, event.number, m_displayName))
            return offer;
        offer.committed = true;
        offer.status = FormatMidiBoundButtonStatus(m_displayName, m_buttonAction, event.channel, event.number);
        m_phase = MidiLearnPhase::Idle;
        m_nodeId = 0;
        m_uniformName.clear();
        m_displayName.clear();
        m_buttonLearn = false;
        return offer;
    }
    const bool bend = event.kind == MidiEventKind::PitchBend;
    const bool note = event.kind == MidiEventKind::NoteOn;
    if (event.kind != MidiEventKind::Cc && !bend && !note)
        return offer;
    // A fader touch is not a button press, so a number slider leaves it alone.
    if (note && !m_boolSlider && IsMidiTouchNote(event.number))
        return offer;
    MidiEncoder encoder = MidiEncoder::Absolute;
    bool accepted = false;
    if (bend) {
        accepted = table.AssignPitchBend(m_nodeId, m_uniformName, event.channel, m_displayName);
    } else if (note) {
        accepted = table.AssignNote(m_nodeId, m_uniformName, event.channel, event.number, m_displayName);
    } else {
        encoder = GuessEncoderFromValue(event.value);
        accepted = table.AssignCc(m_nodeId, m_uniformName, event.channel, event.number, m_displayName, encoder);
    }
    if (!accepted)
        return offer;
    const std::string display = m_displayName;
    const int channel = event.channel;
    const int number = event.number;
    if (event.kind == MidiEventKind::Cc && MidiEncoderIsRelative(encoder)) {
        m_verifying = true;
        m_verifyNode = m_nodeId;
        m_verifyUniform = m_uniformName;
        m_verifyDisplay = m_displayName;
        m_verifyChannel = channel;
        m_verifyCc = number;
        m_verifyCount = 0;
    } else {
        m_verifying = false;
    }
    m_phase = MidiLearnPhase::Idle;
    m_nodeId = 0;
    m_uniformName.clear();
    m_displayName.clear();
    offer.committed = true;
    offer.encoder = encoder;
    offer.status = bend ? FormatMidiBoundBendStatus(display, channel)
        : note ? FormatMidiBoundNoteStatus(display, channel, number)
               : FormatMidiBoundCcStatus(display, channel, number, encoder);
    return offer;
}

std::string MidiLearnSession::Observe(const MidiEvent& event, MidiBindingTable& table) {
    if (!m_verifying || m_phase == MidiLearnPhase::Listening)
        return {};
    if (event.kind != MidiEventKind::Cc || event.channel != m_verifyChannel || event.number != m_verifyCc)
        return {};
    // Gone, moved to another message, or cleared since the bind.
    const std::optional<MidiBinding> binding = table.Find(m_verifyNode, m_verifyUniform);
    if (!binding.has_value() || !binding->hasCc || binding->channel != m_verifyChannel || binding->cc != m_verifyCc
        || !MidiEncoderIsRelative(binding->encoder)) {
        m_verifying = false;
        return {};
    }
    if (++m_verifyCount > 16)
        m_verifying = false;
    const int v = event.value;
    if ((v >= 9 && v <= 56) || (v >= 73 && v <= 120)) {
        // A sweep through the middle is an absolute fader or knob.
        table.SetEncoder(m_verifyNode, m_verifyUniform, MidiEncoder::Absolute);
        m_verifying = false;
        return FormatMidiEncoderStatus(m_verifyDisplay, MidiEncoder::Absolute);
    }
    if (v >= 125 && binding->encoder == MidiEncoder::RelativeSignedBit) {
        table.SetEncoder(m_verifyNode, m_verifyUniform, MidiEncoder::RelativeTwosComplement);
        return FormatMidiEncoderStatus(m_verifyDisplay, MidiEncoder::RelativeTwosComplement);
    }
    return {};
}

std::string FormatMidiListenStatus(const std::string& displayName) {
    return "Move a MIDI control for " + displayName + ", or Esc to cancel";
}

std::string FormatMidiBoundCcStatus(const std::string& displayName, int channel, int cc) {
    return displayName + " bound to MIDI " + FormatCcBadge(channel, cc);
}

std::string FormatMidiBoundButtonStatus(const std::string& displayName, MidiButtonAction action, int channel, int note) {
    return displayName + ": " + MidiButtonActionName(action) + " bound to MIDI " + FormatNoteBadge(channel, note);
}

std::string FormatMidiBoundBendStatus(const std::string& displayName, int channel) {
    return displayName + " bound to MIDI pitch bend " + FormatBendBadge(channel);
}

std::string FormatMidiBoundCcStatus(const std::string& displayName, int channel, int cc, MidiEncoder encoder) {
    std::string text = FormatMidiBoundCcStatus(displayName, channel, cc);
    if (MidiEncoderIsRelative(encoder))
        text += std::string(" (") + MidiEncoderName(encoder) + ")";
    return text;
}

std::string FormatMidiEncoderStatus(const std::string& displayName, MidiEncoder encoder) {
    return displayName + " MIDI mode: " + MidiEncoderName(encoder);
}

std::string FormatMidiBoundNoteStatus(const std::string& displayName, int channel, int note) {
    return displayName + " bound to MIDI note " + FormatNoteBadge(channel, note);
}

std::string FormatMidiCancelStatus() {
    return "MIDI learn cancelled";
}

std::string FormatMidiClearedStatus(const std::string& displayName) {
    return displayName + " MIDI binding cleared";
}

std::string FormatMidiNoneStatus(const std::string& displayName) {
    return displayName + " has no MIDI binding";
}

nlohmann::json MidiBindingsToJson(const MidiBindingTable& table, int nodeId) {
    nlohmann::json object = nlohmann::json::object();
    for (const MidiBindRow& row : table.Rows(nodeId)) {
        bool anyButton = false;
        for (const MidiButtonBind& button : row.buttons)
            anyButton = anyButton || button.has;
        if (!row.hasCc && !row.hasNote && !row.hasBend && !anyButton)
            continue;
        nlohmann::json entry = nlohmann::json::object();
        if (row.hasCc) {
            entry["channel"] = row.channel;
            entry["cc"] = row.cc;
            if (MidiEncoderIsRelative(row.encoder))
                entry["encoder"] = MidiEncoderJsonName(row.encoder);
        }
        if (row.hasBend)
            entry["pitchBend"] = row.bendChannel;
        if (row.hasNote) {
            if (!row.hasCc && !row.hasBend)
                entry["channel"] = row.noteChannel;
            entry["note"] = row.note;
            if ((row.hasCc && row.noteChannel != row.channel) || (!row.hasCc && row.hasBend))
                entry["noteChannel"] = row.noteChannel;
        }
        if (anyButton) {
            nlohmann::json buttons = nlohmann::json::object();
            for (int index = 0; index < kMidiButtonActionCount; ++index) {
                const MidiButtonBind& button = row.buttons[static_cast<size_t>(index)];
                if (button.has) {
                    nlohmann::json one = MidiButtonBindToJson(button.channel, button.note);
                    if (button.autoBound)
                        one["auto"] = true;
                    buttons[MidiButtonActionJsonName(static_cast<MidiButtonAction>(index))] = std::move(one);
                }
            }
            entry["buttons"] = std::move(buttons);
        }
        if (row.autoDial)
            entry["auto"] = true;
        object[row.uniformName] = std::move(entry);
    }
    return object;
}

nlohmann::json MidiButtonBindToJson(int channel, int note) {
    return nlohmann::json{{"channel", channel}, {"note", note}};
}

void LoadMidiBindingsFromJson(MidiBindingTable& table, int nodeId, const nlohmann::json& midiBindings,
    const std::vector<std::string>& knownUniforms) {
    if (!midiBindings.is_object())
        return;
    std::map<std::string, bool> known;
    for (const std::string& name : knownUniforms)
        known[name] = true;
    for (auto it = midiBindings.begin(); it != midiBindings.end(); ++it) {
        try {
            const std::string name = it.key();
            if (known.find(name) == known.end())
                continue;
            if (!it.value().is_object())
                continue;
            const nlohmann::json& entry = it.value();
            const bool wantsCc = entry.contains("cc");
            const bool wantsNote = entry.contains("note");
            const bool wantsBend = entry.contains("pitchBend");
            const bool wantsButtons = entry.contains("buttons") && entry["buttons"].is_object();
            if (!wantsCc && !wantsNote && !wantsBend && !wantsButtons)
                continue;
            int channel = 0;
            if ((wantsCc || (wantsNote && !wantsBend)) && !ReadIntInRange(entry, "channel", kMidiChannelMin, kMidiChannelMax, channel))
                continue;
            int cc = 0;
            int note = 0;
            int bendChannel = 0;
            if (wantsCc && !ReadIntInRange(entry, "cc", kMidiCcMin, kMidiCcMax, cc))
                continue;
            if (wantsNote && !ReadIntInRange(entry, "note", kMidiCcMin, kMidiCcMax, note))
                continue;
            if (wantsBend && !ReadIntInRange(entry, "pitchBend", kMidiChannelMin, kMidiChannelMax, bendChannel))
                continue;
            int noteChannel = wantsCc || !wantsBend ? channel : kMidiChannelMin;
            if (entry.contains("noteChannel") && !ReadIntInRange(entry, "noteChannel", kMidiChannelMin, kMidiChannelMax, noteChannel))
                continue;
            if (wantsNote && !wantsCc && wantsBend && !entry.contains("noteChannel"))
                continue;
            MidiEncoder encoder = MidiEncoder::Absolute;
            if (entry.contains("encoder") && entry["encoder"].is_string())
                encoder = MidiEncoderFromJsonName(entry["encoder"].get<std::string>());
            if (wantsCc)
                table.AssignCc(nodeId, name, channel, cc, name, encoder);
            if (wantsNote)
                table.AssignNote(nodeId, name, noteChannel, note, name);
            if (wantsBend)
                table.AssignPitchBend(nodeId, name, bendChannel, name);
            if ((wantsCc || wantsBend || wantsNote) && entry.contains("auto") && entry["auto"].is_boolean() && entry["auto"].get<bool>())
                table.SetDialAuto(nodeId, name, true);
            if (wantsButtons) {
                for (int index = 0; index < kMidiButtonActionCount; ++index) {
                    const MidiButtonAction action = static_cast<MidiButtonAction>(index);
                    const char* key = MidiButtonActionJsonName(action);
                    const nlohmann::json& buttons = entry["buttons"];
                    if (!buttons.contains(key) || !buttons[key].is_object())
                        continue;
                    int buttonChannel = 0;
                    int buttonNote = 0;
                    if (ReadIntInRange(buttons[key], "channel", kMidiChannelMin, kMidiChannelMax, buttonChannel)
                        && ReadIntInRange(buttons[key], "note", kMidiCcMin, kMidiCcMax, buttonNote)
                        && table.AssignButton(nodeId, name, action, buttonChannel, buttonNote, name)) {
                        const bool autoFlag = buttons[key].contains("auto") && buttons[key]["auto"].is_boolean()
                            && buttons[key]["auto"].get<bool>();
                        table.SetButtonAuto(nodeId, name, action, autoFlag);
                    }
                }
            }
        } catch (const std::exception&) {
            continue;
        }
    }
}

void LoadMidiBindingsFromEffectJson(MidiBindingTable& table, int nodeId, const nlohmann::json& effect,
    const std::vector<std::string>& knownUniforms) {
    if (!effect.is_object() || !effect.contains("midiBindings"))
        return;
    LoadMidiBindingsFromJson(table, nodeId, effect["midiBindings"], knownUniforms);
}

std::string ReadSceneMidiDevice(const nlohmann::json& scene) {
    if (!scene.is_object() || !scene.contains("midiDevice"))
        return {};
    const nlohmann::json& field = scene["midiDevice"];
    if (!field.is_string())
        return {};
    return field.get<std::string>();
}

void WriteSceneMidiDevice(nlohmann::json& scene, const std::string& name) {
    if (!scene.is_object() && !scene.is_null())
        return;
    if (name.empty()) {
        if (scene.is_object())
            scene.erase("midiDevice");
        return;
    }
    scene["midiDevice"] = name;
}

bool MidiLedKey::operator<(const MidiLedKey& other) const {
    if (pressure != other.pressure)
        return !pressure;
    if (cc != other.cc)
        return !cc && other.cc;
    if (channel != other.channel)
        return channel < other.channel;
    return number < other.number;
}

bool MidiLedKey::operator==(const MidiLedKey& other) const {
    return pressure == other.pressure && cc == other.cc && channel == other.channel && number == other.number;
}

namespace {

struct LedCandidate {
    const char* text;
    int type; // 0 note, 1 control change, 2 channel pressure
    int base;
    int lit;
};

// Channel pressure is the Mackie meter. CC 48 + n is the V-Pot ring. The notes are the strip's other
// buttons, and the CCs echo the knob back.
const LedCandidate kLedCandidates[kMidiLedCandidateCount] = {
    {"Channel pressure meter", 2, 0, 0x0C},
    {"Channel pressure meter", 2, 0, 0x0E},
    {"V-Pot ring CC 48+n", 1, 48, 0x01},
    {"V-Pot ring CC 48+n", 1, 48, 0x06},
    {"V-Pot ring CC 48+n", 1, 48, 0x0B},
    {"V-Pot ring CC 48+n", 1, 48, 0x21},
    {"V-Pot ring CC 48+n", 1, 48, 0x36},
    {"V-Pot ring CC 48+n", 1, 48, 0x41},
    {"V-Pot push note 32+n", 0, 32, 127},
    {"Select note 24+n", 0, 24, 127},
    {"Fader touch note 104+n", 0, 104, 127},
    {"Rec arm note n", 0, 0, 127},
    {"Knob echo CC 16+n", 1, 16, 127},
    {"CC 48+n", 1, 48, 127},
};

} // namespace

MidiLedMessage MidiLedCandidateMessage(int candidate, int strip, bool lit) {
    MidiLedMessage message;
    if (candidate < 0 || candidate >= kMidiLedCandidateCount || strip < 0 || strip > 7)
        return message;
    const LedCandidate& entry = kLedCandidates[candidate];
    message.key.channel = kMidiChannelMin;
    if (entry.type == 2) {
        message.key.pressure = true;
        message.key.number = strip;
        message.value = lit ? entry.lit : 0;
    } else {
        message.key.cc = entry.type == 1;
        message.key.number = entry.base + strip;
        message.value = lit ? entry.lit : 0;
    }
    return message;
}

std::string MidiLedCandidateLabel(int candidate, int strip) {
    if (candidate < 0 || candidate >= kMidiLedCandidateCount)
        return {};
    const MidiLedMessage lit = MidiLedCandidateMessage(candidate, strip < 0 || strip > 7 ? 0 : strip, true);
    const std::array<unsigned char, 3> bytes = MidiLedBytes(lit);
    static const char* digits = "0123456789ABCDEF";
    std::string text = std::string(kLedCandidates[candidate].text) + " ";
    for (int index = 0; index < MidiLedByteCount(lit); ++index) {
        if (index > 0)
            text += ' ';
        text += digits[(bytes[static_cast<size_t>(index)] >> 4) & 0xF];
        text += digits[bytes[static_cast<size_t>(index)] & 0xF];
    }
    return text;
}

std::vector<MidiLedMessage> MidiLedMirror::Update(const std::map<MidiLedKey, int>& wanted) {
    std::vector<MidiLedMessage> out;
    for (const auto& item : wanted) {
        const auto sent = m_sent.find(item.first);
        if (sent != m_sent.end() && sent->second == item.second)
            continue;
        out.push_back(MidiLedMessage{item.first, item.second});
        m_sent[item.first] = item.second;
    }
    // An LED that is no longer wanted goes dark if it was lit, and is then forgotten.
    for (auto it = m_sent.begin(); it != m_sent.end();) {
        if (wanted.find(it->first) != wanted.end()) {
            ++it;
            continue;
        }
        if (it->second != 0)
            out.push_back(MidiLedMessage{it->first, 0});
        it = m_sent.erase(it);
    }
    return out;
}

void MidiLedMirror::Forget() {
    m_sent.clear();
}

void MidiLedMirror::ForgetKey(const MidiLedKey& key) {
    m_sent.erase(key);
}

void MidiLedMirror::ForgetMeters() {
    for (auto it = m_sent.begin(); it != m_sent.end();) {
        if (it->first.pressure && it->second != 0)
            it = m_sent.erase(it);
        else
            ++it;
    }
}

std::vector<MidiLedMessage> MidiLedMirror::AllOff() {
    std::vector<MidiLedMessage> out;
    for (const auto& item : m_sent) {
        if (item.second != 0)
            out.push_back(MidiLedMessage{item.first, 0});
    }
    m_sent.clear();
    return out;
}

std::array<unsigned char, 3> MidiLedBytes(const MidiLedMessage& message) {
    const unsigned char channel = static_cast<unsigned char>((message.key.channel - 1) & 0x0F);
    if (message.key.pressure) {
        // One data byte: the strip in the high nibble and the level in the low one.
        const unsigned char data = static_cast<unsigned char>(((message.key.number & 0x07) << 4) | (message.value & 0x0F));
        return {static_cast<unsigned char>(0xD0 | channel), data, 0};
    }
    const unsigned char status = static_cast<unsigned char>((message.key.cc ? 0xB0 : 0x90) | channel);
    return {status, static_cast<unsigned char>(message.key.number & 0x7F), static_cast<unsigned char>(message.value & 0x7F)};
}

int MidiLedByteCount(const MidiLedMessage& message) {
    return message.key.pressure ? 2 : 3;
}
