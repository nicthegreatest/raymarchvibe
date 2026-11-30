#include "check.h"

#include "SceneDocument.h"
#include "ShaderStateIO.h"
#include "SliderKeybinds.h"

#include <cmath>
#include <string>
#include <vector>

namespace {

bool Near(float actual, float expected) {
    return std::fabs(actual - expected) < 0.0001f;
}

void BindTwoKeysAndCancel() {
    SliderKeybindTable table;
    BindSession session;
    CHECK(session.Begin(1, "u_speed", "Warp Speed") == "Press the down key for Warp Speed, or Esc to cancel");
    CHECK(session.Phase() == BindPhase::ListeningDown);

    const BindOffer down = session.OnKeyPress('Q', table);
    CHECK(down.consumed);
    CHECK(!down.committed);
    CHECK(session.Phase() == BindPhase::ListeningUp);
    CHECK(session.PendingDown() == 'Q');
    CHECK(down.status == "Press the up key for Warp Speed (down is Q), or Esc to cancel");

    const BindOffer up = session.OnKeyPress('E', table);
    CHECK(up.committed);
    CHECK(session.Phase() == BindPhase::Idle);
    const std::optional<SliderKeyPair> pair = table.Find(1, "u_speed");
    CHECK(pair.has_value());
    CHECK(pair->down == 'Q');
    CHECK(pair->up == 'E');
    CHECK(up.status == "Warp Speed bound to Q / E");

    BindSession cancelled;
    SliderKeybindTable fresh;
    cancelled.Begin(1, "u_gain", "Gain");
    cancelled.OnKeyPress('R', fresh);
    const BindOffer escape = cancelled.OnKeyPress(kBindKeyEscape, fresh);
    CHECK(escape.cancelled);
    CHECK(cancelled.Phase() == BindPhase::Idle);
    CHECK(!fresh.Find(1, "u_gain").has_value());

    BindSession same;
    same.Begin(1, "u_gain", "Gain");
    same.OnKeyPress('T', fresh);
    const BindOffer twice = same.OnKeyPress('t', fresh);
    CHECK(!twice.committed);
    CHECK(same.Phase() == BindPhase::ListeningUp);
    CHECK(twice.status == "A slider needs two different keys");
    CHECK(!fresh.Find(1, "u_gain").has_value());
    const BindOffer escapeUp = same.OnKeyPress(kBindKeyEscape, fresh);
    CHECK(escapeUp.cancelled);
    CHECK(!fresh.Find(1, "u_gain").has_value());
}

void SuggestedPairsSkipClashesThenRunOut() {
    SliderKeybindTable table;
    const std::optional<KeyPair> first = NextSuggestedPair(table, 1);
    CHECK(first.has_value());
    CHECK(first->down == 'Q');
    CHECK(first->up == 'E');
    CHECK(table.Assign(1, "u_a", first->down, first->up, "A"));

    const std::optional<KeyPair> second = NextSuggestedPair(table, 1);
    CHECK(second.has_value());
    CHECK(second->down == 'R');
    CHECK(second->up == 'F');
    CHECK(table.Assign(1, "u_b", second->down, second->up, "B"));

    // T is taken by a custom pair, so T/G is not offered. Y/H is the next free pair.
    CHECK(table.Assign(1, "u_custom", 'T', 'Z', "Custom"));
    const std::optional<KeyPair> skipped = NextSuggestedPair(table, 1);
    CHECK(skipped.has_value());
    CHECK(skipped->down == 'Y');
    CHECK(skipped->up == 'H');
    CHECK(table.Assign(1, "u_c", skipped->down, skipped->up, "C"));
    CHECK(table.Assign(1, "u_d", 'U', 'J', "D"));

    CHECK(!NextSuggestedPair(table, 1).has_value());

    BindSession session;
    CHECK(session.UseNextPair(1, "u_more", "More", table) == "The suggested pairs are already in use");
    CHECK(!table.Find(1, "u_more").has_value());
    CHECK(session.Phase() == BindPhase::Idle);

    // Another node still has the full set available.
    const std::optional<KeyPair> otherNode = NextSuggestedPair(table, 2);
    CHECK(otherNode.has_value());
    CHECK(otherNode->down == 'Q');
    CHECK(otherNode->up == 'E');

    SliderKeybindTable empty;
    BindSession quick;
    CHECK(quick.UseNextPair(3, "u_speed", "Warp Speed", empty) == "Warp Speed bound to Q / E");
    CHECK(empty.Find(3, "u_speed")->down == 'Q');
    CHECK(empty.Find(3, "u_speed")->up == 'E');
    CHECK(quick.UseNextPair(3, "u_gain", "Gain", empty) == "Gain bound to R / F");
    CHECK(quick.Phase() == BindPhase::Idle);
}

void ClashesStayOnTheCurrentStep() {
    CHECK(IsReservedBindKey('W'));
    CHECK(IsReservedBindKey('w'));
    CHECK(IsReservedBindKey('A'));
    CHECK(IsReservedBindKey('s'));
    CHECK(IsReservedBindKey('D'));
    CHECK(IsReservedBindKey(kBindKeySpace));
    CHECK(IsReservedBindKey(kBindKeyF2));
    CHECK(IsReservedBindKey(kBindKeyEscape));
    CHECK(IsReservedBindKey(kBindKeyF7));
    CHECK(IsReservedBindKey(kBindKeyF11));
    CHECK(IsReservedBindKey(kBindKeyF12));
    CHECK(IsReservedBindKey(kBindKeyLeftShift));
    CHECK(IsReservedBindKey(kBindKeyRightControl));
    CHECK(!IsReservedBindKey('Q'));
    CHECK(!IsReservedBindKey('E'));
    CHECK(!IsReservedBindKey(kBindKeyF1 + 7)); // F8 stays free

    CHECK(ReservedKeyMessage('W') == "W is reserved for the camera");
    CHECK(ReservedKeyMessage('a') == "A is reserved for the camera");
    CHECK(ReservedKeyMessage(kBindKeySpace) == "Space is reserved");
    CHECK(ReservedKeyMessage(kBindKeyF2) == "F2 is reserved");
    CHECK(ReservedKeyMessage(kBindKeyEscape) == "Escape is reserved");

    SliderKeybindTable table;
    CHECK(table.Assign(1, "u_warp", 'Q', 'E', "Warp Speed"));

    BindSession session;
    session.Begin(1, "u_other", "Other");
    const BindOffer clash = session.OnKeyPress('q', table);
    CHECK(session.Phase() == BindPhase::ListeningDown);
    CHECK(clash.status == "Q is already bound to Warp Speed");
    CHECK(!table.Find(1, "u_other").has_value());

    const BindOffer camera = session.OnKeyPress('W', table);
    CHECK(session.Phase() == BindPhase::ListeningDown);
    CHECK(camera.status == "W is reserved for the camera");
    const BindOffer space = session.OnKeyPress(kBindKeySpace, table);
    CHECK(space.status == "Space is reserved");
    CHECK(session.Phase() == BindPhase::ListeningDown);
    const BindOffer f2 = session.OnKeyPress(kBindKeyF2, table);
    CHECK(f2.status == "F2 is reserved");
    CHECK(session.Phase() == BindPhase::ListeningDown);

    // The same key on a different node is allowed.
    session.Cancel();
    session.Begin(2, "u_other", "Other");
    CHECK(session.OnKeyPress('Q', table).status == "Press the up key for Other (down is Q), or Esc to cancel");
    CHECK(session.Phase() == BindPhase::ListeningUp);
    const BindOffer committed = session.OnKeyPress('E', table);
    CHECK(committed.committed);
    CHECK(table.Find(2, "u_other")->down == 'Q');
    CHECK(table.Find(2, "u_other")->up == 'E');
    CHECK(table.Find(1, "u_warp")->down == 'Q');

    // Rebinding the same slider frees its old keys before the clash check.
    session.Begin(1, "u_warp", "Warp Speed");
    CHECK(session.Phase() == BindPhase::ListeningDown);
    CHECK(session.OnKeyPress('Q', table).status.find("already bound") == std::string::npos);
    CHECK(session.Phase() == BindPhase::ListeningUp);
    CHECK(session.OnKeyPress('R', table).committed);
    CHECK(table.Find(1, "u_warp")->down == 'Q');
    CHECK(table.Find(1, "u_warp")->up == 'R');

    session.Begin(1, "u_free", "Free");
    const BindOffer freed = session.OnKeyPress('E', table);
    CHECK(session.Phase() == BindPhase::ListeningUp);
    CHECK(freed.status.find("already bound") == std::string::npos);
    session.Cancel();
    CHECK(!table.Find(1, "u_free").has_value());
    CHECK(table.Find(1, "u_warp")->up == 'R');
}

void FloatRampFollowsTheRangeAndModifiers() {
    CHECK(kRampFullRangeSeconds == 3.0f);
    CHECK(kRampShiftDivisor == 10.0f);
    CHECK(kRampCtrlMultiplier == 4.0f);

    const float minValue = 0.0f;
    const float maxValue = 1.0f;
    const float dt = 0.5f;
    const float span = maxValue - minValue;
    const float expected = span / kRampFullRangeSeconds * dt;

    const FloatRamp plain = RampFloat(0.0f, minValue, maxValue, NudgeModifier::None, 1, dt, false, false);
    CHECK(plain.changed);
    CHECK(Near(plain.value, expected));

    const FloatRamp down = RampFloat(1.0f, minValue, maxValue, NudgeModifier::None, -1, dt, false, false);
    CHECK(Near(down.value, 1.0f - expected));

    const FloatRamp shift = RampFloat(0.0f, minValue, maxValue, NudgeModifier::Shift, 1, dt, false, false);
    CHECK(Near(shift.value, expected / kRampShiftDivisor));

    const FloatRamp ctrl = RampFloat(0.0f, minValue, maxValue, NudgeModifier::Ctrl, 1, dt, false, false);
    CHECK(Near(ctrl.value, expected * kRampCtrlMultiplier));

    CHECK(NudgeModifierFromKeys(true, true) == NudgeModifier::Ctrl);
    const FloatRamp both = RampFloat(0.0f, minValue, maxValue, NudgeModifierFromKeys(true, true), 1, dt, false, false);
    CHECK(Near(both.value, expected * kRampCtrlMultiplier));

    const FloatRamp full = RampFloat(0.0f, minValue, maxValue, NudgeModifier::None, 1, kRampFullRangeSeconds, false, false);
    CHECK(Near(full.value, maxValue));
    const FloatRamp past = RampFloat(0.5f, minValue, maxValue, NudgeModifier::Ctrl, 1, kRampFullRangeSeconds, false, false);
    CHECK(Near(past.value, maxValue));
    const FloatRamp under = RampFloat(0.0f, minValue, maxValue, NudgeModifier::None, -1, kRampFullRangeSeconds, false, false);
    CHECK(Near(under.value, minValue));

    const FloatRamp locked = RampFloat(0.25f, minValue, maxValue, NudgeModifier::None, 1, dt, true, false);
    CHECK(!locked.changed);
    CHECK(Near(locked.value, 0.25f));
    const FloatRamp typing = RampFloat(0.25f, minValue, maxValue, NudgeModifier::None, 1, dt, false, true);
    CHECK(!typing.changed);
    CHECK(Near(typing.value, 0.25f));

    const FloatRamp inverted = RampFloat(0.25f, 1.0f, 0.0f, NudgeModifier::None, 1, dt, false, false);
    CHECK(Near(inverted.value, 0.25f));
}

void IntRampStepsAndClamps() {
    CHECK(kIntRampCtrlStep == 10);
    const int minValue = 0;
    const int maxValue = 100;
    const float span = static_cast<float>(maxValue - minValue);
    const float interval = kRampFullRangeSeconds / span;

    const IntRamp one = RampInt(0, minValue, maxValue, NudgeModifier::None, 1, interval * 1.01f, 0.0f, false, false);
    CHECK(one.value == 1);

    const IntRamp early = RampInt(0, minValue, maxValue, NudgeModifier::None, 1, interval * 0.5f, 0.0f, false, false);
    CHECK(early.value == 0);
    CHECK(early.accumulated > 0.0f);
    const IntRamp carried = RampInt(early.value, minValue, maxValue, NudgeModifier::None, 1, interval * 0.6f, early.accumulated, false, false);
    CHECK(carried.value == 1);

    const float halfSecond = 0.5f;
    const int halfSteps = static_cast<int>(std::floor(static_cast<double>(halfSecond) / static_cast<double>(interval)));
    const IntRamp half = RampInt(0, minValue, maxValue, NudgeModifier::None, 1, halfSecond, 0.0f, false, false);
    CHECK(half.value == halfSteps);
    CHECK(halfSteps > 1);

    const IntRamp ctrl = RampInt(0, minValue, maxValue, NudgeModifier::Ctrl, 1, interval * 1.01f, 0.0f, false, false);
    CHECK(ctrl.value == kIntRampCtrlStep);

    const float slow = interval * kRampShiftDivisor;
    const IntRamp shiftEarly = RampInt(0, minValue, maxValue, NudgeModifier::Shift, 1, slow * 0.5f, 0.0f, false, false);
    CHECK(shiftEarly.value == 0);
    const IntRamp shiftDone = RampInt(0, minValue, maxValue, NudgeModifier::Shift, 1, slow * 1.01f, 0.0f, false, false);
    CHECK(shiftDone.value == 1);

    const IntRamp both = RampInt(0, minValue, maxValue, NudgeModifierFromKeys(true, true), 1, interval * 1.01f, 0.0f, false, false);
    CHECK(both.value == kIntRampCtrlStep);

    const IntRamp clampUp = RampInt(95, minValue, maxValue, NudgeModifier::Ctrl, 1, interval * 1.01f, 0.0f, false, false);
    CHECK(clampUp.value == 100);
    CHECK(Near(clampUp.accumulated, 0.0f));
    const IntRamp clampDown = RampInt(3, minValue, maxValue, NudgeModifier::Ctrl, -1, interval * 1.01f, 0.0f, false, false);
    CHECK(clampDown.value == 0);

    const IntRamp locked = RampInt(10, minValue, maxValue, NudgeModifier::None, 1, interval * 5.0f, 0.25f, true, false);
    CHECK(locked.value == 10);
    CHECK(Near(locked.accumulated, 0.25f));
    const IntRamp typing = RampInt(10, minValue, maxValue, NudgeModifier::None, 1, interval * 5.0f, 0.25f, false, true);
    CHECK(typing.value == 10);
    CHECK(Near(typing.accumulated, 0.25f));
}

void VecComponentAndBoolPress() {
    const float dt = 0.5f;
    const float expected = (1.0f - 0.0f) / kRampFullRangeSeconds * dt;
    float values[3] = {0.0f, 0.5f, 1.0f};
    const ComponentRamp one = RampFloatComponents(values, 3, 0, 0.0f, 1.0f, NudgeModifier::None, 1, dt, false, false);
    CHECK(one.changed);
    CHECK(Near(values[0], expected));
    CHECK(Near(values[1], 0.5f));
    CHECK(Near(values[2], 1.0f));

    float all[2] = {0.0f, 0.0f};
    RampFloatComponents(all, 2, -1, 0.0f, 1.0f, NudgeModifier::None, 1, dt, false, false);
    CHECK(Near(all[0], expected));
    CHECK(Near(all[1], expected));

    float blocked[1] = {0.2f};
    const ComponentRamp locked = RampFloatComponents(blocked, 1, 0, 0.0f, 1.0f, NudgeModifier::None, 1, dt, true, false);
    CHECK(!locked.changed);
    CHECK(Near(blocked[0], 0.2f));
    const ComponentRamp typing = RampFloatComponents(blocked, 1, 0, 0.0f, 1.0f, NudgeModifier::None, 1, dt, false, true);
    CHECK(!typing.changed);

    CHECK(RampComponentToUse(false, -1) == 0);
    CHECK(RampComponentToUse(true, -1) == -1);
    CHECK(RampComponentToUse(true, 2) == 2);

    CHECK(ApplyBoolPress(true, BoolKeyPress::Down) == false);
    CHECK(ApplyBoolPress(false, BoolKeyPress::Up) == true);
    CHECK(ApplyBoolPress(false, BoolKeyPress::Down) == false);
    CHECK(ApplyBoolPress(true, BoolKeyPress::None) == true);
    CHECK(ApplyBoolPress(false, BoolKeyPress::Both) == true);
}

void KeybindsJsonRoundTrip() {
    SliderKeybindTable table;
    CHECK(table.Assign(4, "u_speed", 'q', 'e', "Warp Speed"));
    CHECK(table.Find(4, "u_speed")->down == 'Q');
    CHECK(table.Assign(4, "u_gain", 'R', 'F', "Gain"));
    table.Retain(4, {"u_speed", "u_gain"});
    CHECK(table.Find(4, "u_speed").has_value());

    const nlohmann::json saved = KeybindsToJson(table, 4);
    CHECK(saved["u_speed"]["down"] == "Q");
    CHECK(saved["u_speed"]["up"] == "E");
    CHECK(saved["u_gain"]["down"] == "R");

    SliderKeybindTable loaded;
    LoadKeybindsFromJson(loaded, 9, saved, {"u_speed", "u_gain"});
    CHECK(loaded.Find(9, "u_speed")->down == 'Q');
    CHECK(loaded.Find(9, "u_speed")->up == 'E');
    CHECK(loaded.Find(9, "u_gain")->up == 'F');
    CHECK(!loaded.Find(4, "u_speed").has_value());

    nlohmann::json withUnknown = saved;
    withUnknown["u_missing"] = {{"down", "T"}, {"up", "G"}};
    withUnknown["u_bad"] = "nope";
    withUnknown["u_reserved"] = {{"down", "W"}, {"up", "J"}};
    withUnknown["u_same"] = {{"down", "Y"}, {"up", "Y"}};
    withUnknown["u_number"] = {{"down", 81}, {"up", "H"}};
    SliderKeybindTable filtered;
    LoadKeybindsFromJson(filtered, 4, withUnknown, {"u_speed", "u_gain"});
    CHECK(filtered.Find(4, "u_speed")->down == 'Q');
    CHECK(filtered.Find(4, "u_gain")->down == 'R');
    CHECK(!filtered.Find(4, "u_missing").has_value());

    SliderKeybindTable rejected;
    LoadKeybindsFromJson(rejected, 4, withUnknown, {"u_bad", "u_reserved", "u_same", "u_number"});
    CHECK(!rejected.Find(4, "u_bad").has_value());
    CHECK(!rejected.Find(4, "u_reserved").has_value());
    CHECK(!rejected.Find(4, "u_same").has_value());
    CHECK(!rejected.Find(4, "u_number").has_value());

    // A later entry that reuses a key already loaded on this node is ignored.
    SliderKeybindTable firstWins;
    CHECK(firstWins.Assign(1, "u_speed", 'Q', 'E', "Warp Speed"));
    const nlohmann::json overlap = {{"u_gain", {{"down", "Q"}, {"up", "R"}}}};
    LoadKeybindsFromJson(firstWins, 1, overlap, {"u_gain"});
    CHECK(firstWins.Find(1, "u_speed")->down == 'Q');
    CHECK(!firstWins.Find(1, "u_gain").has_value());

    nlohmann::json effect = {{"type", "ShaderEffect"}, {"id", 1}};
    SliderKeybindTable absent;
    absent.Assign(1, "u_keep", 'T', 'G', "Keep");
    LoadKeybindsFromEffectJson(absent, 1, effect, {"u_speed", "u_keep"});
    CHECK(absent.Find(1, "u_keep").has_value());
    CHECK(!absent.Find(1, "u_speed").has_value());

    effect["keybinds"] = "nope";
    LoadKeybindsFromEffectJson(absent, 1, effect, {"u_speed"});
    CHECK(!absent.Find(1, "u_speed").has_value());

    effect["keybinds"] = saved;
    LoadKeybindsFromEffectJson(absent, 1, effect, {"u_speed"});
    CHECK(absent.Find(1, "u_speed")->up == 'E');
    CHECK(!absent.Find(1, "u_gain").has_value());

    nlohmann::json scene = {
        {"effects", nlohmann::json::array({
            {
                {"type", "ShaderEffect"},
                {"id", 1},
                {"control_state", {{"u_speed", {{"type", "float"}, {"value", 0.25}}}}},
                {"keybinds", {{"u_speed", {{"down", "Q"}, {"up", "E"}}}}}
            }
        })}
    };
    const ParseResult parsed = ParseSceneText(scene.dump(), [](const std::string&) { return true; });
    CHECK(parsed.ok);
    CHECK(parsed.document.nodes.size() == 1);
    CHECK(parsed.document.nodes[0].raw["keybinds"]["u_speed"]["down"] == "Q");
    CHECK(parsed.document.nodes[0].raw["control_state"]["u_speed"]["value"] == 0.25);

    std::string error;
    CHECK(ValidateOptionalShaderFields(scene["effects"][0], error));
    const LoadedShaderFields fields = ReadShaderFields(scene["effects"][0]);
    CHECK(fields.ok);
    CHECK(fields.hasControlState);
    CHECK(fields.controls.size() == 1);
    CHECK(fields.controls[0].name == "u_speed");
    CHECK(Near(fields.controls[0].fValue, 0.25f));

    nlohmann::json bare = {{"effects", nlohmann::json::array({
        {{"type", "ShaderEffect"}, {"id", 2}}
    })}};
    const ParseResult noBinds = ParseSceneText(bare.dump(), [](const std::string&) { return true; });
    CHECK(noBinds.ok);
    CHECK(!noBinds.document.nodes[0].raw.contains("keybinds"));

    nlohmann::json weird = bare;
    weird["effects"][0]["keybinds"] = nlohmann::json::array();
    CHECK(ParseSceneText(weird.dump(), [](const std::string&) { return true; }).ok);

    const LoadedShaderFields bareFields = ReadShaderFields(bare["effects"][0]);
    CHECK(bareFields.ok);
    CHECK(!bareFields.hasControlState);
}

} // namespace

void TestSliderKeybinds() {
    BindTwoKeysAndCancel();
    SuggestedPairsSkipClashesThenRunOut();
    ClashesStayOnTheCurrentStep();
    FloatRampFollowsTheRangeAndModifiers();
    IntRampStepsAndClamps();
    VecComponentAndBoolPress();
    KeybindsJsonRoundTrip();
}
