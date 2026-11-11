#include "check.h"
#include "test_node.h"

#include "EffectGraph.h"
#include "SceneDocument.h"
#include "ShaderCandidate.h"
#include "ShaderOrigin.h"
#include "ShaderStateIO.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

const char* kStandard = R"(uniform float uGain = 0.25; // {"label":"Gain"}
uniform int uCount = 3; // {"label":"Count"}
uniform bool uOn = false; // {"label":"On"}
uniform vec2 uOffset = vec2(0.25, 0.5); // {"label":"Offset"}
uniform vec3 uColor = vec3(1.0, 0.5, 0.0); // {"label":"Color","type":"color","palette":true}
uniform vec4 uQuad = vec4(0.0, 0.25, 0.5, 1.0); // {"label":"Quad"}
void main() {}
)";

const char* kShadertoy = "void mainImage(out vec4 fragColor, in vec2 fragCoord) {}\n";
const char* kBadMetadata = "uniform float uBad = 1.0; // {nope}\nvoid main() {}\n";

struct FakeCompiler {
    int next = 1;
    int creates = 0;
    int releases = 0;
    std::vector<int> released;

    CompileOutput compile(const std::string& source, bool) {
        if (source.find("COMPILE_FAIL") != std::string::npos)
            return {false, 0, "compile failed"};
        const int handle = next++;
        ++creates;
        if (source.find("LINK_FAIL") != std::string::npos)
            return {false, handle, "link failed"};
        return {true, handle, ""};
    }

    void release(int handle) {
        ++releases;
        released.push_back(handle);
    }

    bool Released(int handle) const {
        for (int value : released) {
            if (value == handle)
                return true;
        }
        return false;
    }
};

int Locate(int program, const std::string& name) {
    return program * 100 + static_cast<int>(name.size());
}

ShaderCompileFn CompileOf(FakeCompiler& compiler) {
    return [&compiler](const std::string& source, bool mode) { return compiler.compile(source, mode); };
}

ShaderReleaseFn ReleaseOf(FakeCompiler& compiler) {
    return [&compiler](int handle) { compiler.release(handle); };
}

void ReleasePrevious(FakeCompiler& compiler, int previous, const CandidateResult& result) {
    if (result.committed && previous != 0 && previous != result.live.programHandle)
        compiler.release(previous);
}

ShaderControlState* FindControl(std::vector<ShaderControlState>& controls, const std::string& name) {
    for (ShaderControlState& control : controls) {
        if (control.name == name)
            return &control;
    }
    return nullptr;
}

const ShaderControlState* FindControl(const std::vector<ShaderControlState>& controls, const std::string& name) {
    for (const ShaderControlState& control : controls) {
        if (control.name == name)
            return &control;
    }
    return nullptr;
}

std::string ReadText(const std::string& path) {
    std::ifstream input(path);
    std::stringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

void WriteText(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path);
    output << text;
}

struct TempTree {
    std::filesystem::path root;
    TempTree() {
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() / ("rv-phase4-" + std::to_string(tick));
        std::filesystem::remove_all(root);
        WriteText(root / "scene" / "a.frag", "SCENE");
        WriteText(root / "cwd" / "a.frag", "CWD");
        WriteText(root / "cwd" / "only-cwd.frag", "LEGACY");
        WriteText(root / "cwd" / "rv-phase4-missing" / "a.frag", "LOOKALIKE");
        WriteText(root / "shaders" / "templates" / "foo.frag", "CLI");
        WriteText(root / "cwd" / "shaders" / "templates" / "foo.frag", "STRIPPED");
    }
    ~TempTree() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
};

bool FileExists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

SessionState Primed() {
    SessionState session;
    session.editorText = "editor-draft";
    session.timeline.currentTime_seconds = 4.0f;
    session.timeline.isEnabled = true;
    session.transition.type = "crossfade";
    session.epoch.current = 3;
    session.epoch.render = 3;
    NodeSpec keep;
    keep.type = "ShaderEffect";
    keep.fileId = 7;
    session.document.nodes.push_back(keep);
    session.renderQueueIds.push_back(keep.fileId);
    return session;
}

void ExpectUntouched(const SessionState& before, const SessionState& after) {
    CHECK(after.editorText == before.editorText);
    CHECK(after.timeline.isEnabled == before.timeline.isEnabled);
    CHECK(after.timeline.currentTime_seconds == before.timeline.currentTime_seconds);
    CHECK(after.transition.type == before.transition.type);
    CHECK(after.epoch.current == before.epoch.current);
    CHECK(after.epoch.QueueUsable());
    CHECK(after.document.nodes.size() == before.document.nodes.size());
    CHECK(after.document.nodes[0].fileId == before.document.nodes[0].fileId);
    CHECK(after.renderQueueIds.size() == before.renderQueueIds.size());
}

ShaderBundle StandardLive() {
    ShaderBundle live;
    live.source = kStandard;
    live.shadertoyMode = false;
    live.pinCount = 1;
    live.inputIds = {11};
    live.programHandle = 5;
    live.controls = ParseUniformControls(kStandard).controls;
    ShaderControlState* gain = FindControl(live.controls, "uGain");
    if (gain != nullptr) {
        gain->fValue = 0.75f;
        gain->location = 5;
    }
    return live;
}

ShaderBundle ShadertoyLive() {
    ShaderBundle live;
    live.source = kShadertoy;
    live.shadertoyMode = true;
    live.pinCount = 4;
    live.inputIds = {1, 2, 3, 4};
    live.programHandle = 9;
    ShaderControlState flag;
    flag.name = "uOn";
    flag.type = "bool";
    flag.bValue = true;
    flag.iValue = 0;
    flag.location = 8;
    live.controls.push_back(flag);
    return live;
}

} // namespace

void TestShaderPhase4() {
    FakeCompiler compiler;
    {
        const ShaderBundle live = ShadertoyLive();
        const std::string candidate = std::string("void main() { COMPILE_FAIL }\n");
        const CandidateResult result = ApplyCandidate(live, candidate, CompileOf(compiler), ControlValuePolicy::SourceDefaults, ReleaseOf(compiler), Locate);
        CHECK(!result.committed);
        CHECK(result.live == live);
        CHECK(result.draftText == candidate);
        CHECK(!result.errorLog.empty());
        CHECK(result.pinsToDisconnect.empty());
        CHECK(compiler.creates == 0);
        CHECK(compiler.releases == 0);
        CHECK(!compiler.Released(live.programHandle));
    }
    {
        const ShaderBundle live = StandardLive();
        const std::string candidate = std::string(kShadertoy) + "COMPILE_FAIL\n";
        const CandidateResult result = ApplyCandidate(live, candidate, CompileOf(compiler), ControlValuePolicy::SourceDefaults, ReleaseOf(compiler), Locate);
        CHECK(!result.committed);
        CHECK(result.live == live);
        CHECK(result.live.shadertoyMode == false);
        CHECK(result.live.pinCount == 1);
        CHECK(result.live.inputIds.size() == 1);
        CHECK(!result.errorLog.empty());
    }
    {
        const int createsBefore = compiler.creates;
        const ShaderBundle live = ShadertoyLive();
        const std::string candidate = "void main() { LINK_FAIL }\n";
        const CandidateResult result = ApplyCandidate(live, candidate, CompileOf(compiler), ControlValuePolicy::SourceDefaults, ReleaseOf(compiler), Locate);
        CHECK(!result.committed);
        CHECK(result.live == live);
        CHECK(result.live.pinCount == 4);
        CHECK(result.live.inputIds.size() == 4);
        CHECK(compiler.creates == createsBefore + 1);
        CHECK(compiler.releases == 1);
        CHECK(!compiler.Released(live.programHandle));
        CHECK(!result.errorLog.empty());
        CHECK(result.draftText == candidate);
    }
    {
        compiler.released.clear();
        compiler.releases = 0;
        const int createsBefore = compiler.creates;
        const ShaderBundle live = ShadertoyLive();
        const CandidateResult result = ApplyCandidate(live, kBadMetadata, CompileOf(compiler), ControlValuePolicy::SourceDefaults, ReleaseOf(compiler), Locate);
        CHECK(!result.committed);
        CHECK(result.live == live);
        CHECK(result.live.controls[0].bValue == true);
        CHECK(result.live.controls[0].location == 8);
        CHECK(compiler.creates == createsBefore + 1);
        CHECK(compiler.releases == 1);
        CHECK(!compiler.Released(live.programHandle));
        CHECK(!result.errorLog.empty());
        CHECK(result.draftText == kBadMetadata);
    }
    {
        compiler.released.clear();
        compiler.releases = 0;
        const ShaderBundle live = ShadertoyLive();
        const std::string fixed = std::string(kStandard);
        const CandidateResult result = ApplyCandidate(live, fixed, CompileOf(compiler), ControlValuePolicy::SourceDefaults, ReleaseOf(compiler), Locate);
        ReleasePrevious(compiler, live.programHandle, result);
        CHECK(result.committed);
        CHECK(result.live.source == fixed);
        CHECK(result.live.shadertoyMode == false);
        CHECK(result.live.pinCount == 1);
        CHECK(result.pinsToDisconnect.size() == 3);
        CHECK(result.pinsToDisconnect[0] == 1);
        CHECK(result.pinsToDisconnect[1] == 2);
        CHECK(result.pinsToDisconnect[2] == 3);
        CHECK(result.live.inputIds.size() == 1);
        CHECK(result.live.inputIds[0] == live.inputIds[0]);
        CHECK(compiler.Released(live.programHandle));
        CHECK(!compiler.Released(result.live.programHandle));
        CHECK(result.errorLog.empty());
    }
    {
        const ShaderBundle live = StandardLive();
        const CandidateResult result = ApplyCandidate(live, kShadertoy, CompileOf(compiler), ControlValuePolicy::SourceDefaults, ReleaseOf(compiler), Locate);
        CHECK(result.committed);
        CHECK(result.live.shadertoyMode);
        CHECK(result.live.pinCount == 4);
        CHECK(result.pinsToDisconnect.empty());
        CHECK(result.live.inputIds.size() == 4);
        CHECK(result.live.inputIds[0] == live.inputIds[0]);
        CHECK(result.live.inputIds[1] < 0);
        CHECK(result.live.inputIds[2] < 0);
        CHECK(result.live.inputIds[3] < 0);
    }
    {
        const ShaderBundle live = StandardLive();
        const ControlParse defaults = ParseUniformControls(kStandard);
        const CandidateResult result = ApplyCandidate(live, kStandard, CompileOf(compiler), ControlValuePolicy::SourceDefaults, ReleaseOf(compiler), Locate);
        CHECK(result.committed);
        const ShaderControlState* gain = FindControl(result.live.controls, "uGain");
        const ShaderControlState* parsed = FindControl(defaults.controls, "uGain");
        CHECK(gain != nullptr);
        CHECK(parsed != nullptr);
        CHECK(gain->fValue == parsed->fValue);
        CHECK(gain->fValue != 0.75f);
        CHECK(gain->location == Locate(result.live.programHandle, gain->name));
        CHECK(gain->location != 5);
    }
    {
        const ShaderBundle live = StandardLive();
        const CandidateResult result = ApplyCandidate(live, kStandard, CompileOf(compiler), ControlValuePolicy::CarryByNameAndType, ReleaseOf(compiler), Locate);
        CHECK(result.committed);
        const ShaderControlState* gain = FindControl(result.live.controls, "uGain");
        CHECK(gain != nullptr);
        CHECK(gain->fValue == 0.75f);
        CHECK(gain->location == Locate(result.live.programHandle, gain->name));
        CHECK(gain->location != 5);
    }
    {
        ShaderBundle live = StandardLive();
        const std::string changed = "uniform int uGain = 3; // {\"label\":\"Gain\"}\nvoid main() {}\n";
        const CandidateResult result = ApplyCandidate(live, changed, CompileOf(compiler), ControlValuePolicy::CarryByNameAndType, ReleaseOf(compiler), Locate);
        CHECK(result.committed);
        const ShaderControlState* gain = FindControl(result.live.controls, "uGain");
        const ControlParse parsed = ParseUniformControls(changed);
        const ShaderControlState* fresh = FindControl(parsed.controls, "uGain");
        CHECK(gain != nullptr);
        CHECK(fresh != nullptr);
        CHECK(gain->type == fresh->type);
        CHECK(gain->iValue == fresh->iValue);
        CHECK(gain->fValue == fresh->fValue);
    }

    {
        std::vector<std::unique_ptr<Effect>> scene;
        auto channel0 = std::make_unique<TestNode>(1);
        auto channel1 = std::make_unique<TestNode>(1);
        auto channel2 = std::make_unique<TestNode>(1);
        auto channel3 = std::make_unique<TestNode>(1);
        auto consumer = std::make_unique<TestNode>(4);
        auto downstream = std::make_unique<TestNode>(1);
        TestNode* channel0Ptr = channel0.get();
        TestNode* consumerPtr = consumer.get();
        consumer->SetInputEffect(0, channel0.get());
        consumer->SetInputEffect(1, channel1.get());
        consumer->SetInputEffect(2, channel2.get());
        consumer->SetInputEffect(3, channel3.get());
        downstream->SetInputEffect(0, consumer.get());
        const int consumerId = consumer->id;
        scene.push_back(std::move(channel0));
        scene.push_back(std::move(channel1));
        scene.push_back(std::move(channel2));
        scene.push_back(std::move(channel3));
        scene.push_back(std::move(consumer));
        scene.push_back(std::move(downstream));
        const std::vector<int> pins = {1, 2, 3};
        for (int pin : pins)
            ApplyUnlink(UnlinkKind::Pin, scene, consumerId, pin);
        CHECK(consumerPtr->GetInputEffect(0) == channel0Ptr);
        CHECK(consumerPtr->GetInputEffect(1) == nullptr);
        CHECK(consumerPtr->GetInputEffect(2) == nullptr);
        CHECK(consumerPtr->GetInputEffect(3) == nullptr);
        CHECK(consumerPtr->GetInputPinCount() == 4);
        CHECK(scene.back()->GetInputEffect(0) == consumerPtr);
    }

    {
        ShaderControlState flag;
        flag.name = "uOn";
        flag.type = "bool";
        flag.bValue = true;
        flag.iValue = 0;
        flag.location = 44;
        ShaderControlState quad;
        quad.name = "uQuad";
        quad.type = "vec4";
        quad.v4[0] = 0.0f;
        quad.v4[1] = 0.25f;
        quad.v4[2] = 0.5f;
        quad.v4[3] = 1.0f;
        quad.location = 45;
        const nlohmann::json saved = ControlsToJson({flag, quad});
        CHECK(saved["uOn"]["value"].is_boolean());
        CHECK(saved["uOn"]["value"].get<bool>() == true);
        CHECK(saved.contains("uQuad"));
        std::vector<ShaderControlState> loaded;
        std::string error;
        CHECK(ControlsFromJson(saved, loaded, error));
        CHECK(error.empty());
        CHECK(loaded.size() == 2);
        const ShaderControlState* loadedFlag = FindControl(loaded, "uOn");
        const ShaderControlState* loadedQuad = FindControl(loaded, "uQuad");
        CHECK(loadedFlag != nullptr);
        CHECK(loadedQuad != nullptr);
        CHECK(loadedFlag->bValue == true);
        CHECK(loadedFlag->location == -1);
        CHECK(loadedQuad->v4[0] == quad.v4[0]);
        CHECK(loadedQuad->v4[1] == quad.v4[1]);
        CHECK(loadedQuad->v4[2] == quad.v4[2]);
        CHECK(loadedQuad->v4[3] == quad.v4[3]);

        flag.bValue = false;
        const nlohmann::json savedFalse = ControlsToJson({flag});
        CHECK(savedFalse["uOn"]["value"].is_boolean());
        CHECK(savedFalse["uOn"]["value"].get<bool>() == false);
        std::vector<ShaderControlState> loadedFalse;
        CHECK(ControlsFromJson(savedFalse, loadedFalse, error));
        CHECK(FindControl(loadedFalse, "uOn")->bValue == false);

        ShaderControlState startFalse;
        startFalse.name = "uOn";
        startFalse.type = "bool";
        startFalse.bValue = false;
        startFalse.iValue = 1;
        const nlohmann::json flipped = ControlsToJson({startFalse});
        std::vector<ShaderControlState> loadedFlip;
        CHECK(ControlsFromJson(flipped, loadedFlip, error));
        CHECK(FindControl(loadedFlip, "uOn")->bValue == false);
    }
    {
        std::vector<ShaderControlState> controls = ParseUniformControls(kStandard).controls;
        ShaderControlState* flag = FindControl(controls, "uOn");
        ShaderControlState* quad = FindControl(controls, "uQuad");
        ShaderControlState* gain = FindControl(controls, "uGain");
        ShaderControlState* count = FindControl(controls, "uCount");
        ShaderControlState* offset = FindControl(controls, "uOffset");
        ShaderControlState* color = FindControl(controls, "uColor");
        CHECK(flag != nullptr && quad != nullptr && gain != nullptr && count != nullptr && offset != nullptr && color != nullptr);
        flag->bValue = true;
        flag->iValue = 0;
        gain->fValue = 0.5f;
        count->iValue = 7;
        offset->v2[0] = 0.25f;
        offset->v2[1] = 1.0f;
        color->v3[0] = 0.0f;
        color->v3[1] = 0.5f;
        color->v3[2] = 1.0f;
        color->paletteMode = 2;
        color->harmony = 4;
        color->gradientMode = true;
        color->generated.push_back({{1.0f, 0.0f, 0.0f}});
        color->generated.push_back({{0.0f, 1.0f, 0.0f}});
        color->gradient.push_back({{0.0f, 0.0f, 1.0f}});
        color->gradient.push_back({{1.0f, 1.0f, 0.0f}});
        quad->v4[0] = 0.0f;
        quad->v4[1] = 0.25f;
        quad->v4[2] = 0.5f;
        quad->v4[3] = 1.0f;
        const bool paletteFromSource = color->isPalette;
        color->location = 12;
        std::vector<ShaderControlState> round;
        std::string error;
        CHECK(ControlsFromJson(ControlsToJson(controls), round, error));
        ShaderControlState* loadedColor = FindControl(round, "uColor");
        CHECK(loadedColor != nullptr);
        CHECK(loadedColor->paletteMode == 2);
        CHECK(loadedColor->harmony == 4);
        CHECK(loadedColor->gradientMode);
        CHECK(loadedColor->generated.size() == color->generated.size());
        CHECK(loadedColor->gradient.size() == color->gradient.size());
        CHECK(loadedColor->generated == color->generated);
        CHECK(loadedColor->gradient == color->gradient);
        CHECK(!loadedColor->isPalette);
        CHECK(paletteFromSource);
        for (ShaderControlState& control : controls) {
            control.location = -1;
            control.isPalette = false;
            // The typed value is bValue. A reload restores iValue from that bool.
            if (control.type == "bool")
                control.iValue = control.bValue ? 1 : 0;
        }
        // control_state is a name-keyed object. Key order is not part of the value.
        const auto byName = [](const ShaderControlState& a, const ShaderControlState& b) {
            return a.name < b.name;
        };
        std::sort(round.begin(), round.end(), byName);
        std::sort(controls.begin(), controls.end(), byName);
        CHECK(round == controls);

        ShaderControlState* sortedFlag = FindControl(controls, "uOn");
        CHECK(sortedFlag != nullptr);
        sortedFlag->bValue = false;
        std::vector<ShaderControlState> back;
        CHECK(ControlsFromJson(ControlsToJson({*sortedFlag}), back, error));
        CHECK(FindControl(back, "uOn")->bValue == false);
        sortedFlag->bValue = true;
        CHECK(ControlsFromJson(ControlsToJson({*sortedFlag}), back, error));
        CHECK(FindControl(back, "uOn")->bValue == true);
    }
    {
        std::vector<ShaderControlState> controls = ParseUniformControls(kStandard).controls;
        ShaderControlState* flag = FindControl(controls, "uOn");
        ShaderControlState* quad = FindControl(controls, "uQuad");
        CHECK(flag != nullptr && quad != nullptr);
        flag->bValue = true;
        flag->iValue = 0;
        const float kept0 = quad->v4[0];
        const float kept1 = quad->v4[1];
        const float kept2 = quad->v4[2];
        const float kept3 = quad->v4[3];
        const nlohmann::json legacy = {
            {"uOn", 0},
            {"uQuad", {1.0f, 2.0f, 3.0f, 4.0f}},
            {"uGain", 0.5f},
            {"uCount", 8},
            {"uColor", {0.0f, 1.0f, 0.0f}}
        };
        ApplyLegacyControlValues(controls, legacy);
        CHECK(flag->iValue == 0);
        CHECK(flag->bValue == true);
        CHECK(quad->v4[0] == kept0);
        CHECK(quad->v4[1] == kept1);
        CHECK(quad->v4[2] == kept2);
        CHECK(quad->v4[3] == kept3);
        CHECK(FindControl(controls, "uGain")->fValue == 0.5f);
        CHECK(FindControl(controls, "uCount")->iValue == 8);
        CHECK(FindControl(controls, "uColor")->v3[1] == 1.0f);

        flag->bValue = false;
        flag->iValue = 0;
        ApplyLegacyControlValues(controls, nlohmann::json{{"uOn", 1}});
        CHECK(flag->bValue == false);
        CHECK(flag->iValue == 1);
    }
    {
        nlohmann::json effect = {
            {"type", "ShaderEffect"},
            {"id", 1},
            {"sourceFilePath", "shaders/a.frag"},
            {"control_values", {{"uGain", 0.5}}}
        };
        const LoadedShaderFields loaded = ReadShaderFields(effect);
        CHECK(loaded.ok);
        CHECK(!loaded.hasSnapshot);
        CHECK(!loaded.hasControlState);
        const SnapshotPlan plan = PlanSnapshotLoad(loaded, "disk text", true);
        CHECK(plan.action == SnapshotPlan::Action::ReadLocator);
        CHECK(plan.notice.empty());
        CHECK(plan.source.empty());
    }
    {
        LoadedShaderFields saved;
        saved.ok = true;
        saved.hasSnapshot = true;
        saved.appliedSource = "SAVED SOURCE";
        saved.locator = "shaders/a.frag";
        saved.origin = MakeFileOrigin(saved.locator);
        const SnapshotPlan changed = PlanSnapshotLoad(saved, "DISK SOURCE", true);
        CHECK(changed.action == SnapshotPlan::Action::UseSnapshot);
        CHECK(changed.source == saved.appliedSource);
        CHECK(changed.source != "DISK SOURCE");
        CHECK(changed.notice == ShaderFileChangedNotice(saved.locator));
        const SnapshotPlan same = PlanSnapshotLoad(saved, saved.appliedSource, true);
        CHECK(same.source == saved.appliedSource);
        CHECK(same.notice.empty());
        const SnapshotPlan missing = PlanSnapshotLoad(saved, "", false);
        CHECK(missing.source == saved.appliedSource);
        CHECK(missing.notice == ShaderFileMissingNotice(saved.locator));
    }
    {
        const ShaderBundle live = StandardLive();
        const ShaderOrigin origin = MakeFileOrigin("shaders/a.frag");
        const ShaderClonePlan plan = PlanShaderClone(live, origin);
        CHECK(plan.appliedSource == live.source);
        CHECK(plan.origin == origin);
        CHECK(!plan.copiesInputs);
        CHECK(!plan.reusesId);
        CHECK(!plan.values.empty());
        CHECK(plan.values[0].location == -1);
        const ShaderControlState* stashed = FindControl(plan.values, "uGain");
        CHECK(stashed != nullptr);
        CHECK(stashed->fValue == 0.75f);
        const ControlParse parsed = ParseUniformControls(plan.appliedSource);
        const std::vector<ShaderControlState> applied = CarryControlValues(parsed.controls, plan.values);
        const ShaderControlState* gain = FindControl(applied, "uGain");
        CHECK(gain != nullptr);
        CHECK(gain->fValue == 0.75f);
        CHECK(gain->location == -1);
        const ControlParse reset = ParseUniformControls(plan.appliedSource);
        const ShaderControlState* resetGain = FindControl(reset.controls, "uGain");
        CHECK(resetGain != nullptr);
        CHECK(resetGain->fValue != gain->fValue);
    }
    {
        TempTree tree;
        const std::filesystem::path frag = tree.root / "already.frag";
        WriteText(frag, "ORIGINAL");
        const std::filesystem::path scenePath = tree.root / "scene.json";
        const SceneSavePlan plan = PlanSceneSave(scenePath.string(), true, "applied source", "editor draft");
        CHECK(plan.outputPaths.size() == 1);
        CHECK(plan.outputPaths[0] == scenePath.string());
        CHECK(plan.notice == UnappliedDraftNoticeText());
        std::string error;
        CHECK(WritePlannedFiles(plan, "{}\n", error));
        CHECK(error.empty());
        int fragFiles = 0;
        for (const auto& entry : std::filesystem::directory_iterator(tree.root)) {
            if (entry.path().extension() == ".frag")
                ++fragFiles;
        }
        CHECK(fragFiles == 1);
        CHECK(ReadText(frag.string()) == "ORIGINAL");
        CHECK(ReadText(scenePath.string()) == "{}\n");
        CHECK(UnappliedDraftNotice(true, "same", "same").empty());
        CHECK(UnappliedDraftNotice(false, "applied", "draft").empty());
    }
    {
        auto reject = [](nlohmann::json node) {
            nlohmann::json scene;
            scene["effects"] = nlohmann::json::array({node});
            SessionState session = Primed();
            const SessionState before = session;
            const ParseResult parsed = ParseSceneText(scene.dump(), [](const std::string&) { return false; });
            CHECK(!parsed.ok);
            CHECK(!parsed.error.empty());
            const LoadCommit commit = CommitParsedScene(session, parsed);
            CHECK(!commit.committed);
            ExpectUntouched(before, session);
        };
        nlohmann::json node;
        node["type"] = "ShaderEffect";
        node["id"] = 1;
        node["appliedSource"] = 5;
        reject(node);
        node.erase("appliedSource");
        node["control_state"] = nlohmann::json::array();
        reject(node);
        node["control_state"] = {{"uOn", {{"type", "bool"}, {"value", "yes"}}}};
        reject(node);
        node.erase("control_state");
        node["shaderOrigin"] = nlohmann::json::array();
        reject(node);
        node["shaderOrigin"] = {{"kind", "file"}, {"locator", "shaders/a.frag"}, {"pass", 1}};
        reject(node);

        nlohmann::json okNode;
        okNode["type"] = "ShaderEffect";
        okNode["id"] = 1;
        okNode["appliedSource"] = "void main() {}";
        okNode["sourceFilePath"] = "shaders/a.frag";
        nlohmann::json scene;
        scene["effects"] = nlohmann::json::array({okNode});
        const ParseResult parsed = ParseSceneText(scene.dump(), [](const std::string&) { return false; });
        CHECK(parsed.ok);
    }

    {
        ShaderOrigin origin = MakeFileOrigin("/tmp/kept.frag");
        origin = OriginAfterLoadingText(origin);
        origin = OriginAfterLoadingText(origin);
        CHECK(origin.kind == ShaderOriginKind::File);
        CHECK(origin.locator == "/tmp/kept.frag");
        CHECK(HotReloadEligible(origin));
        const ShaderOrigin remote = MakeRemoteOrigin("Ms2SD1", "Image");
        CHECK(remote.locator == "shadertoy://Ms2SD1");
        CHECK(remote.remoteId == "Ms2SD1");
        CHECK(remote.passName == "Image");
        CHECK(!HotReloadEligible(remote));
        std::string nodeName = "Shadertoy - Ms2SD1";
        nodeName = "Renamed";
        CHECK(remote.locator == "shadertoy://Ms2SD1");
        CHECK(remote.passName == "Image");
        (void)nodeName;
        std::string error;
        ShaderOrigin loaded;
        CHECK(OriginFromJson(OriginToJson(remote), loaded, error));
        CHECK(error.empty());
        CHECK(loaded == remote);
        CHECK(OriginAfterLoadingText(remote) == remote);
        CHECK(OriginAfterLoadingText(MakeDynamicOrigin()) == MakeDynamicOrigin());
    }
    {
        nlohmann::json api;
        api["Shader"]["renderpass"] = nlohmann::json::array({
            {{"name", "Image"}, {"code", "void mainImage() {}"}},
            {{"name", "Buffer A"}, {"code", "void mainImage() { buffer }"}}
        });
        const ShadertoyImagePass pass = ReadShadertoyImagePass(api);
        CHECK(pass.ok);
        CHECK(pass.passName == "Image");
        CHECK(pass.code == "void mainImage() {}");
        CHECK(pass.code.find("buffer") == std::string::npos);
        nlohmann::json unnamed = api;
        unnamed["Shader"]["renderpass"][0].erase("name");
        const ShadertoyImagePass nameless = ReadShadertoyImagePass(unnamed);
        CHECK(nameless.ok);
        CHECK(nameless.passName.empty());
        CHECK(nameless.code == pass.code);
    }
    {
        TempTree tree;
        LocateRequest request;
        request.locator = "/rv-phase4-missing/a.frag";
        request.sceneFolder = (tree.root / "scene").string();
        request.currentFolder = (tree.root / "cwd").string();
        const LocateResult missing = ResolveShaderLocator(request, FileExists);
        CHECK(!missing.ok);
        CHECK(missing.path.empty());
        CHECK(missing.error.find(request.locator) != std::string::npos);
        CHECK(FileExists((tree.root / "cwd" / "rv-phase4-missing" / "a.frag").string()));

        request.locator = "a.frag";
        const LocateResult relative = ResolveShaderLocator(request, FileExists);
        CHECK(relative.ok);
        CHECK(relative.warning.empty());
        CHECK(ReadText(relative.path) == "SCENE");

        request.locator = "only-cwd.frag";
        const LocateResult legacy = ResolveShaderLocator(request, FileExists);
        CHECK(legacy.ok);
        CHECK(!legacy.warning.empty());
        CHECK(ReadText(legacy.path) == "LEGACY");

        request.locator = "/shaders/templates/foo.frag";
        request.sceneFolder.clear();
        request.projectShadersFolder.clear();
        const LocateResult noAlias = ResolveShaderLocator(request, FileExists);
        CHECK(!noAlias.ok);
        CHECK(ReadText((tree.root / "cwd" / "shaders" / "templates" / "foo.frag").string()) == "STRIPPED");

        request.projectShadersFolder = (tree.root / "shaders").string();
        const LocateResult alias = ResolveShaderLocator(request, FileExists);
        CHECK(alias.ok);
        CHECK(alias.warning.empty());
        CHECK(ReadText(alias.path) == "CLI");
    }
}
