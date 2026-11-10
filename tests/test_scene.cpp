#include "check.h"
#include "test_node.h"

#include "OutputNode.h"
#include "SceneDocument.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string ReadFixture(const char* name) {
    const std::filesystem::path path = std::filesystem::path(RAYMARCHVIBE_FIXTURE_DIR) / name;
    std::ifstream input(path);
    std::stringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

bool ProbeAssets(const std::string& path) {
    if (path != "tests/fixtures/present-image.bin")
        return false;
    return std::filesystem::is_regular_file(std::filesystem::path(RAYMARCHVIBE_FIXTURE_DIR) / "present-image.bin");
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
    CHECK(!after.document.nodes.empty());
    CHECK(after.document.nodes[0].fileId == before.document.nodes[0].fileId);
    CHECK(after.renderQueueIds.size() == before.renderQueueIds.size());
}

void RejectsAndKeeps(const char* fixture) {
    SessionState session = Primed();
    const SessionState before = session;
    const ParseResult parsed = ParseSceneText(ReadFixture(fixture), ProbeAssets);
    CHECK(!parsed.ok);
    CHECK(!parsed.error.empty());
    const LoadCommit commit = CommitParsedScene(session, parsed);
    CHECK(!commit.committed);
    CHECK(!commit.error.empty());
    ExpectUntouched(before, session);
}

} // namespace

void TestScene() {
    {
        std::string error;
        std::vector<int> ids;
        const nlohmann::json pins = nlohmann::json::parse("[null, 4]");
        CHECK(ReadInputIdList(pins, ids, error));
        CHECK(error.empty());
        CHECK(ids.size() == 2);
        CHECK(ids[0] < 0);
        CHECK(ids[1] == pins[1].get<int>());

        int optional = 0;
        CHECK(ReadOptionalId(nlohmann::json(), optional, error));
        CHECK(optional < 0);
        CHECK(!ReadInputIdList(nlohmann::json("nope"), ids, error));
        CHECK(!error.empty());
    }

    {
        OutputNode output;
        nlohmann::json data;
        data["input_id"] = nullptr;
        output.Deserialize(data);
        CHECK(output.GetDeserializedInputId() < 0);
        bool threw = false;
        data["input_id"] = "missing";
        try {
            output.Deserialize(data);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        CHECK(threw);
    }

    {
        const std::string text = ReadFixture("saved_default_null_input.json");
        const nlohmann::json raw = nlohmann::json::parse(text);
        SessionState session = Primed();
        const std::string editorBefore = session.editorText;
        const ParseResult parsed = ParseSceneText(text, ProbeAssets);
        CHECK(parsed.ok);
        CHECK(raw["effects"][0]["input_ids"][0].is_null());
        CHECK(parsed.document.nodes.size() == raw["effects"].size());
        CHECK(!parsed.document.nodes.empty());
        CHECK(parsed.document.nodes[0].inputIds.size() == raw["effects"][0]["input_ids"].size());
        CHECK(parsed.document.nodes[0].inputIds[0] < 0);
        CHECK(parsed.document.nodes[0].fileId == raw["effects"][0]["id"].get<int>());
        const LoadCommit commit = CommitParsedScene(session, parsed);
        CHECK(commit.committed);
        CHECK(session.editorText == editorBefore);
        CHECK(session.document.nodes[0].fileId == raw["effects"][0]["id"].get<int>());
        CHECK(session.document.nodes[0].inputIds[0] < 0);
        CHECK(!session.epoch.QueueUsable());
        CHECK(session.renderQueueIds.empty());
        CHECK(session.timeline.isEnabled == raw["timelineState"]["isEnabled"].get<bool>());
    }

    {
        SessionState session = Primed();
        session.epoch.BeginFrame();
        bool destroyed = false;
        auto bomb = std::make_unique<TestNode>();
        bomb->destroyedFlag = &destroyed;
        const ParseResult parsed = ParseSceneText(ReadFixture("empty_scene.json"), ProbeAssets);
        CHECK(parsed.ok);
        CHECK(parsed.document.nodes.empty());
        const std::string editorBefore = session.editorText;
        const LoadCommit commit = CommitParsedScene(session, parsed);
        CHECK(commit.committed);
        CHECK(session.document.nodes.empty());
        CHECK(session.editorText == editorBefore);
        CHECK(!session.epoch.QueueUsable());
        CHECK(!destroyed);
        bomb.reset();
        CHECK(destroyed);
    }

    {
        const char* failures[] = {
            "bad_timeline.json",
            "bad_transition.json",
            "duplicate_ids.json",
            "missing_id.json",
            "unresolved_input.json",
            "bad_input_type.json",
            "unknown_type.json",
            "missing_image.json",
            "empty_image_path.json",
            "cycle_shader.json",
            "cycle_output.json",
            "cycle_mixed.json",
            "not_json.txt",
            "effects_not_array.json"
        };
        for (const char* fixture : failures)
            RejectsAndKeeps(fixture);
    }

    {
        nlohmann::json scene;
        scene["effects"] = nlohmann::json::array();
        const int count = 40;
        for (int index = 0; index < count; ++index) {
            nlohmann::json node;
            node["type"] = "ShaderEffect";
            node["id"] = index + 1;
            node["input_ids"] = nlohmann::json::array();
            node["input_ids"].push_back(index == 0 ? count : index);
            scene["effects"].push_back(std::move(node));
        }
        SessionState session = Primed();
        const SessionState before = session;
        const ParseResult parsed = ParseSceneText(scene.dump(), ProbeAssets);
        CHECK(!parsed.ok);
        CHECK(parsed.error.find("Cycle rejected") != std::string::npos);
        const LoadCommit commit = CommitParsedScene(session, parsed);
        CHECK(!commit.committed);
        ExpectUntouched(before, session);
    }

    {
        SessionState session = Primed();
        const float timeBefore = session.timeline.currentTime_seconds;
        const std::string editorBefore = session.editorText;
        const ParseResult parsed = ParseSceneText(ReadFixture("legacy_minimal.json"), ProbeAssets);
        CHECK(parsed.ok);
        CHECK(!parsed.document.hasTimeline);
        CHECK(!parsed.document.hasTransition);
        const LoadCommit commit = CommitParsedScene(session, parsed);
        CHECK(commit.committed);
        CHECK(session.timeline.currentTime_seconds == timeBefore);
        CHECK(session.timeline.isEnabled);
        CHECK(session.transition.type == TransitionSettings{}.type);
        CHECK(session.transition.duration == TransitionSettings{}.duration);
        CHECK(session.editorText == editorBefore);
        CHECK(!session.epoch.QueueUsable());
    }

    {
        const std::string text = ReadFixture("partial_timeline.json");
        const nlohmann::json raw = nlohmann::json::parse(text);
        const ParseResult parsed = ParseSceneText(text, ProbeAssets);
        CHECK(parsed.ok);
        CHECK(parsed.document.hasTimeline);
        const TimelineState defaults;
        CHECK(parsed.document.timeline.currentTime_seconds == raw["timelineState"]["currentTime_seconds"].get<float>());
        CHECK(parsed.document.timeline.isEnabled == defaults.isEnabled);
        CHECK(parsed.document.timeline.totalDuration_seconds == defaults.totalDuration_seconds);
        CHECK(parsed.document.timeline.zoomLevel == defaults.zoomLevel);
        CHECK(parsed.document.timeline.horizontalScroll_seconds == defaults.horizontalScroll_seconds);
    }

    {
        const ParseResult parsed = ParseSceneText(ReadFixture("image_present.json"), ProbeAssets);
        CHECK(parsed.ok);
        CHECK(parsed.document.nodes.size() == 1);
        CHECK(parsed.document.nodes[0].type == "ImageEffect");
        CHECK(parsed.document.nodes[0].imagePath == "tests/fixtures/present-image.bin");
    }

    {
        const ParseResult parsed = ParseSceneText(ReadFixture("legal_fan.json"), ProbeAssets);
        CHECK(parsed.ok);
        CHECK(parsed.document.nodes.size() == 3);
    }

    {
        const ParseResult missing = ParseSceneText("{}", ProbeAssets);
        CHECK(missing.ok);
        CHECK(missing.document.nodes.empty());
    }
}
