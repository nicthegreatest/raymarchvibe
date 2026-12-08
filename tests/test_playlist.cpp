#include "check.h"

#include "Playlist.h"
#include "SceneDocument.h"

#include <string>
#include <unordered_map>
#include <unordered_set>

namespace {

PlaylistModel FourEntries() {
    PlaylistModel model;
    model.loop = true;
    model.Append(10);
    model.Append(20);
    model.Append(30);
    model.Append(40);

    TransitionSettings intoSecond;
    intoSecond.type = "cut";
    intoSecond.duration = 0.5f;
    model.entries[1].transition = intoSecond;

    TransitionSettings intoFourth;
    intoFourth.type = "fade_through_black";
    intoFourth.duration = 2.0f;
    intoFourth.easing = TransitionEasing::Linear;
    model.entries[3].transition = intoFourth;

    TransitionSettings wrap;
    wrap.type = "zoom_blur";
    wrap.duration = 2.0f;
    model.wrapTransition = wrap;
    return model;
}

void NextAndPrev() {
    CHECK(PlaylistModel::NextIndex(-1, 0, true) < 0);
    CHECK(PlaylistModel::PrevIndex(0, 0, false) < 0);
    CHECK(PlaylistModel::NextIndex(0, 0, false) < 0);

    CHECK(PlaylistModel::NextIndex(0, 3, false) == 1);
    CHECK(PlaylistModel::NextIndex(1, 3, false) == 2);
    CHECK(PlaylistModel::NextIndex(2, 3, false) < 0);
    CHECK(PlaylistModel::PrevIndex(2, 3, false) == 1);
    CHECK(PlaylistModel::PrevIndex(1, 3, false) == 0);
    CHECK(PlaylistModel::PrevIndex(0, 3, false) < 0);

    CHECK(PlaylistModel::NextIndex(2, 3, true) == 0);
    CHECK(PlaylistModel::PrevIndex(0, 3, true) == 2);

    CHECK(PlaylistModel::NextIndex(-1, 3, false) == 0);
    CHECK(PlaylistModel::PrevIndex(-1, 3, false) == 2);
    CHECK(PlaylistModel::NextIndex(3, 3, true) == 0);
    CHECK(PlaylistModel::PrevIndex(9, 3, false) == 2);

    CHECK(PlaylistModel::NextIndex(0, 1, false) < 0);
    CHECK(PlaylistModel::PrevIndex(0, 1, false) < 0);
    CHECK(PlaylistModel::NextIndex(0, 1, true) == 0);
    CHECK(PlaylistModel::PrevIndex(0, 1, true) == 0);
}

void ReorderRemovePrune() {
    PlaylistModel model;
    model.Append(10);
    model.Append(20);
    model.Append(30);
    model.Append(40);

    model.Reorder(0, 3);
    CHECK(model.entries[0].effectId == 20);
    CHECK(model.entries[1].effectId == 30);
    CHECK(model.entries[2].effectId == 40);
    CHECK(model.entries[3].effectId == 10);

    model.Reorder(3, 1);
    CHECK(model.entries[0].effectId == 20);
    CHECK(model.entries[1].effectId == 10);
    CHECK(model.entries[2].effectId == 30);
    CHECK(model.entries[3].effectId == 40);

    model.Reorder(1, 1);
    CHECK(model.entries[1].effectId == 10);
    model.Reorder(-1, 0);
    CHECK(model.Size() == 4);

    model.Remove(1);
    CHECK(model.Size() == 3);
    CHECK(model.entries[0].effectId == 20);
    CHECK(model.entries[1].effectId == 30);
    CHECK(model.entries[2].effectId == 40);
    model.Remove(-1);
    model.Remove(3);
    CHECK(model.Size() == 3);

    model.Append(50);
    model.Prune(std::unordered_set<int>{40, 20});
    CHECK(model.Size() == 2);
    CHECK(model.entries[0].effectId == 20);
    CHECK(model.entries[1].effectId == 40);

    PlaylistModel mapped;
    mapped.Append(10);
    mapped.entries[0].transition = TransitionSettings{};
    mapped.entries[0].transition->type = "cut";
    mapped.entries[0].transition->duration = 0.5f;
    mapped.Append(20);
    mapped.Append(30);
    std::unordered_map<int, int> fileToRuntime;
    fileToRuntime[10] = 1;
    fileToRuntime[20] = 2;
    mapped.RewriteEffectIds(fileToRuntime);
    CHECK(mapped.Size() == 2);
    CHECK(mapped.entries[0].effectId == 1);
    CHECK(mapped.entries[0].transition.has_value());
    CHECK(mapped.entries[0].transition->type == "cut");
    CHECK(mapped.entries[1].effectId == 2);
}

void PillRule() {
    PlaylistModel model = FourEntries();

    const TransitionSettings intoSecond = model.TransitionFor(0, 1);
    CHECK(intoSecond.type == "cut");
    CHECK(intoSecond.duration == 0.5f);
    const TransitionSettings backAcrossSameGap = model.TransitionFor(1, 0);
    CHECK(backAcrossSameGap.type == "cut");
    CHECK(backAcrossSameGap.duration == 0.5f);

    const TransitionSettings intoThird = model.TransitionFor(1, 2);
    CHECK(intoThird.type == "crossfade");
    CHECK(intoThird.duration == 1.0f);

    const TransitionSettings intoFourth = model.TransitionFor(2, 3);
    CHECK(intoFourth.type == "fade_through_black");
    CHECK(intoFourth.duration == 2.0f);
    CHECK(intoFourth.easing == TransitionEasing::Linear);
    const TransitionSettings prevIntoFourth = model.TransitionFor(3, 2);
    CHECK(prevIntoFourth.type == "fade_through_black");

    const TransitionSettings wrapNext = model.TransitionFor(3, 0);
    CHECK(wrapNext.type == "zoom_blur");
    CHECK(wrapNext.duration == 2.0f);
    const TransitionSettings wrapPrev = model.TransitionFor(0, 3);
    CHECK(wrapPrev.type == "zoom_blur");

    const TransitionSettings clickFourth = model.TransitionFor(3 - 1, 3);
    CHECK(clickFourth.type == "fade_through_black");

    const TransitionSettings clickFirstWhileLooping = model.TransitionFor(2, 0);
    CHECK(clickFirstWhileLooping.type == "zoom_blur");
    model.loop = false;
    const TransitionSettings clickFirstWhileStopped = model.TransitionFor(2, 0);
    CHECK(clickFirstWhileStopped.type == "crossfade");
    CHECK(clickFirstWhileStopped.duration == 1.0f);

    model.loop = true;
    const TransitionSettings nextFromNowhere = model.TransitionFor(-1, 0);
    CHECK(nextFromNowhere.type == "zoom_blur");
    model.loop = false;
    const TransitionSettings nextFromNowhereStopped = model.TransitionFor(-1, 0);
    CHECK(nextFromNowhereStopped.type == "crossfade");
    const TransitionSettings prevFromNowhere = model.TransitionFor(-1, 3);
    CHECK(prevFromNowhere.type == "fade_through_black");

    PlaylistModel two;
    two.loop = true;
    two.Append(1);
    two.Append(2);
    TransitionSettings gap;
    gap.type = "cut";
    gap.duration = 0.5f;
    two.entries[1].transition = gap;
    TransitionSettings twoWrap;
    twoWrap.type = "zoom_blur";
    twoWrap.duration = 2.0f;
    two.wrapTransition = twoWrap;
    CHECK(two.TransitionFor(0, 1).type == "cut");
    CHECK(two.TransitionFor(1, 0).type == "cut");
    CHECK(PlaylistModel::StepIsWrap(1, 0, 2, true, 1));
    CHECK(PlaylistModel::StepIsWrap(0, 1, 2, true, -1));
    CHECK(!PlaylistModel::StepIsWrap(0, 1, 2, true, 1));
    CHECK(!PlaylistModel::StepIsWrap(1, 0, 2, true, -1));
    CHECK(!PlaylistModel::StepIsWrap(1, 0, 2, false, 1));
    CHECK(PlaylistModel::StepIsWrap(3, 0, 4, true, 1));
    CHECK(PlaylistModel::StepIsWrap(0, 3, 4, true, -1));
    CHECK(!PlaylistModel::StepIsWrap(-1, 0, 4, true, 1));

    PlaylistModel single;
    single.Append(7);
    TransitionSettings wrap;
    wrap.type = "luma_dissolve";
    wrap.duration = 2.0f;
    single.wrapTransition = wrap;
    CHECK(single.TransitionFor(0, 0).type == "luma_dissolve");
    CHECK(PlaylistModel::StepIsWrap(0, 0, 1, true, 1));
    CHECK(PlaylistModel::StepIsWrap(0, 0, 1, true, -1));
    CHECK(!PlaylistModel::StepIsWrap(0, 0, 1, false, 1));

    PlaylistModel empty;
    CHECK(empty.TransitionFor(0, 0).type == "crossfade");
    CHECK(empty.TransitionFor(0, 0).duration == 1.0f);
}

void JsonRoundTrip() {
    PlaylistModel model = FourEntries();
    model.midiNext.bound = true;
    model.midiNext.note = false;
    model.midiNext.channel = 1;
    model.midiNext.number = 16;
    model.midiNext.ccArmed = false;
    model.midiPrev.bound = true;
    model.midiPrev.note = true;
    model.midiPrev.channel = 2;
    model.midiPrev.number = 60;

    const PlaylistModel back = PlaylistModel::FromJson(model.ToJson());
    CHECK(back.loop);
    CHECK(back.defaultTransition.type == "crossfade");
    CHECK(back.defaultTransition.duration == 1.0f);
    CHECK(back.Size() == 4);
    CHECK(back.entries[0].effectId == 10);
    CHECK(!back.entries[0].transition.has_value());
    CHECK(back.entries[1].effectId == 20);
    CHECK(back.entries[1].transition.has_value());
    CHECK(back.entries[1].transition->type == "cut");
    CHECK(back.entries[1].transition->duration == 0.5f);
    CHECK(back.entries[3].transition.has_value());
    CHECK(back.entries[3].transition->easing == TransitionEasing::Linear);
    CHECK(back.wrapTransition.has_value());
    CHECK(back.wrapTransition->type == "zoom_blur");
    CHECK(back.midiNext.bound);
    CHECK(!back.midiNext.note);
    CHECK(back.midiNext.channel == 1);
    CHECK(back.midiNext.number == 16);
    CHECK(back.midiNext.ccArmed);
    CHECK(back.midiPrev.bound);
    CHECK(back.midiPrev.note);
    CHECK(back.midiPrev.channel == 2);
    CHECK(back.midiPrev.number == 60);
    CHECK(PlaylistBindBadge(back.midiNext) == "1:16");
    CHECK(PlaylistBindBadge(back.midiPrev) == "2:note 60");

    const nlohmann::json scene = nlohmann::json::parse("{\"effects\":[]}");
    CHECK(!scene.contains("playlist"));
    const PlaylistModel missing = PlaylistModel::FromJson(scene.value("playlist", nlohmann::json()));
    CHECK(missing.Empty());
    CHECK(!missing.loop);
    CHECK(missing.defaultTransition.type == "crossfade");
    CHECK(missing.defaultTransition.duration == 1.0f);
    CHECK(!missing.wrapTransition.has_value());
    CHECK(!missing.midiNext.bound);
    CHECK(!missing.midiPrev.bound);

    const PlaylistModel weird = PlaylistModel::FromJson(nlohmann::json("nope"));
    CHECK(weird.Empty());
    CHECK(weird.defaultTransition.type == "crossfade");

    const ParseResult parsed = ParseSceneText(
        "{\"effects\":[],\"playlist\":{\"loop\":true,\"entries\":[{\"effectId\":1}]}}",
        [](const std::string&) { return false; });
    CHECK(parsed.ok);
}

void CcDebounceAndNotes() {
    bool armed = true;
    CHECK(!PlaylistCcCrossed(armed, 0));
    CHECK(armed);
    CHECK(!PlaylistCcCrossed(armed, 63));
    CHECK(armed);
    CHECK(PlaylistCcCrossed(armed, 64));
    CHECK(!armed);
    CHECK(!PlaylistCcCrossed(armed, 127));
    CHECK(!armed);
    CHECK(!PlaylistCcCrossed(armed, 64));
    CHECK(!PlaylistCcCrossed(armed, 63));
    CHECK(armed);
    CHECK(PlaylistCcCrossed(armed, 80));
    CHECK(!armed);

    PlaylistMidiBind bind;
    MidiEvent held;
    held.kind = MidiEventKind::Cc;
    held.channel = 1;
    held.number = 20;
    held.value = 100;
    PlaylistBindAssign(bind, held);
    CHECK(bind.bound);
    CHECK(!bind.note);
    CHECK(!bind.ccArmed);
    CHECK(PlaylistBindConsumes(bind, held));
    CHECK(!PlaylistBindTriggers(bind, held));
    held.value = 10;
    CHECK(!PlaylistBindTriggers(bind, held));
    CHECK(bind.ccArmed);
    held.value = 64;
    CHECK(PlaylistBindTriggers(bind, held));
    CHECK(!PlaylistBindTriggers(bind, held));

    MidiEvent other = held;
    other.number = 21;
    CHECK(!PlaylistBindConsumes(bind, other));

    PlaylistMidiBind noteBind;
    MidiEvent note;
    note.kind = MidiEventKind::NoteOn;
    note.channel = 1;
    note.number = 48;
    note.value = 100;
    PlaylistBindAssign(noteBind, note);
    CHECK(noteBind.note);
    CHECK(PlaylistBindBadge(noteBind) == "1:note 48");
    CHECK(PlaylistBindTriggers(noteBind, note));
    note.value = 0;
    CHECK(PlaylistBindConsumes(noteBind, note));
    CHECK(!PlaylistBindTriggers(noteBind, note));
    note.kind = MidiEventKind::NoteOff;
    note.value = 0;
    CHECK(PlaylistBindConsumes(noteBind, note));
    CHECK(!PlaylistBindTriggers(noteBind, note));
    PlaylistBindClear(noteBind);
    CHECK(!noteBind.bound);
    CHECK(PlaylistBindBadge(noteBind).empty());
}

void AutoplaySecondsSaveAndOldFilesLoad() {
    // An older scene has no key and gets the 10 s default.
    CHECK(PlaylistModel{}.autoplaySeconds == 10.0f);
    CHECK(PlaylistModel::FromJson(nlohmann::json::object()).autoplaySeconds == 10.0f);
    CHECK(!PlaylistModel{}.ToJson().contains("autoplaySeconds"));
    PlaylistModel model;
    model.autoplaySeconds = 25.0f;
    const nlohmann::json saved = model.ToJson();
    CHECK(saved["autoplaySeconds"] == 25.0f);
    CHECK(PlaylistModel::FromJson(saved).autoplaySeconds == 25.0f);
    // Out of range, or the wrong type, keeps the default.
    CHECK(PlaylistModel::FromJson(nlohmann::json{{"autoplaySeconds", 0.1f}}).autoplaySeconds == 10.0f);
    CHECK(PlaylistModel::FromJson(nlohmann::json{{"autoplaySeconds", 9999}}).autoplaySeconds == 10.0f);
    CHECK(PlaylistModel::FromJson(nlohmann::json{{"autoplaySeconds", "fast"}}).autoplaySeconds == 10.0f);
}

} // namespace

void TestPlaylist() {
    AutoplaySecondsSaveAndOldFilesLoad();
    NextAndPrev();
    ReorderRemovePrune();
    PillRule();
    JsonRoundTrip();
    CcDebounceAndNotes();
}
