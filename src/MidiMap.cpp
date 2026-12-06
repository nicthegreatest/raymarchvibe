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

bool BindingEmpty(const MidiBinding& binding) {
    return !binding.hasCc && !binding.hasNote;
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
    if (data == nullptr || size < 3)
        return std::nullopt;
    const unsigned char status = data[0];
    if ((status & 0x80u) == 0)
        return std::nullopt;
    const int high = status & 0xF0;
    if (data[1] > 127 || data[2] > 127)
        return std::nullopt;
    MidiEvent event;
    // Wire channel 0–15 is shown and stored as 1–16.
    event.channel = static_cast<int>(status & 0x0F) + 1;
    event.number = static_cast<int>(data[1]);
    event.value = static_cast<int>(data[2]);
    if (high == 0xB0) {
        event.kind = MidiEventKind::Cc;
        return event;
    }
    if (high == 0x90) {
        event.kind = event.value == 0 ? MidiEventKind::NoteOff : MidiEventKind::NoteOn;
        return event;
    }
    if (high == 0x80) {
        event.kind = MidiEventKind::NoteOff;
        return event;
    }
    return std::nullopt;
}

std::string FormatCcBadge(int channel, int cc) {
    return std::to_string(channel) + ":" + std::to_string(cc);
}

std::string FormatNoteBadge(int channel, int note) {
    return std::to_string(channel) + ":N" + std::to_string(note);
}

std::string FormatLastMidiMessage(const MidiEvent& event) {
    const char* kind = "CC ";
    if (event.kind == MidiEventKind::NoteOn)
        kind = "Note ";
    else if (event.kind == MidiEventKind::NoteOff)
        kind = "Note off ";
    return std::string(kind) + std::to_string(event.number)
        + "  ch " + std::to_string(event.channel)
        + "  value " + std::to_string(event.value);
}

float MapCcToFloat(int cc, float minValue, float maxValue) {
    float low = minValue;
    float high = maxValue;
    if (!std::isfinite(low) || !std::isfinite(high) || low > high) {
        low = 0.0f;
        high = 1.0f;
    }
    const int v = ClampCc(cc);
    const float mapped = low + (static_cast<float>(v) / 127.0f) * (high - low);
    if (mapped < low)
        return low;
    if (mapped > high)
        return high;
    return mapped;
}

int MapCcToInt(int cc, int minValue, int maxValue) {
    int low = minValue;
    int high = maxValue;
    if (low > high) {
        low = 0;
        high = 100;
    }
    const float mapped = static_cast<float>(low) + (static_cast<float>(ClampCc(cc)) / 127.0f) * (static_cast<float>(high) - static_cast<float>(low));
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

bool MidiBindingTable::AssignCc(int nodeId, const std::string& uniformName, int channel, int cc, const std::string& displayName) {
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
    binding.channel = channel;
    binding.cc = cc;
    if (!displayName.empty())
        binding.displayName = displayName;
    return true;
}

bool MidiBindingTable::AssignNote(int nodeId, const std::string& uniformName, int channel, int note, const std::string& displayName) {
    if (uniformName.empty() || !ChannelOk(channel) || !NumberOk(note))
        return false;
    for (auto it = m_binds.begin(); it != m_binds.end();) {
        const bool other = it->first.nodeId == nodeId && it->first.uniformName != uniformName;
        if (other && it->second.hasNote && it->second.noteChannel == channel && it->second.note == note) {
            it->second.hasNote = false;
            if (BindingEmpty(it->second)) {
                it = m_binds.erase(it);
                continue;
            }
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
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string MidiLearnSession::Begin(int nodeId, const std::string& uniformName, const std::string& displayName) {
    if (uniformName.empty())
        return "MIDI learn needs a slider";
    if (m_phase == MidiLearnPhase::Listening && m_nodeId == nodeId && m_uniformName == uniformName)
        return Cancel();
    m_phase = MidiLearnPhase::Listening;
    m_nodeId = nodeId;
    m_uniformName = uniformName;
    m_displayName = displayName;
    return FormatMidiListenStatus(displayName);
}

std::string MidiLearnSession::Cancel() {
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
    if (event.kind == MidiEventKind::NoteOff)
        return offer;
    if (event.kind != MidiEventKind::Cc && event.kind != MidiEventKind::NoteOn)
        return offer;
    const bool note = event.kind == MidiEventKind::NoteOn;
    const bool accepted = note
        ? table.AssignNote(m_nodeId, m_uniformName, event.channel, event.number, m_displayName)
        : table.AssignCc(m_nodeId, m_uniformName, event.channel, event.number, m_displayName);
    if (!accepted)
        return offer;
    const std::string display = m_displayName;
    const int channel = event.channel;
    const int number = event.number;
    m_phase = MidiLearnPhase::Idle;
    m_nodeId = 0;
    m_uniformName.clear();
    m_displayName.clear();
    offer.committed = true;
    offer.status = note ? FormatMidiBoundNoteStatus(display, channel, number) : FormatMidiBoundCcStatus(display, channel, number);
    return offer;
}

std::string FormatMidiListenStatus(const std::string& displayName) {
    return "Move a MIDI control for " + displayName + ", or Esc to cancel";
}

std::string FormatMidiBoundCcStatus(const std::string& displayName, int channel, int cc) {
    return displayName + " bound to MIDI " + FormatCcBadge(channel, cc);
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
        if (!row.hasCc && !row.hasNote)
            continue;
        nlohmann::json entry = nlohmann::json::object();
        if (row.hasCc) {
            entry["channel"] = row.channel;
            entry["cc"] = row.cc;
        }
        if (row.hasNote) {
            if (!row.hasCc)
                entry["channel"] = row.noteChannel;
            entry["note"] = row.note;
            if (row.hasCc && row.noteChannel != row.channel)
                entry["noteChannel"] = row.noteChannel;
        }
        object[row.uniformName] = std::move(entry);
    }
    return object;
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
            if (!wantsCc && !wantsNote)
                continue;
            int channel = 0;
            if (!ReadIntInRange(entry, "channel", kMidiChannelMin, kMidiChannelMax, channel))
                continue;
            int cc = 0;
            int note = 0;
            if (wantsCc && !ReadIntInRange(entry, "cc", kMidiCcMin, kMidiCcMax, cc))
                continue;
            if (wantsNote && !ReadIntInRange(entry, "note", kMidiCcMin, kMidiCcMax, note))
                continue;
            int noteChannel = channel;
            if (entry.contains("noteChannel") && !ReadIntInRange(entry, "noteChannel", kMidiChannelMin, kMidiChannelMax, noteChannel))
                continue;
            if (wantsCc)
                table.AssignCc(nodeId, name, channel, cc, name);
            if (wantsNote)
                table.AssignNote(nodeId, name, noteChannel, note, name);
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
