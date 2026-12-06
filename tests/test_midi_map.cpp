#include "check.h"

#include "MidiMap.h"
#include "SceneDocument.h"
#include "SliderGlide.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

MidiEvent CcEvent(int channel, int cc, int value) {
    MidiEvent event;
    event.kind = MidiEventKind::Cc;
    event.channel = channel;
    event.number = cc;
    event.value = value;
    return event;
}

MidiEvent NoteEvent(int channel, int note, bool on) {
    MidiEvent event;
    event.kind = on ? MidiEventKind::NoteOn : MidiEventKind::NoteOff;
    event.channel = channel;
    event.number = note;
    event.value = on ? 100 : 0;
    return event;
}

bool Threw(const nlohmann::json& bindings, const std::vector<std::string>& names, MidiBindingTable& table) {
    try {
        LoadMidiBindingsFromJson(table, 1, bindings, names);
        return false;
    } catch (...) {
        return true;
    }
}

void CcMapHitsTheEndsAndTheMidpoint() {
    CHECK(MapCcToFloat(0, 0.0f, 1.0f) == 0.0f);
    CHECK(MapCcToFloat(127, 0.0f, 1.0f) == 1.0f);
    CHECK(MapCcToFloat(0, 0.2f, 0.8f) == 0.2f);
    CHECK(MapCcToFloat(127, 0.2f, 0.8f) == 0.8f);

    const float mid = 0.0f + (static_cast<float>(64) / 127.0f) * (1.0f - 0.0f);
    CHECK(MapCcToFloat(64, 0.0f, 1.0f) == mid);

    CHECK(MapCcToFloat(-4, 0.0f, 1.0f) == 0.0f);
    CHECK(MapCcToFloat(200, 0.0f, 1.0f) == 1.0f);

    // Inverted or non-finite ranges use the float default, 0–1.
    CHECK(MapCcToFloat(0, 5.0f, 1.0f) == 0.0f);
    CHECK(MapCcToFloat(127, 5.0f, 1.0f) == 1.0f);
    CHECK(MapCcToFloat(127, std::nanf(""), 1.0f) == 1.0f);
}

void IntMapRoundsAndClamps() {
    CHECK(MapCcToInt(0, 0, 100) == 0);
    CHECK(MapCcToInt(127, 0, 100) == 100);

    const float mapped = 0.0f + (static_cast<float>(64) / 127.0f) * (100.0f - 0.0f);
    const int expected = std::clamp(static_cast<int>(std::round(mapped)), 0, 100);
    CHECK(MapCcToInt(64, 0, 100) == expected);

    const float oneStep = 0.0f + (static_cast<float>(1) / 127.0f) * (100.0f - 0.0f);
    const int one = std::clamp(static_cast<int>(std::round(oneStep)), 0, 100);
    CHECK(MapCcToInt(1, 0, 100) == one);

    CHECK(MapCcToInt(200, 5, 9) == 9);
    CHECK(MapCcToInt(-1, 5, 9) == 5);

    // An inverted int range uses 0–100.
    CHECK(MapCcToInt(0, 50, 10) == 0);
    CHECK(MapCcToInt(127, 50, 10) == 100);
}

void BoolThresholdAndLockedApply() {
    CHECK(!MapCcToBool(0));
    CHECK(!MapCcToBool(63));
    CHECK(MapCcToBool(64));
    CHECK(MapCcToBool(127));
    CHECK(!MapCcToBool(-1));
    CHECK(MapCcToBool(400));

    float target = 0.25f;
    CHECK(!ApplyCcFloat(target, 127, 0.0f, 1.0f, true));
    CHECK(target == 0.25f);
    CHECK(ApplyCcFloat(target, 127, 0.0f, 1.0f, false));
    CHECK(target == MapCcToFloat(127, 0.0f, 1.0f));

    int whole = 10;
    CHECK(!ApplyCcInt(whole, 0, 0, 100, true));
    CHECK(whole == 10);
    CHECK(ApplyCcInt(whole, 127, 0, 100, false));
    CHECK(whole == 100);

    bool flag = true;
    CHECK(!ApplyCcBool(flag, 0, true));
    CHECK(flag);
    CHECK(ApplyCcBool(flag, 0, false));
    CHECK(!flag);
    CHECK(!ApplyCcBool(flag, 10, false));
    CHECK(ApplyCcBool(flag, 64, false));
    CHECK(flag);

    bool note = false;
    CHECK(!ApplyNoteBool(note, true, true));
    CHECK(!note);
    CHECK(ApplyNoteBool(note, true, false));
    CHECK(note);
    CHECK(!ApplyNoteBool(note, true, false));
    CHECK(ApplyNoteBool(note, false, false));
    CHECK(!note);
}

void LearnBindsMovesAndCancels() {
    MidiBindingTable table;
    MidiLearnSession session;
    CHECK(session.Begin(1, "u_a", "Alpha") == "Move a MIDI control for Alpha, or Esc to cancel");
    CHECK(session.Listening());
    CHECK(session.UniformName() == "u_a");

    const MidiLearnOffer bound = session.OnEvent(CcEvent(1, 16, 100), table);
    CHECK(bound.committed);
    CHECK(!session.Listening());
    CHECK(bound.status == "Alpha bound to MIDI 1:16");
    const std::optional<MidiBinding> alpha = table.Find(1, "u_a");
    CHECK(alpha.has_value());
    CHECK(alpha->hasCc);
    CHECK(alpha->channel == 1);
    CHECK(alpha->cc == 16);
    CHECK(FormatCcBadge(alpha->channel, alpha->cc) == "1:16");

    // The same CC on another slider of this node moves.
    CHECK(session.Begin(1, "u_b", "Beta") == "Move a MIDI control for Beta, or Esc to cancel");
    const MidiLearnOffer moved = session.OnEvent(CcEvent(1, 16, 3), table);
    CHECK(moved.committed);
    CHECK(!table.Find(1, "u_a").has_value());
    CHECK(table.Find(1, "u_b")->cc == 16);
    CHECK(table.Find(1, "u_b")->channel == 1);

    // A different node may keep that CC.
    CHECK(table.AssignCc(2, "u_a", 1, 16, "Other"));
    CHECK(table.Find(2, "u_a")->cc == 16);
    CHECK(table.Find(1, "u_b")->cc == 16);

    // Channel 16 is the top of the 1–16 range. Channel 0 does not bind.
    MidiLearnSession high;
    high.Begin(1, "u_c", "Gamma");
    CHECK(high.OnEvent(CcEvent(16, 0, 1), table).committed);
    CHECK(table.Find(1, "u_c")->channel == 16);
    CHECK(table.Find(1, "u_c")->cc == 0);
    high.Begin(1, "u_d", "Delta");
    const MidiEvent bad = CcEvent(0, 4, 1);
    CHECK(!high.OnEvent(bad, table).committed);
    CHECK(high.Listening());
    CHECK(!table.Find(1, "u_d").has_value());
    CHECK(high.Cancel() == "MIDI learn cancelled");
    CHECK(!high.Listening());
    CHECK(!high.OnEvent(CcEvent(1, 4, 1), table).committed);
    CHECK(!table.Find(1, "u_d").has_value());

    // Clicking learn again cancels and does not bind, and does not clear an existing CC.
    MidiLearnSession again;
    again.Begin(1, "u_b", "Beta");
    CHECK(again.Begin(1, "u_b", "Beta") == "MIDI learn cancelled");
    CHECK(!again.Listening());
    CHECK(table.Find(1, "u_b")->cc == 16);

    // Listening on a different slider drops the previous listen first.
    MidiLearnSession switched;
    switched.Begin(1, "u_b", "Beta");
    CHECK(switched.Begin(1, "u_e", "Epsilon") == "Move a MIDI control for Epsilon, or Esc to cancel");
    CHECK(switched.UniformName() == "u_e");
    CHECK(switched.OnEvent(CcEvent(2, 7, 8), table).committed);
    CHECK(table.Find(1, "u_b")->cc == 16);
    CHECK(table.Find(1, "u_e")->channel == 2);
    CHECK(table.Find(1, "u_e")->cc == 7);

    // A note-off does not commit. A note-on does, and it keeps the CC.
    MidiLearnSession notes;
    notes.Begin(1, "u_e", "Epsilon");
    CHECK(!notes.OnEvent(NoteEvent(1, 48, false), table).committed);
    CHECK(notes.Listening());
    const MidiLearnOffer noted = notes.OnEvent(NoteEvent(1, 48, true), table);
    CHECK(noted.committed);
    CHECK(noted.status == "Epsilon bound to MIDI note 1:N48");
    CHECK(table.Find(1, "u_e")->hasCc);
    CHECK(table.Find(1, "u_e")->cc == 7);
    CHECK(table.Find(1, "u_e")->hasNote);
    CHECK(table.Find(1, "u_e")->note == 48);
    CHECK(table.Find(1, "u_e")->noteChannel == 1);

    // Moving a CC leaves the note on the slider it came from.
    CHECK(table.AssignCc(1, "u_b", 2, 7, "Beta"));
    CHECK(!table.Find(1, "u_e")->hasCc);
    CHECK(table.Find(1, "u_e")->hasNote);
    CHECK(table.Find(1, "u_e")->note == 48);
}

void SerializationRoundTripAndBadEntries() {
    MidiBindingTable table;
    CHECK(table.AssignCc(1, "u_foo", 1, 16, "Foo"));
    CHECK(table.AssignNote(1, "u_foo", 1, 48, "Foo"));
    CHECK(table.AssignCc(1, "u_bar", 16, 0, "Bar"));
    CHECK(table.AssignNote(2, "u_foo", 3, 12, "Other"));

    const nlohmann::json saved = MidiBindingsToJson(table, 1);
    CHECK(saved["u_foo"]["channel"] == 1);
    CHECK(saved["u_foo"]["cc"] == 16);
    CHECK(saved["u_foo"]["note"] == 48);
    CHECK(!saved["u_foo"].contains("noteChannel"));
    CHECK(saved["u_bar"]["channel"] == 16);
    CHECK(saved["u_bar"]["cc"] == 0);
    CHECK(!saved["u_bar"].contains("note"));
    CHECK(!saved.contains("u_other"));
    CHECK(MidiBindingsToJson(MidiBindingTable{}, 1).empty());

    MidiBindingTable loaded;
    CHECK(!Threw(saved, {"u_foo", "u_bar"}, loaded));
    CHECK(loaded.Find(1, "u_foo")->channel == 1);
    CHECK(loaded.Find(1, "u_foo")->cc == 16);
    CHECK(loaded.Find(1, "u_foo")->hasNote);
    CHECK(loaded.Find(1, "u_foo")->note == 48);
    CHECK(loaded.Find(1, "u_foo")->noteChannel == 1);
    CHECK(loaded.Find(1, "u_bar")->channel == 16);
    CHECK(loaded.Find(1, "u_bar")->cc == 0);
    CHECK(!loaded.Find(2, "u_foo").has_value());

    nlohmann::json effect = {{"type", "ShaderEffect"}, {"id", 1}};
    MidiBindingTable absent;
    CHECK(absent.AssignCc(1, "u_keep", 1, 2, "Keep"));
    LoadMidiBindingsFromEffectJson(absent, 1, effect, {"u_keep", "u_foo"});
    CHECK(absent.Find(1, "u_keep")->cc == 2);
    CHECK(!absent.Find(1, "u_foo").has_value());

    MidiBindingTable empty;
    LoadMidiBindingsFromEffectJson(empty, 1, effect, {"u_foo"});
    CHECK(!empty.Find(1, "u_foo").has_value());

    effect["midiBindings"] = "nope";
    CHECK(!Threw(effect["midiBindings"], {"u_foo"}, empty));
    CHECK(!empty.Find(1, "u_foo").has_value());

    nlohmann::json mixed = {
        {"u_foo", {{"channel", 1}, {"cc", 16}}},
        {"u_bad", {{"channel", "nope"}, {"cc", 1}}},
        {"u_range", {{"channel", 1}, {"cc", 200}}},
        {"u_channel", {{"channel", 0}, {"cc", 1}}},
        {"u_note", {{"channel", 4}, {"note", 60}}},
        {"u_both_bad", {{"channel", 2}, {"cc", 3}, {"note", -1}}},
        {"u_unknown", {{"channel", 1}, {"cc", 3}}},
        {"u_empty", nlohmann::json::object()}
    };
    MidiBindingTable filtered;
    CHECK(!Threw(mixed, {"u_foo", "u_bad", "u_range", "u_channel", "u_note", "u_both_bad", "u_empty"}, filtered));
    CHECK(filtered.Find(1, "u_foo")->cc == 16);
    CHECK(!filtered.Find(1, "u_bad").has_value());
    CHECK(!filtered.Find(1, "u_range").has_value());
    CHECK(!filtered.Find(1, "u_channel").has_value());
    CHECK(!filtered.Find(1, "u_both_bad").has_value());
    CHECK(!filtered.Find(1, "u_unknown").has_value());
    CHECK(!filtered.Find(1, "u_empty").has_value());
    CHECK(filtered.Find(1, "u_note")->hasNote);
    CHECK(!filtered.Find(1, "u_note")->hasCc);
    CHECK(filtered.Find(1, "u_note")->note == 60);
    CHECK(filtered.Find(1, "u_note")->noteChannel == 4);

    // Loading keeps a note whose channel differs from the CC. Assigning that CC
    // to another slider moves the CC and leaves the note.
    nlohmann::json split = {
        {"u_foo", {{"channel", 1}, {"cc", 16}, {"note", 48}, {"noteChannel", 2}}}
    };
    MidiBindingTable stolen;
    LoadMidiBindingsFromJson(stolen, 1, split, {"u_foo", "u_bar"});
    const std::optional<MidiBinding> loadedFoo = stolen.Find(1, "u_foo");
    CHECK(loadedFoo.has_value());
    CHECK(loadedFoo->hasCc);
    CHECK(loadedFoo->cc == 16);
    CHECK(loadedFoo->hasNote);
    CHECK(loadedFoo->note == 48);
    CHECK(loadedFoo->noteChannel == 2);
    CHECK(stolen.AssignCc(1, "u_bar", 1, 16, "Bar"));
    const std::optional<MidiBinding> kept = stolen.Find(1, "u_foo");
    CHECK(kept.has_value());
    CHECK(!kept->hasCc);
    CHECK(kept->hasNote);
    CHECK(kept->noteChannel == 2);
    CHECK(stolen.Find(1, "u_bar")->cc == 16);

    const nlohmann::json splitSaved = MidiBindingsToJson(stolen, 1);
    CHECK(splitSaved["u_foo"]["channel"] == 2);
    CHECK(splitSaved["u_foo"]["note"] == 48);
    CHECK(!splitSaved["u_foo"].contains("cc"));
    CHECK(!splitSaved["u_foo"].contains("noteChannel"));
}

void SceneFieldStaysOptional() {
    nlohmann::json scene = nlohmann::json::object();
    CHECK(ReadSceneMidiDevice(scene).empty());
    WriteSceneMidiDevice(scene, "");
    CHECK(!scene.contains("midiDevice"));
    WriteSceneMidiDevice(scene, "Midi Through Port-0");
    CHECK(scene["midiDevice"] == "Midi Through Port-0");
    CHECK(ReadSceneMidiDevice(scene) == "Midi Through Port-0");
    WriteSceneMidiDevice(scene, "");
    CHECK(!scene.contains("midiDevice"));
    CHECK(ReadSceneMidiDevice(nlohmann::json{{"midiDevice", 4}}).empty());
    CHECK(ReadSceneMidiDevice(nlohmann::json{{"glide", 10}}).empty());

    scene = {
        {"glide", 40},
        {"midiDevice", "Midi Through Port-0"},
        {"effects", nlohmann::json::array({
            {
                {"type", "ShaderEffect"},
                {"id", 1},
                {"midiBindings", {{"u_foo", {{"channel", 1}, {"cc", 16}}}}}
            }
        })}
    };
    const ParseResult parsed = ParseSceneText(scene.dump(), [](const std::string&) { return true; });
    CHECK(parsed.ok);
    CHECK(parsed.document.nodes.size() == 1);
    CHECK(parsed.document.nodes[0].raw["midiBindings"]["u_foo"]["cc"] == 16);
    CHECK(ReadSceneMidiDevice(scene) == "Midi Through Port-0");
    CHECK(ReadSceneGlidePercent(scene) == 40.0f);

    nlohmann::json bare = {{"effects", nlohmann::json::array({
        {{"type", "ShaderEffect"}, {"id", 2}}
    })}};
    const ParseResult older = ParseSceneText(bare.dump(), [](const std::string&) { return true; });
    CHECK(older.ok);
    CHECK(!older.document.nodes[0].raw.contains("midiBindings"));
    CHECK(ReadSceneMidiDevice(bare).empty());

    nlohmann::json weird = bare;
    weird["effects"][0]["midiBindings"] = nlohmann::json::array();
    weird["midiDevice"] = nlohmann::json::object();
    CHECK(ParseSceneText(weird.dump(), [](const std::string&) { return true; }).ok);
    CHECK(ReadSceneMidiDevice(weird).empty());
}

void ParsedChannelIsOneToSixteen() {
    const unsigned char cc[] = {0xB0, 16, 127};
    const std::optional<MidiEvent> first = ParseMidiBytes(cc, 3);
    CHECK(first.has_value());
    CHECK(first->kind == MidiEventKind::Cc);
    CHECK(first->channel == 1);
    CHECK(first->number == 16);
    CHECK(first->value == 127);

    const unsigned char top[] = {0xBF, 0, 0};
    CHECK(ParseMidiBytes(top, 3)->channel == 16);
    CHECK(ParseMidiBytes(top, 3)->number == 0);

    const unsigned char note[] = {0x90, 48, 100};
    const std::optional<MidiEvent> on = ParseMidiBytes(note, 3);
    CHECK(on.has_value());
    CHECK(on->kind == MidiEventKind::NoteOn);
    CHECK(on->channel == 1);
    CHECK(on->number == 48);

    const unsigned char released[] = {0x90, 48, 0};
    CHECK(ParseMidiBytes(released, 3)->kind == MidiEventKind::NoteOff);

    const unsigned char off[] = {0x8F, 48, 10};
    CHECK(ParseMidiBytes(off, 3)->kind == MidiEventKind::NoteOff);
    CHECK(ParseMidiBytes(off, 3)->channel == 16);

    const unsigned char clock[] = {0xF8, 0, 0};
    CHECK(!ParseMidiBytes(clock, 3).has_value());
    CHECK(!ParseMidiBytes(cc, 2).has_value());
    CHECK(!ParseMidiBytes(nullptr, 3).has_value());
    CHECK(FormatNoteBadge(1, 48) == "1:N48");
    CHECK(FormatCcBadge(16, 0) == "16:0");
}

void LastMessageNamesTheKindAndValue() {
    MidiEvent cc;
    cc.kind = MidiEventKind::Cc;
    cc.channel = 1;
    cc.number = 16;
    cc.value = 64;
    CHECK(FormatLastMidiMessage(cc) == "CC 16  ch 1  value 64");

    MidiEvent note;
    note.kind = MidiEventKind::NoteOn;
    note.channel = 2;
    note.number = 48;
    note.value = 100;
    CHECK(FormatLastMidiMessage(note) == "Note 48  ch 2  value 100");

    MidiEvent off;
    off.kind = MidiEventKind::NoteOff;
    off.channel = 16;
    off.number = 48;
    off.value = 0;
    CHECK(FormatLastMidiMessage(off) == "Note off 48  ch 16  value 0");
}

} // namespace

void TestMidiMap() {
    CcMapHitsTheEndsAndTheMidpoint();
    IntMapRoundsAndClamps();
    BoolThresholdAndLockedApply();
    LearnBindsMovesAndCancels();
    SerializationRoundTripAndBadEntries();
    SceneFieldStaysOptional();
    ParsedChannelIsOneToSixteen();
    LastMessageNamesTheKindAndValue();
}
