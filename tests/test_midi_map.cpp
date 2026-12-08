#include "check.h"

#include "MidiMap.h"
#include "SceneDocument.h"
#include "SliderGlide.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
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

bool Close(float a, float b) {
    return std::fabs(a - b) < 1e-5f;
}

MidiEvent BendEvent(int channel, int value) {
    MidiEvent event;
    event.kind = MidiEventKind::PitchBend;
    event.channel = channel;
    event.value = value;
    return event;
}

void PitchBendParsesAndMaps() {
    // LSB then MSB. Centre is 0x40 0x00 -> 8192.
    const unsigned char centre[] = {0xE0, 0x00, 0x40};
    const std::optional<MidiEvent> mid = ParseMidiBytes(centre, 3);
    CHECK(mid.has_value() && mid->kind == MidiEventKind::PitchBend);
    CHECK(mid->channel == 1);
    CHECK(mid->value == 8192);
    const unsigned char low[] = {0xE2, 0x00, 0x00};
    CHECK(ParseMidiBytes(low, 3)->value == 0);
    CHECK(ParseMidiBytes(low, 3)->channel == 3);
    const unsigned char high[] = {0xE7, 0x7F, 0x7F};
    CHECK(ParseMidiBytes(high, 3)->value == 16383);
    CHECK(ParseMidiBytes(high, 3)->channel == 8);

    // Endpoints map to min and max, with a range that is not 0..1.
    CHECK(MapNormToFloat(BendToNorm(0), -2.0f, 6.0f) == -2.0f);
    CHECK(MapNormToFloat(BendToNorm(16383), -2.0f, 6.0f) == 6.0f);
    CHECK(Close(MapNormToFloat(BendToNorm(8192), 0.0f, 1.0f), 8192.0f / 16383.0f));
    CHECK(MapNormToInt(BendToNorm(16383), 0, 10) == 10);
    CHECK(MapNormToInt(BendToNorm(0), 3, 10) == 3);
    CHECK(!MapBendToBool(8191));
    CHECK(MapBendToBool(8192));
    // The CC map is unchanged by the shared helper.
    CHECK(MapCcToFloat(127, 0.0f, 1.0f) == 1.0f);
    CHECK(MapCcToFloat(0, 0.0f, 1.0f) == 0.0f);

    // Program change has one data byte and is reported, not dropped. A clock byte is not.
    const unsigned char program[] = {0xC0, 5};
    const std::optional<MidiEvent> other = ParseMidiBytes(program, 2);
    CHECK(other.has_value() && other->kind == MidiEventKind::Other);
    CHECK(!ParseMidiBytes(program, 1).has_value());

    // The window line carries the kind and the raw bytes.
    CHECK(FormatLastMidiMessage(*mid) == "PitchBend  ch 1  value 8192  [E0 00 40]");
    const unsigned char knob[] = {0xB0, 19, 65};
    CHECK(FormatLastMidiMessage(*ParseMidiBytes(knob, 3)) == "CC 19  ch 1  value 65  [B0 13 41]");
    const unsigned char noteBytes[] = {0x90, 16, 127};
    CHECK(FormatLastMidiMessage(*ParseMidiBytes(noteBytes, 3)) == "Note 16  ch 1  value 127  [90 10 7F]");
}

void RelativeDecodeAndApply() {
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeSignedBit, 1) == 1);
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeSignedBit, 65) == -1);
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeSignedBit, 3) == 3);
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeSignedBit, 127) == -63);
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeSignedBit, 64) == 0);
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeTwosComplement, 1) == 1);
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeTwosComplement, 127) == -1);
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeOffset, 65) == 1);
    CHECK(DecodeRelativeSteps(MidiEncoder::RelativeOffset, 63) == -1);
    CHECK(DecodeRelativeSteps(MidiEncoder::Absolute, 65) == 0);
    CHECK(!MidiEncoderIsRelative(MidiEncoder::Absolute));

    // One click moves a hundredth of the range, so a tiny turn is a tiny change (the Glow bug).
    float glow = 0.5f;
    CHECK(ApplyRelativeFloat(glow, 1, 0.0f, 1.0f, 1.0f, false));
    CHECK(Close(glow, 0.51f));
    CHECK(ApplyRelativeFloat(glow, -1, 0.0f, 1.0f, 1.0f, false));
    CHECK(Close(glow, 0.5f));
    // Sensitivity scales the step and a range that is not 0..1 scales it too.
    CHECK(ApplyRelativeFloat(glow, 1, 0.0f, 1.0f, 2.0f, false));
    CHECK(Close(glow, 0.52f));
    float wide = 0.0f;
    CHECK(ApplyRelativeFloat(wide, 2, 0.0f, 10.0f, 1.0f, false));
    CHECK(Close(wide, 0.2f));
    // Clamps at both ends.
    float top = 0.995f;
    ApplyRelativeFloat(top, 5, 0.0f, 1.0f, 1.0f, false);
    CHECK(top == 1.0f);
    float bottom = 0.005f;
    ApplyRelativeFloat(bottom, -5, 0.0f, 1.0f, 1.0f, false);
    CHECK(bottom == 0.0f);
    // Locked, and no steps, leave the value alone.
    float held = 0.3f;
    CHECK(!ApplyRelativeFloat(held, 3, 0.0f, 1.0f, 1.0f, true));
    CHECK(held == 0.3f);
    CHECK(!ApplyRelativeFloat(held, 0, 0.0f, 1.0f, 1.0f, false));
    // An int never stalls on a small range, and clamps.
    int count = 3;
    CHECK(ApplyRelativeInt(count, 1, 0, 4, 1.0f, false));
    CHECK(count == 4);
    ApplyRelativeInt(count, 5, 0, 4, 1.0f, false);
    CHECK(count == 4);
    ApplyRelativeInt(count, -9, 0, 4, 1.0f, false);
    CHECK(count == 0);
}

void EncoderSerializesAndOldFilesAreAbsolute() {
    // A file from before encoders has no "encoder" key and loads Absolute.
    const nlohmann::json old = {{"u_a", {{"channel", 1}, {"cc", 19}}}};
    MidiBindingTable loadedOld;
    LoadMidiBindingsFromJson(loadedOld, 1, old, {"u_a"});
    CHECK(loadedOld.Find(1, "u_a")->encoder == MidiEncoder::Absolute);
    // Absolute writes nothing new, so a saved absolute bind is still readable by an older build.
    CHECK(!MidiBindingsToJson(loadedOld, 1)["u_a"].contains("encoder"));

    MidiBindingTable table;
    table.AssignCc(1, "u_a", 1, 19, "A", MidiEncoder::RelativeSignedBit);
    table.AssignCc(1, "u_b", 1, 20, "B", MidiEncoder::RelativeTwosComplement);
    table.AssignPitchBend(1, "u_c", 3, "C");
    const nlohmann::json saved = MidiBindingsToJson(table, 1);
    CHECK(saved["u_a"]["encoder"] == "relative");
    CHECK(saved["u_c"]["pitchBend"] == 3);
    CHECK(!saved["u_c"].contains("cc"));
    MidiBindingTable back;
    LoadMidiBindingsFromJson(back, 1, saved, {"u_a", "u_b", "u_c"});
    CHECK(back.Find(1, "u_a")->encoder == MidiEncoder::RelativeSignedBit);
    CHECK(back.Find(1, "u_b")->encoder == MidiEncoder::RelativeTwosComplement);
    CHECK(back.Find(1, "u_c")->hasBend && back.Find(1, "u_c")->bendChannel == 3);
    CHECK(!back.Find(1, "u_c")->hasCc);
    // A bad encoder name is Absolute, not a lost bind.
    const nlohmann::json odd = {{"u_a", {{"channel", 1}, {"cc", 4}, {"encoder", 7}}}};
    MidiBindingTable oddTable;
    LoadMidiBindingsFromJson(oddTable, 1, odd, {"u_a"});
    CHECK(oddTable.Find(1, "u_a")->encoder == MidiEncoder::Absolute);
    // One number source per slider: a pitch bend replaces the CC.
    table.AssignPitchBend(1, "u_a", 2, "A");
    CHECK(!table.Find(1, "u_a")->hasCc && table.Find(1, "u_a")->hasBend);
}

void LearnPicksTheEncoder() {
    // 1 and 65 are the M-Vave knob. The bind starts relative, and the next messages are watched.
    MidiBindingTable table;
    MidiLearnSession session;
    session.Begin(1, "u_glow", "Glow", false);
    const MidiLearnOffer rel = session.OnEvent(CcEvent(1, 19, 65), table);
    CHECK(rel.committed && rel.encoder == MidiEncoder::RelativeSignedBit);
    CHECK(table.Find(1, "u_glow")->encoder == MidiEncoder::RelativeSignedBit);
    CHECK(session.Verifying());
    CHECK(rel.status.find("Relative") != std::string::npos);
    // More clicks of the same size keep it relative.
    CHECK(session.Observe(CcEvent(1, 19, 1), table).empty());
    CHECK(session.Observe(CcEvent(1, 19, 65), table).empty());
    CHECK(table.Find(1, "u_glow")->encoder == MidiEncoder::RelativeSignedBit);
    // Another CC is not this knob.
    CHECK(session.Observe(CcEvent(1, 20, 40), table).empty());
    CHECK(table.Find(1, "u_glow")->encoder == MidiEncoder::RelativeSignedBit);

    // An absolute fader that happened to start at 1 sweeps through the middle and flips back.
    MidiBindingTable fader;
    MidiLearnSession sweep;
    sweep.Begin(1, "u_f", "F", false);
    CHECK(sweep.OnEvent(CcEvent(1, 7, 1), fader).committed);
    CHECK(fader.Find(1, "u_f")->encoder == MidiEncoder::RelativeSignedBit);
    CHECK(!sweep.Observe(CcEvent(1, 7, 30), fader).empty());
    CHECK(fader.Find(1, "u_f")->encoder == MidiEncoder::Absolute);
    CHECK(!sweep.Verifying());

    // A mid value is Absolute from the start and is not watched.
    MidiBindingTable mid;
    MidiLearnSession direct;
    direct.Begin(1, "u_m", "M", false);
    CHECK(direct.OnEvent(CcEvent(1, 7, 64), mid).committed);
    CHECK(mid.Find(1, "u_m")->encoder == MidiEncoder::Absolute);
    CHECK(!direct.Verifying());

    // 1 then 127 is a two's complement knob.
    MidiBindingTable twos;
    MidiLearnSession twosSession;
    twosSession.Begin(1, "u_t", "T", false);
    twosSession.OnEvent(CcEvent(1, 9, 1), twos);
    CHECK(!twosSession.Observe(CcEvent(1, 9, 127), twos).empty());
    CHECK(twos.Find(1, "u_t")->encoder == MidiEncoder::RelativeTwosComplement);

    // A pitch bend fader binds by channel. A touch note does not take a number slider's bind.
    MidiBindingTable bendTable;
    MidiLearnSession bendSession;
    bendSession.Begin(1, "u_x", "X", false);
    CHECK(!bendSession.OnEvent(NoteEvent(1, 104, true), bendTable).committed);
    CHECK(bendSession.Listening());
    const MidiLearnOffer bound = bendSession.OnEvent(BendEvent(2, 9000), bendTable);
    CHECK(bound.committed);
    CHECK(bendTable.Find(1, "u_x")->hasBend && bendTable.Find(1, "u_x")->bendChannel == 2);
    CHECK(bound.status == "X bound to MIDI pitch bend 2:PB");
    // A checkbox still takes a note.
    MidiLearnSession boolSession;
    boolSession.Begin(1, "u_b", "B", true);
    CHECK(boolSession.OnEvent(NoteEvent(1, 36, true), bendTable).committed);
}

void PortNameKeepsIdentityWithoutTheAlsaNumber() {
    CHECK(StripMidiPortAddress("SINCO:SINCO SMC-Mixer-Private 24:0") == "SINCO:SINCO SMC-Mixer-Private");
    CHECK(StripMidiPortAddress("SINCO:SINCO SMC-Mixer-Master 24:1") == "SINCO:SINCO SMC-Mixer-Master");
    CHECK(StripMidiPortAddress("SINCO:SINCO SMC-Mixer-Private 24:0") != StripMidiPortAddress("SINCO:SINCO SMC-Mixer-Master 24:1"));
    CHECK(StripMidiPortAddress("No Number") == "No Number");
    CHECK(StripMidiPortAddress("Name 12:x") == "Name 12:x");
}

void TouchNotesAreSkippedButButtonsLearn() {
    // A number slider skips the Mackie fader touch notes 104..112 and takes any other note.
    MidiBindingTable table;
    MidiLearnSession session;
    session.Begin(1, "u_glow", "Glow", false);
    CHECK(!session.OnEvent(NoteEvent(1, 104, true), table).committed);
    CHECK(!session.OnEvent(NoteEvent(1, 112, true), table).committed);
    CHECK(session.Listening());
    CHECK(IsMidiTouchNote(104) && IsMidiTouchNote(112) && !IsMidiTouchNote(103) && !IsMidiTouchNote(113));
    CHECK(session.OnEvent(NoteEvent(1, 28, true), table).committed);
    CHECK(table.Find(1, "u_glow")->hasNote && table.Find(1, "u_glow")->note == 28);
    // A checkbox takes any note.
    MidiLearnSession boolSession;
    boolSession.Begin(1, "u_flag", "Flag", true);
    CHECK(boolSession.OnEvent(NoteEvent(1, 104, true), table).committed);

    // A button learn takes the next note-on, a touch note included, and ignores a release.
    MidiLearnSession button;
    button.BeginButton(1, "u_glow", "Glow", MidiButtonAction::SetMax);
    CHECK(button.ListeningForButton());
    CHECK(!button.OnEvent(NoteEvent(1, 28, false), table).committed);
    CHECK(!button.OnEvent(CcEvent(1, 19, 65), table).committed);
    const MidiLearnOffer offer = button.OnEvent(NoteEvent(1, 29, true), table);
    CHECK(offer.committed);
    CHECK(offer.status == "Glow: Set to max bound to MIDI 1:N29");
    CHECK(!button.Listening());
    CHECK(table.Find(1, "u_glow")->buttons[0].has && table.Find(1, "u_glow")->buttons[0].note == 29);
    // Each action is its own bind on the same slider.
    button.BeginButton(1, "u_glow", "Glow", MidiButtonAction::ToggleLock);
    CHECK(button.OnEvent(NoteEvent(1, 108, true), table).committed);
    CHECK(table.Find(1, "u_glow")->buttons[3].has && table.Find(1, "u_glow")->buttons[0].has);
    // The same note on another action moves there instead of firing twice.
    CHECK(table.AssignButton(1, "u_glow", MidiButtonAction::SetMin, 1, 29, "Glow"));
    CHECK(!table.Find(1, "u_glow")->buttons[0].has && table.Find(1, "u_glow")->buttons[1].has);
    CHECK(table.ClearButton(1, "u_glow", MidiButtonAction::SetMin));
    CHECK(!table.ClearButton(1, "u_glow", MidiButtonAction::SetMin));
}

void ButtonsFireOnPressOnly() {
    MidiBinding binding;
    binding.buttons[0] = MidiButtonBind{true, 1, 28};
    binding.buttons[2] = MidiButtonBind{true, 1, 30};
    // The press fires. A release, and a note-on with velocity 0, do not.
    CHECK(MidiButtonFor(binding, NoteEvent(1, 28, true)).value() == MidiButtonAction::SetMax);
    CHECK(MidiButtonFor(binding, NoteEvent(1, 30, true)).value() == MidiButtonAction::Reset);
    CHECK(!MidiButtonFor(binding, NoteEvent(1, 28, false)).has_value());
    MidiEvent zero = NoteEvent(1, 28, true);
    zero.value = 0;
    CHECK(!MidiButtonFires(zero));
    CHECK(!MidiButtonFor(binding, zero).has_value());
    CHECK(!MidiButtonFor(binding, NoteEvent(2, 28, true)).has_value());
    CHECK(!MidiButtonFor(binding, CcEvent(1, 28, 127)).has_value());
    // What Max and Min write is the slider's range ends, or the 0..1 default.
    CHECK(MapNormToFloat(1.0f, 0.2f, 3.0f) == 3.0f);
    CHECK(MapNormToFloat(0.0f, 0.2f, 3.0f) == 0.2f);
    CHECK(MapNormToInt(1.0f, 0, 100) == 100 && MapNormToInt(0.0f, 5, 100) == 5);
}

void ButtonBindsSaveAndOldFilesLoad() {
    MidiBindingTable table;
    table.AssignCc(1, "u_a", 1, 19, "A", MidiEncoder::RelativeSignedBit);
    table.AssignButton(1, "u_a", MidiButtonAction::SetMax, 1, 28, "A");
    table.AssignButton(1, "u_a", MidiButtonAction::ToggleLock, 1, 29, "A");
    table.AssignButton(1, "u_b", MidiButtonAction::Reset, 2, 5, "B"); // buttons only, no value bind
    const nlohmann::json saved = MidiBindingsToJson(table, 1);
    CHECK(saved["u_a"]["buttons"]["max"]["note"] == 28);
    CHECK(saved["u_a"]["buttons"]["lock"]["channel"] == 1);
    CHECK(!saved["u_a"]["buttons"].contains("min"));
    CHECK(saved["u_b"]["buttons"]["reset"]["channel"] == 2);
    CHECK(saved["u_a"]["cc"] == 19);

    MidiBindingTable back;
    LoadMidiBindingsFromJson(back, 1, saved, {"u_a", "u_b"});
    CHECK(back.Find(1, "u_a")->buttons[0].has && back.Find(1, "u_a")->buttons[0].note == 28);
    CHECK(back.Find(1, "u_a")->buttons[3].has);
    CHECK(back.Find(1, "u_a")->cc == 19);
    CHECK(back.Find(1, "u_b")->buttons[2].has && back.Find(1, "u_b")->buttons[2].channel == 2);
    CHECK(!back.Find(1, "u_b")->hasCc);

    // A file from before buttons has no key and loads with none. A bad button is skipped.
    const nlohmann::json old = {{"u_a", {{"channel", 1}, {"cc", 19}}}};
    MidiBindingTable oldTable;
    LoadMidiBindingsFromJson(oldTable, 1, old, {"u_a"});
    CHECK(oldTable.Find(1, "u_a")->hasCc);
    const std::optional<MidiBinding> oldBinding = oldTable.Find(1, "u_a");
    for (const MidiButtonBind& button : oldBinding->buttons)
        CHECK(!button.has);
    CHECK(!MidiBindingsToJson(oldTable, 1)["u_a"].contains("buttons"));
    const nlohmann::json bad = {{"u_a", {{"channel", 1}, {"cc", 3}, {"buttons", {{"max", {{"channel", 99}, {"note", 1}}}, {"min", 5}}}}}};
    MidiBindingTable badTable;
    LoadMidiBindingsFromJson(badTable, 1, bad, {"u_a"});
    CHECK(!badTable.Find(1, "u_a")->buttons[0].has && !badTable.Find(1, "u_a")->buttons[1].has);
    // Clearing the last button drops a buttons-only bind.
    back.ClearButton(1, "u_b", MidiButtonAction::Reset);
    CHECK(!back.Find(1, "u_b").has_value());
}

void LedMirrorSendsOnlyChanges() {
    MidiLedKey lock;
    lock.channel = 1;
    lock.number = 29;
    MidiLedKey record;
    record.channel = 1;
    record.number = 95;
    MidiLedMirror mirror;
    std::map<MidiLedKey, int> wanted{{lock, 0}, {record, 127}};
    // First update sends the full state, dark LEDs included.
    CHECK(mirror.Update(wanted).size() == 2);
    // Nothing changed, nothing sent.
    CHECK(mirror.Update(wanted).empty());
    CHECK(mirror.Update(wanted).empty());
    // One change sends one message.
    wanted[lock] = 127;
    const std::vector<MidiLedMessage> changed = mirror.Update(wanted);
    CHECK(changed.size() == 1 && changed[0].key == lock && changed[0].value == 127);
    // An LED no longer wanted goes dark once, and a dark one is simply forgotten.
    wanted.erase(lock);
    const std::vector<MidiLedMessage> gone = mirror.Update(wanted);
    CHECK(gone.size() == 1 && gone[0].key == lock && gone[0].value == 0);
    CHECK(mirror.Update(wanted).empty());
    // Forget resends everything wanted. AllOff darkens the lit ones and forgets.
    mirror.Forget();
    CHECK(mirror.Update(wanted).size() == 1);
    const std::vector<MidiLedMessage> off = mirror.AllOff();
    CHECK(off.size() == 1 && off[0].key == record && off[0].value == 0);
    CHECK(mirror.AllOff().empty());

    // Wire bytes: a lit note is 90 1D 7F.
    CHECK((MidiLedBytes(MidiLedMessage{lock, 127}) == std::array<unsigned char, 3>{0x90, 29, 127}));

    // A channel pressure meter is two bytes, D0 then (strip << 4 | level), and is sent again after ForgetMeters.
    const MidiLedMessage meter = MidiLedCandidateMessage(0, 2, true);
    CHECK(meter.key.pressure && MidiLedByteCount(meter) == 2 && MidiLedByteCount(MidiLedMessage{lock, 127}) == 3);
    CHECK(MidiLedBytes(meter)[0] == 0xD0 && MidiLedBytes(meter)[1] == 0x2C);
    std::map<MidiLedKey, int> meters{{meter.key, meter.value}, {lock, 127}};
    MidiLedMirror meterMirror;
    CHECK(meterMirror.Update(meters).size() == 2);
    meterMirror.ForgetMeters();
    const std::vector<MidiLedMessage> again = meterMirror.Update(meters);
    CHECK(again.size() == 1 && again[0].key.pressure);
}

void ReleaseOnLitLedReemitsTheLitMessage() {
    MidiLedKey lock;
    lock.channel = 1;
    lock.number = 28; // strip 5 select
    std::map<MidiLedKey, int> wanted{{lock, 127}};
    MidiLedMirror mirror;
    CHECK(mirror.Update(wanted).size() == 1);
    CHECK(mirror.Update(wanted).empty()); // change-only: nothing while nothing changed
    // The release arrives and the device turns its LED off itself. Forgetting the key makes the
    // next Update send the wanted lit message again.
    mirror.ForgetKey(lock);
    const std::vector<MidiLedMessage> again = mirror.Update(wanted);
    CHECK(again.size() == 1 && again[0].key == lock && again[0].value == 127);
    // A wanted dark state is sent again as dark.
    wanted[lock] = 0;
    CHECK(mirror.Update(wanted).size() == 1);
    mirror.ForgetKey(lock);
    const std::vector<MidiLedMessage> dark = mirror.Update(wanted);
    CHECK(dark.size() == 1 && dark[0].value == 0);
    // A note never sent and not wanted sends nothing.
    MidiLedKey other;
    other.number = 5;
    mirror.ForgetKey(other);
    CHECK(mirror.Update(wanted).empty());
}

void StripDetectionAndButtonNotes() {
    MidiBindingTable table;
    table.AssignPitchBend(1, "fader", 6, "Fader");
    table.AssignCc(1, "knob", 1, 20, "Knob", MidiEncoder::RelativeSignedBit);
    table.AssignCc(1, "other", 1, 30, "Other", MidiEncoder::Absolute);
    table.AssignPitchBend(1, "wide", 9, "Wide");
    CHECK(MidiStripFromBinding(*table.Find(1, "fader")) == 5);
    CHECK(MidiStripFromBinding(*table.Find(1, "knob")) == 4);
    CHECK(!MidiStripFromBinding(*table.Find(1, "other")).has_value());
    CHECK(!MidiStripFromBinding(*table.Find(1, "wide")).has_value());
    // M mute 16+n is max, S solo 8+n is min, R rec 0+n is reset, select 24+n is lock.
    CHECK(MidiStripButtonNote(MidiButtonAction::SetMax, 4) == 20 && MidiStripButtonNote(MidiButtonAction::SetMin, 4) == 12);
    CHECK(MidiStripButtonNote(MidiButtonAction::Reset, 4) == 4 && MidiStripButtonNote(MidiButtonAction::ToggleLock, 4) == 28);
}

void StripAutoBindAssignsWithoutStealing() {
    const auto none = [](int, int) { return false; };
    MidiBindingTable table;
    table.AssignCc(1, "knob", 1, 20, "Knob", MidiEncoder::RelativeSignedBit); // strip 5
    const MidiStripButtons result = table.AutoBindStrip(1, "knob", "Knob", none);
    CHECK(result.strip == 4 && !result.fader);
    for (int index = 0; index < kMidiButtonActionCount; ++index)
        CHECK(result.bound[index] && !result.skipped[index]);
    const std::optional<MidiBinding> bound = table.Find(1, "knob");
    CHECK(bound->buttons[static_cast<size_t>(MidiButtonAction::SetMax)].note == 20);
    CHECK(bound->buttons[static_cast<size_t>(MidiButtonAction::SetMin)].note == 12);
    CHECK(bound->buttons[static_cast<size_t>(MidiButtonAction::Reset)].note == 4);
    CHECK(bound->buttons[static_cast<size_t>(MidiButtonAction::ToggleLock)].note == 28);
    for (const MidiButtonBind& button : bound->buttons)
        CHECK(button.autoBound && button.channel == 1);
    CHECK(FormatMidiStripStatus(result) == "Strip 5: knob bound; M=max S=min R=reset Sel=lock");

    // A second slider on the same strip finds every note taken, and takes none.
    table.AssignPitchBend(1, "fader", 5, "Fader");
    const MidiStripButtons second = table.AutoBindStrip(1, "fader", "Fader", none);
    CHECK(second.strip == 4 && second.fader);
    for (int index = 0; index < kMidiButtonActionCount; ++index)
        CHECK(!second.bound[index] && second.skipped[index]);
    CHECK(FormatMidiStripStatus(second).find("skipped M S R Sel") != std::string::npos);
    CHECK(table.Find(1, "knob")->buttons[0].has);

    // An app bind (Play on note 4) is not taken, a manual button on the slider stays.
    MidiBindingTable other;
    other.AssignPitchBend(1, "fader", 1, "Fader"); // strip 1: notes 16, 8, 0, 24
    other.AssignButton(1, "fader", MidiButtonAction::SetMin, 1, 77, "Fader");
    const MidiStripButtons mixed = other.AutoBindStrip(1, "fader", "Fader", [](int channel, int note) { return channel == 1 && note == 0; });
    CHECK(mixed.kept[static_cast<size_t>(MidiButtonAction::SetMin)] && !mixed.bound[static_cast<size_t>(MidiButtonAction::SetMin)]);
    CHECK(mixed.skipped[static_cast<size_t>(MidiButtonAction::Reset)]);
    CHECK(mixed.bound[static_cast<size_t>(MidiButtonAction::SetMax)] && mixed.bound[static_cast<size_t>(MidiButtonAction::ToggleLock)]);
    const std::optional<MidiBinding> kept = other.Find(1, "fader");
    CHECK(kept->buttons[static_cast<size_t>(MidiButtonAction::SetMin)].note == 77 && !kept->buttons[static_cast<size_t>(MidiButtonAction::SetMin)].autoBound);

    // A rebind to a control that is not on a strip drops the stale auto buttons but keeps the manual one.
    other.AssignCc(1, "fader", 1, 40, "Fader", MidiEncoder::Absolute);
    const MidiStripButtons gone = other.AutoBindStrip(1, "fader", "Fader", none);
    CHECK(gone.strip == -1);
    const std::optional<MidiBinding> after = other.Find(1, "fader");
    CHECK(after->buttons[static_cast<size_t>(MidiButtonAction::SetMin)].has && !after->buttons[static_cast<size_t>(MidiButtonAction::SetMax)].has);

    // Clearing the slider's bind removes its auto buttons, and they free their notes.
    table.Clear(1, "knob");
    CHECK(!table.Find(1, "knob").has_value());
    CHECK(!table.NoteInUse(1, 1, 20, ""));
}

void StripAutoFlagSavesAndOldFilesLoad() {
    MidiBindingTable table;
    table.AssignCc(1, "knob", 1, 17, "Knob", MidiEncoder::Absolute);
    table.AutoBindStrip(1, "knob", "Knob", [](int, int) { return false; });
    table.AssignButton(1, "knob", MidiButtonAction::SetMin, 3, 50, "Knob"); // manual replaces the auto min
    const nlohmann::json saved = MidiBindingsToJson(table, 1);
    CHECK(saved["knob"]["buttons"]["max"]["auto"] == true);
    CHECK(!saved["knob"]["buttons"]["min"].contains("auto"));
    MidiBindingTable back;
    LoadMidiBindingsFromJson(back, 1, saved, {"knob"});
    const std::optional<MidiBinding> loaded = back.Find(1, "knob");
    CHECK(loaded->buttons[static_cast<size_t>(MidiButtonAction::SetMax)].autoBound);
    CHECK(!loaded->buttons[static_cast<size_t>(MidiButtonAction::SetMin)].autoBound);
    back.ClearAutoButtons(1, "knob");
    const std::optional<MidiBinding> cleared = back.Find(1, "knob");
    CHECK(!cleared->buttons[static_cast<size_t>(MidiButtonAction::SetMax)].has && cleared->buttons[static_cast<size_t>(MidiButtonAction::SetMin)].has);
}

void LedCandidatesBuildTheRightBytes() {
    CHECK(kMidiLedCandidateCount == 14 && kMidiLedCandidateDefault == 0);
    CHECK(MidiLedCandidateLabel(0, 0) == "Channel pressure meter D0 0C");
    CHECK(MidiLedCandidateLabel(1, 0) == "Channel pressure meter D0 0E");
    const MidiLedMessage ring = MidiLedCandidateMessage(3, 2, true); // V-Pot ring 0x06 on strip 3
    CHECK((MidiLedBytes(ring) == std::array<unsigned char, 3>{0xB0, 0x32, 0x06}));
    CHECK(MidiLedCandidateMessage(3, 2, false).value == 0);
    const MidiLedMessage select = MidiLedCandidateMessage(9, 4, true); // select note 24 + 4
    CHECK((MidiLedBytes(select) == std::array<unsigned char, 3>{0x90, 28, 127}));
    CHECK(!MidiLedCandidateMessage(14, 0, true).key.cc && MidiLedCandidateMessage(14, 0, true).value == 0);
    CHECK(MidiLedCandidateLabel(14, 0).empty() && MidiLedCandidateLabel(-1, 0).empty());
    for (int index = 0; index < kMidiLedCandidateCount; ++index)
        CHECK(!MidiLedCandidateLabel(index, 7).empty());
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
    PitchBendParsesAndMaps();
    RelativeDecodeAndApply();
    EncoderSerializesAndOldFilesAreAbsolute();
    LearnPicksTheEncoder();
    PortNameKeepsIdentityWithoutTheAlsaNumber();
    TouchNotesAreSkippedButButtonsLearn();
    ButtonsFireOnPressOnly();
    ButtonBindsSaveAndOldFilesLoad();
    ReleaseOnLitLedReemitsTheLitMessage();
    StripDetectionAndButtonNotes();
    StripAutoBindAssignsWithoutStealing();
    StripAutoFlagSavesAndOldFilesLoad();
    LedCandidatesBuildTheRightBytes();
    LedMirrorSendsOnlyChanges();
}
