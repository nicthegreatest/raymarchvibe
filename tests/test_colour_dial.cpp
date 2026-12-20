#include "check.h"

#include "ColourDial.h"
#include "MidiMap.h"

#include <cmath>
#include <string>

namespace {

bool Near(float actual, float expected, float tolerance = 1e-4f) {
    return std::fabs(actual - expected) < tolerance;
}

bool NearRgb(const ColourRgb& a, const ColourRgb& b, float tolerance = 1e-4f) {
    return Near(a[0], b[0], tolerance) && Near(a[1], b[1], tolerance) && Near(a[2], b[2], tolerance);
}

void HueWrapsWithRelativeSteps() {
    CHECK(Near(WrapHueDegrees(361.0f), 1.0f));
    CHECK(Near(WrapHueDegrees(-1.0f), 359.0f));
    CHECK(WrapHueDegrees(360.0f) == 0.0f);
    ColourDialState state = ColourDialFromRgb({1.0f, 0.0f, 0.0f}, 0.0f);
    state.hue = 359.0f;
    ColourDialAddHue(state, 2.0f); // 359 + 2 -> 1
    CHECK(Near(state.hue, 1.0f));
    ColourDialAddHue(state, -2.0f); // and back round the other way: 1 - 2 -> 359
    CHECK(Near(state.hue, 359.0f));
    // An absolute knob covers the whole wheel: 0 and 1 are both red, 0.5 is cyan.
    ColourDialSetHueNorm(state, 0.5f);
    CHECK(Near(state.hue, 180.0f));
    CHECK(NearRgb(ColourDialToRgb(state), {0.0f, 1.0f, 1.0f}));
    ColourDialSetHueNorm(state, 1.0f);
    CHECK(Near(state.hue, 0.0f));
    // A relative hue step is a hundredth of the wheel at sensitivity 1.
    CHECK(Near(MidiRelativeDelta(1, 0.0f, 360.0f, 1.0f), 3.6f));
}

void BrightnessIsOneAxisAndHueSurvives() {
    ColourDialState state = ColourDialFromRgb({0.0f, 0.0f, 1.0f}, 0.0f); // pure blue
    CHECK(Near(state.hue, 240.0f) && Near(state.brightness, 0.5f));
    CHECK(NearRgb(ColourDialSetBrightness(state, 0.5f), {0.0f, 0.0f, 1.0f})); // the pure colour
    CHECK(NearRgb(ColourDialSetBrightness(state, 0.0f), {0.0f, 0.0f, 0.0f}));  // black
    CHECK(NearRgb(ColourDialSetBrightness(state, 1.0f), {1.0f, 1.0f, 1.0f}));  // white
    CHECK(NearRgb(ColourDialSetBrightness(state, 0.25f), {0.0f, 0.0f, 0.5f}));
    // Hue survives black and white: the stored RGB has none, the state does.
    ColourDialSetBrightness(state, 0.0f);
    ColourDialAddHue(state, 120.0f); // black stays black, but the hue moves to 0 (red)
    CHECK(Near(state.hue, 0.0f));
    const ColourRgb back = ColourDialSetBrightness(state, 0.5f);
    CHECK(NearRgb(back, {1.0f, 0.0f, 0.0f}));
    // The state is still in step with the RGB it made, so it is not re-read, and hue is kept.
    ColourDialSetBrightness(state, 1.0f);
    CHECK(!SyncColourDial(state, {1.0f, 1.0f, 1.0f}));
    CHECK(Near(state.hue, 0.0f));
    // A colour changed elsewhere is read afresh, but a grey or black keeps the last hue.
    CHECK(SyncColourDial(state, {0.0f, 0.5f, 0.0f}));
    CHECK(Near(state.hue, 120.0f) && Near(state.brightness, 0.25f));
    CHECK(SyncColourDial(state, {0.0f, 0.0f, 0.0f}));
    CHECK(Near(state.hue, 120.0f));
    // Saturation 0 is grey, and clamps.
    ColourDialSetSaturation(state, 0.0f);
    ColourDialSetBrightness(state, 0.5f);
    CHECK(NearRgb(ColourDialToRgb(state), {1.0f, 1.0f, 1.0f}));
    ColourDialAddSaturation(state, 5.0f);
    CHECK(state.saturation == 1.0f);
}

void HarmonyCyclesAndWraps() {
    CHECK(CycleIndex(0, 1, 6) == 1);
    CHECK(CycleIndex(5, 1, 6) == 0);  // next wraps to the first
    CHECK(CycleIndex(0, -1, 6) == 5); // previous wraps to the last
    CHECK(CycleIndex(3, -1, 6) == 2);
    CHECK(CycleIndex(2, 1, 0) == 0);
}

void OklchEndpointsAndShortestHue() {
    const ColourRgb red = {1.0f, 0.0f, 0.0f};
    const ColourRgb blue = {0.0f, 0.0f, 1.0f};
    CHECK(BlendOklch(red, blue, 0.0f) == red);
    CHECK(BlendOklch(red, blue, 1.0f) == blue);
    // The round trip keeps a colour.
    const ColourRgb orange = {0.9f, 0.5f, 0.1f};
    CHECK(NearRgb(OklchToRgb(RgbToOklch(orange)), orange, 1e-3f));
    // Shortest hue: a colour at hue ~350 and one at ~10 meet near 0 (a red-ish pink), not round at 180.
    Oklch low = RgbToOklch(red);
    Oklch a = low;
    a.hue = 350.0f;
    Oklch b = low;
    b.hue = 10.0f;
    const Oklch mid = RgbToOklch(BlendOklch(OklchToRgb(a), OklchToRgb(b), 0.5f));
    const float away = std::fabs(std::fmod(mid.hue + 180.0f, 360.0f) - 180.0f); // distance from hue 0
    CHECK(away < 15.0f);
    // A glide step moves toward the target, and snaps when tau is 0 or the step is tiny.
    const ColourRgb step = StepColourGlide(red, blue, 0.1f, 1.0f);
    CHECK(step != red && step != blue);
    CHECK(StepColourGlide(red, blue, 0.1f, 0.0f) == blue);
    CHECK(StepColourGlide(red, {1.0f, 0.0f, 0.00001f}, 0.1f, 1.0f) == (ColourRgb{1.0f, 0.0f, 0.00001f}));
    // A grey has no hue, so it takes the other colour's: no hue swing at the start.
    const ColourRgb nearGrey = BlendOklch({0.5f, 0.5f, 0.5f}, blue, 0.1f);
    CHECK(nearGrey[2] > nearGrey[0] && nearGrey[2] > nearGrey[1]);
}

void ColourStripAutoBindPicksDialsAndActions() {
    const auto none = [](int, int) { return false; };
    // A palette learned from strip 8's knob (CC 23): hue stays on the knob, the fader (pitch bend ch 8) is brightness.
    MidiBindingTable table;
    table.AssignCc(1, "u_col", 1, 23, "Deep Space", MidiEncoder::RelativeSignedBit);
    const MidiStripButtons result = table.AutoBindColourStrip(1, "u_col", "Deep Space", true, none, none);
    CHECK(result.strip == 7 && result.colour && result.palette && result.brightBound && !result.hueOnFader);
    const std::optional<MidiBinding> hue = table.Find(1, "u_col");
    CHECK(hue->hasCc && hue->cc == 23);
    const std::optional<MidiBinding> bright = table.Find(1, MidiColourDialUniform("u_col", MidiColourDial::Brightness));
    CHECK(bright->hasBend && bright->bendChannel == 8 && bright->autoDial);
    // M, S, R, Sel on strip 8: notes 23 (harmony next), 15 (previous), 7 (reset), 31 (lock).
    CHECK(hue->buttons[static_cast<size_t>(MidiButtonAction::SetMax)].note == 23);
    CHECK(hue->buttons[static_cast<size_t>(MidiButtonAction::SetMin)].note == 15);
    CHECK(hue->buttons[static_cast<size_t>(MidiButtonAction::Reset)].note == 7);
    CHECK(hue->buttons[static_cast<size_t>(MidiButtonAction::ToggleLock)].note == 31);
    CHECK(FormatMidiColourStripStatus(result) == "Strip 8: colour bound; knob=hue fader=bright M/S=harmony R=reset Sel=lock");

    // Learned from the fader instead: hue moves to the strip's knob, the fader becomes brightness.
    MidiBindingTable fromFader;
    fromFader.AssignPitchBend(1, "u_col", 7, "Deep Space");
    const MidiStripButtons moved = fromFader.AutoBindColourStrip(1, "u_col", "Deep Space", true, none, none);
    CHECK(moved.strip == 6 && moved.brightBound);
    CHECK(fromFader.Find(1, "u_col")->hasCc && fromFader.Find(1, "u_col")->cc == 22 && !fromFader.Find(1, "u_col")->hasBend);
    CHECK(MidiEncoderIsRelative(fromFader.Find(1, "u_col")->encoder));
    CHECK(fromFader.Find(1, MidiColourDialUniform("u_col", MidiColourDial::Brightness))->bendChannel == 7);

    // A plain colour gets no M or S, only reset and lock.
    MidiBindingTable plain;
    plain.AssignCc(1, "u_tint", 1, 22, "Tint", MidiEncoder::RelativeSignedBit);
    const MidiStripButtons plainResult = plain.AutoBindColourStrip(1, "u_tint", "Tint", false, none, none);
    const std::optional<MidiBinding> tint = plain.Find(1, "u_tint");
    CHECK(!tint->buttons[static_cast<size_t>(MidiButtonAction::SetMax)].has && !tint->buttons[static_cast<size_t>(MidiButtonAction::SetMin)].has);
    CHECK(tint->buttons[static_cast<size_t>(MidiButtonAction::Reset)].has && tint->buttons[static_cast<size_t>(MidiButtonAction::ToggleLock)].has);
    CHECK(FormatMidiColourStripStatus(plainResult) == "Strip 7: colour bound; knob=hue fader=bright R=reset Sel=lock");

    // No stealing: a slider that already has the strip's fader keeps it, and brightness is skipped.
    MidiBindingTable taken;
    taken.AssignPitchBend(1, "u_slider", 8, "Slider");
    taken.AssignCc(1, "u_col", 1, 23, "Deep Space", MidiEncoder::RelativeSignedBit);
    const MidiStripButtons blocked = taken.AutoBindColourStrip(1, "u_col", "Deep Space", true, none, none);
    CHECK(blocked.brightSkipped && !blocked.brightBound);
    CHECK(taken.Find(1, "u_slider")->hasBend);
    CHECK(!taken.Find(1, MidiColourDialUniform("u_col", MidiColourDial::Brightness)).has_value());
    // The knob's CC in use by another control keeps hue on the fader.
    MidiBindingTable knobTaken;
    knobTaken.AssignCc(1, "u_other", 1, 22, "Other", MidiEncoder::Absolute);
    knobTaken.AssignPitchBend(1, "u_col", 7, "Deep Space");
    const MidiStripButtons stayed = knobTaken.AutoBindColourStrip(1, "u_col", "Deep Space", true, none, none);
    CHECK(stayed.hueOnFader && knobTaken.Find(1, "u_col")->hasBend && knobTaken.Find(1, "u_other")->hasCc);
    // Notes used by app binds are skipped.
    MidiBindingTable appNotes;
    appNotes.AssignCc(1, "u_col", 1, 23, "Deep Space", MidiEncoder::Absolute);
    const MidiStripButtons skipped = appNotes.AutoBindColourStrip(1, "u_col", "Deep Space", true,
        [](int channel, int note) { return channel == 1 && note == 7; }, none);
    CHECK(skipped.skipped[static_cast<size_t>(MidiButtonAction::Reset)] && !appNotes.Find(1, "u_col")->buttons[2].has);
    CHECK(FormatMidiColourStripStatus(skipped).find("skipped R (in use)") != std::string::npos);

    // Clearing removes the dials and buttons, and a rebind to a non-strip control drops the automatic ones.
    CHECK(table.ClearColourDials(1, "u_col"));
    CHECK(!table.Find(1, MidiColourDialUniform("u_col", MidiColourDial::Brightness)).has_value());
    table.AutoBindColourStrip(1, "u_col", "Deep Space", true, none, none);
    table.AssignCc(1, "u_col", 1, 60, "Deep Space", MidiEncoder::Absolute);
    const MidiStripButtons off = table.AutoBindColourStrip(1, "u_col", "Deep Space", true, none, none);
    CHECK(off.strip == -1);
    CHECK(!table.Find(1, MidiColourDialUniform("u_col", MidiColourDial::Brightness)).has_value());
    CHECK(!table.Find(1, "u_col")->buttons[static_cast<size_t>(MidiButtonAction::Reset)].has);
}

void DialBindsSaveAndOldFilesLoad() {
    MidiBindingTable table;
    table.AssignCc(1, "u_col", 1, 23, "Deep Space", MidiEncoder::RelativeSignedBit);
    table.AutoBindColourStrip(1, "u_col", "Deep Space", true, [](int, int) { return false; }, [](int, int) { return false; });
    table.AssignCc(1, "u_col#sat", 1, 40, "Deep Space saturation", MidiEncoder::Absolute); // a manual dial
    const nlohmann::json saved = MidiBindingsToJson(table, 1);
    CHECK(saved["u_col#bright"]["pitchBend"] == 8 && saved["u_col#bright"]["auto"] == true);
    CHECK(!saved["u_col#sat"].contains("auto"));
    MidiBindingTable back;
    LoadMidiBindingsFromJson(back, 1, saved, {"u_col", "u_col#bright", "u_col#sat"});
    CHECK(back.Find(1, "u_col#bright")->hasBend && back.Find(1, "u_col#bright")->autoDial);
    CHECK(back.Find(1, "u_col#sat")->hasCc && !back.Find(1, "u_col#sat")->autoDial);
    CHECK(back.Find(1, "u_col")->buttons[0].autoBound);
    // A dial name that the shader no longer has is dropped on load.
    MidiBindingTable gone;
    LoadMidiBindingsFromJson(gone, 1, saved, {"u_col"});
    CHECK(!gone.Find(1, "u_col#bright").has_value() && gone.Find(1, "u_col").has_value());
    // An older file has only the colour's own bind and loads as hue, with no dials.
    const nlohmann::json old = {{"u_col", {{"channel", 1}, {"cc", 22}}}};
    MidiBindingTable oldTable;
    LoadMidiBindingsFromJson(oldTable, 1, old, {"u_col", "u_col#bright", "u_col#sat"});
    CHECK(oldTable.Find(1, "u_col")->hasCc);
    CHECK(!oldTable.Find(1, "u_col#bright").has_value());
    std::string base;
    MidiColourDial dial = MidiColourDial::Hue;
    CHECK(MidiSplitColourDialUniform("u_col#bright", base, dial) && base == "u_col" && dial == MidiColourDial::Brightness);
    CHECK(!MidiSplitColourDialUniform("u_col", base, dial) && dial == MidiColourDial::Hue);
}

} // namespace

void TestColourDial() {
    HueWrapsWithRelativeSteps();
    BrightnessIsOneAxisAndHueSurvives();
    HarmonyCyclesAndWraps();
    OklchEndpointsAndShortestHue();
    ColourStripAutoBindPicksDialsAndActions();
    DialBindsSaveAndOldFilesLoad();
}
