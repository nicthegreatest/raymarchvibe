#include "Playlist.h"

#include <cmath>

namespace {

nlohmann::json BindToJson(const PlaylistMidiBind& bind) {
    nlohmann::json object = nlohmann::json::object();
    object["channel"] = bind.channel;
    if (bind.note)
        object["note"] = bind.number;
    else
        object["cc"] = bind.number;
    return object;
}

bool ReadBind(const nlohmann::json& object, PlaylistMidiBind& bind) {
    bind = PlaylistMidiBind{};
    if (!object.is_object())
        return false;
    const bool hasCc = object.contains("cc");
    const bool hasNote = object.contains("note");
    if (hasCc == hasNote)
        return false;
    if (!object.contains("channel") || !object["channel"].is_number_integer())
        return false;
    const char* numberKey = hasNote ? "note" : "cc";
    if (!object[numberKey].is_number_integer())
        return false;
    const int channel = object["channel"].get<int>();
    const int number = object[numberKey].get<int>();
    if (channel < kMidiChannelMin || channel > kMidiChannelMax)
        return false;
    if (number < kMidiCcMin || number > kMidiCcMax)
        return false;
    bind.bound = true;
    bind.note = hasNote;
    bind.channel = channel;
    bind.number = number;
    bind.ccArmed = true;
    return true;
}

TransitionSettings ReadSettings(const nlohmann::json& object, const TransitionSettings& fallback) {
    TransitionSettings settings = fallback;
    if (object.is_object())
        ReadTransitionObject(object, settings, false);
    return settings;
}

} // namespace

PlaylistModel::PlaylistModel() {
    defaultTransition.type = "crossfade";
    defaultTransition.duration = 1.0f;
    defaultTransition.easing = TransitionEasing::Smoothstep;
}

int PlaylistModel::IndexOf(int effectId) const {
    for (int index = 0; index < Size(); ++index) {
        if (entries[static_cast<size_t>(index)].effectId == effectId)
            return index;
    }
    return -1;
}

int PlaylistModel::NextIndex(int current, int size, bool loop) {
    if (size <= 0)
        return -1;
    if (current < 0 || current >= size)
        return 0;
    if (current + 1 < size)
        return current + 1;
    if (loop)
        return 0;
    return -1;
}

int PlaylistModel::PrevIndex(int current, int size, bool loop) {
    if (size <= 0)
        return -1;
    if (current < 0 || current >= size)
        return size - 1;
    if (current > 0)
        return current - 1;
    if (loop)
        return size - 1;
    return -1;
}

void PlaylistModel::Append(int effectId) {
    PlaylistEntry entry;
    entry.effectId = effectId;
    entries.push_back(entry);
}

void PlaylistModel::Reorder(int from, int to) {
    const int size = Size();
    if (from < 0 || to < 0 || from >= size || to >= size || from == to)
        return;
    PlaylistEntry moved = entries[static_cast<size_t>(from)];
    entries.erase(entries.begin() + from);
    entries.insert(entries.begin() + to, std::move(moved));
}

void PlaylistModel::Remove(int index) {
    if (index < 0 || index >= Size())
        return;
    entries.erase(entries.begin() + index);
}

void PlaylistModel::Prune(const std::unordered_set<int>& validIds) {
    std::vector<PlaylistEntry> kept;
    kept.reserve(entries.size());
    for (const PlaylistEntry& entry : entries) {
        if (validIds.count(entry.effectId) != 0)
            kept.push_back(entry);
    }
    entries.swap(kept);
}

void PlaylistModel::RewriteEffectIds(const std::unordered_map<int, int>& fileToRuntime) {
    std::vector<PlaylistEntry> kept;
    kept.reserve(entries.size());
    for (PlaylistEntry& entry : entries) {
        const auto found = fileToRuntime.find(entry.effectId);
        if (found == fileToRuntime.end())
            continue;
        entry.effectId = found->second;
        kept.push_back(std::move(entry));
    }
    entries.swap(kept);
}

bool PlaylistModel::StepIsWrap(int from, int to, int size, bool loop, int direction) {
    if (!loop || size <= 0 || direction == 0)
        return false;
    if (from < 0 || from >= size || to < 0 || to >= size)
        return false;
    if (size == 1)
        return from == 0 && to == 0;
    if (direction > 0)
        return from == size - 1 && to == 0;
    return from == 0 && to == size - 1;
}

TransitionSettings PlaylistModel::TransitionFor(int fromIndex, int toIndex) const {
    const int size = Size();
    if (toIndex < 0 || toIndex >= size)
        return defaultTransition;

    auto pill = [&](int index) {
        if (index >= 0 && index < size && entries[static_cast<size_t>(index)].transition.has_value())
            return *entries[static_cast<size_t>(index)].transition;
        return defaultTransition;
    };
    auto wrapOrDefault = [&]() {
        if (wrapTransition.has_value())
            return *wrapTransition;
        return defaultTransition;
    };

    const bool fromOk = fromIndex >= 0 && fromIndex < size;
    if (size == 1 && fromOk && fromIndex == 0 && toIndex == 0)
        return wrapOrDefault();
    // Neighbour gap wins. On a two-entry list these indices are also the wrap;
    // StepIsWrap tells the caller when the step is the looping direction.
    if (fromOk && toIndex == fromIndex + 1)
        return pill(toIndex);
    if (fromOk && toIndex == fromIndex - 1)
        return pill(fromIndex);
    if (fromOk && size > 1 && fromIndex == size - 1 && toIndex == 0)
        return wrapOrDefault();
    if (fromOk && size > 1 && fromIndex == 0 && toIndex == size - 1)
        return wrapOrDefault();
    if (toIndex > 0)
        return pill(toIndex);
    if (loop)
        return wrapOrDefault();
    return defaultTransition;
}

nlohmann::json PlaylistModel::ToJson() const {
    nlohmann::json object = nlohmann::json::object();
    object["loop"] = loop;
    WriteTransitionObject(object["defaultTransition"], defaultTransition, false);
    nlohmann::json list = nlohmann::json::array();
    for (const PlaylistEntry& entry : entries) {
        nlohmann::json item = nlohmann::json::object();
        item["effectId"] = entry.effectId;
        if (entry.transition.has_value())
            WriteTransitionObject(item["transition"], *entry.transition, false);
        list.push_back(std::move(item));
    }
    object["entries"] = std::move(list);
    if (wrapTransition.has_value())
        WriteTransitionObject(object["wrapTransition"], *wrapTransition, false);
    if (midiNext.bound)
        object["midiNext"] = BindToJson(midiNext);
    if (midiPrev.bound)
        object["midiPrev"] = BindToJson(midiPrev);
    if (autoplaySeconds != 10.0f)
        object["autoplaySeconds"] = autoplaySeconds;
    return object;
}

PlaylistModel PlaylistModel::FromJson(const nlohmann::json& object) {
    PlaylistModel model;
    if (!object.is_object())
        return model;
    try {
        if (object.contains("loop") && object["loop"].is_boolean())
            model.loop = object["loop"].get<bool>();
        if (object.contains("defaultTransition"))
            model.defaultTransition = ReadSettings(object["defaultTransition"], model.defaultTransition);
        if (object.contains("wrapTransition") && object["wrapTransition"].is_object())
            model.wrapTransition = ReadSettings(object["wrapTransition"], model.defaultTransition);
        if (object.contains("entries") && object["entries"].is_array()) {
            for (const auto& item : object["entries"]) {
                if (!item.is_object() || !item.contains("effectId") || !item["effectId"].is_number_integer())
                    continue;
                PlaylistEntry entry;
                entry.effectId = item["effectId"].get<int>();
                if (item.contains("transition") && item["transition"].is_object())
                    entry.transition = ReadSettings(item["transition"], model.defaultTransition);
                model.entries.push_back(std::move(entry));
            }
        }
        if (object.contains("midiNext"))
            ReadBind(object["midiNext"], model.midiNext);
        if (object.contains("midiPrev"))
            ReadBind(object["midiPrev"], model.midiPrev);
        if (object.contains("autoplaySeconds") && object["autoplaySeconds"].is_number()) {
            const float seconds = object["autoplaySeconds"].get<float>();
            if (std::isfinite(seconds) && seconds >= 1.0f && seconds <= 3600.0f)
                model.autoplaySeconds = seconds;
        }
    } catch (const std::exception&) {
        return PlaylistModel{};
    }
    return model;
}

bool PlaylistCcCrossed(bool& armed, int value) {
    if (value < kMidiBoolOnThreshold) {
        armed = true;
        return false;
    }
    if (!armed)
        return false;
    armed = false;
    return true;
}

bool PlaylistBindConsumes(const PlaylistMidiBind& bind, const MidiEvent& event) {
    if (!bind.bound || bind.channel != event.channel || bind.number != event.number)
        return false;
    if (bind.note)
        return event.kind == MidiEventKind::NoteOn || event.kind == MidiEventKind::NoteOff;
    return event.kind == MidiEventKind::Cc;
}

bool PlaylistBindTriggers(PlaylistMidiBind& bind, const MidiEvent& event) {
    if (!PlaylistBindConsumes(bind, event))
        return false;
    if (bind.note)
        return event.kind == MidiEventKind::NoteOn && event.value > 0;
    if (event.kind != MidiEventKind::Cc)
        return false;
    return PlaylistCcCrossed(bind.ccArmed, event.value);
}

void PlaylistBindAssign(PlaylistMidiBind& bind, const MidiEvent& event) {
    bind.bound = true;
    bind.note = event.kind == MidiEventKind::NoteOn;
    bind.channel = event.channel;
    bind.number = event.number;
    bind.ccArmed = true;
    if (!bind.note && event.value >= kMidiBoolOnThreshold)
        bind.ccArmed = false;
}

void PlaylistBindClear(PlaylistMidiBind& bind) {
    bind = PlaylistMidiBind{};
}

std::string PlaylistBindBadge(const PlaylistMidiBind& bind) {
    if (!bind.bound)
        return {};
    if (bind.note)
        return std::to_string(bind.channel) + ":note " + std::to_string(bind.number);
    return std::to_string(bind.channel) + ":" + std::to_string(bind.number);
}

nlohmann::json PlaylistBindToJson(const PlaylistMidiBind& bind) {
    return BindToJson(bind);
}

bool PlaylistBindFromJson(const nlohmann::json& object, PlaylistMidiBind& bind) {
    return ReadBind(object, bind);
}
