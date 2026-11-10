#include "OutputNode.h"

#include "GraphAlgo.h"
#include "SceneDocument.h"
#include "TimelineModel.h"

#include <stdexcept>

OutputNode::OutputNode() : Effect() {
    name = "Scene Output";
}

void OutputNode::Load() {
    // Nothing to load
}

void OutputNode::Update(float currentTime) {
    // Nothing to update
    (void)currentTime;
}

void OutputNode::Render() {
    // This node does not render anything itself.
    // The main loop will find this node and render its input.
}

GLuint OutputNode::GetOutputTexture() const {
    // Walk the output chain with a visited set. A cycle returns 0 instead of recursing.
    bool cycle = false;
    return static_cast<GLuint>(ForwardOutputTexture<const Effect>(
        this,
        [](const Effect* node) { return dynamic_cast<const OutputNode*>(node) != nullptr; },
        [](const Effect* node) -> const Effect* {
            if (const auto* output = dynamic_cast<const OutputNode*>(node))
                return output->GetInputEffect();
            return nullptr;
        },
        [](const Effect* node) { return static_cast<unsigned int>(node->GetOutputTexture()); },
        4096,
        cycle));
}

int OutputNode::GetInputPinCount() const {
    return 1;
}

void OutputNode::SetInputEffect(int pinIndex, Effect* inputEffect) {
    if (pinIndex == 0) {
        m_inputEffect = inputEffect;
    }
}

Effect* OutputNode::GetInputEffect(int pinIndex) const {
    if (pinIndex == 0)
        return m_inputEffect;
    return nullptr;
}

nlohmann::json OutputNode::Serialize() const {
    nlohmann::json j;
    j["type"] = "OutputNode";
    j["id"] = id;
    j["name"] = name;
    WriteStoredTrack(j, track);
    if (m_inputEffect) {
        j["input_id"] = m_inputEffect->id;
    }
    WriteTransitionIn(j, transitionIn);
    return j;
}

void OutputNode::Deserialize(const nlohmann::json& data) {
    name = data.value("name", "Scene Output");
    track = ReadStoredTrack(data);
    if (data.contains("input_id")) {
        std::string inputError;
        if (!ReadOptionalId(data["input_id"], m_deserialized_input_id, inputError))
            throw std::runtime_error(inputError);
    }
    ReadTransitionIn(data, transitionIn);
}

void OutputNode::ResetParameters() {
    // No parameters to reset
}

std::unique_ptr<Effect> OutputNode::Clone() const {
    // Default construction assigns a new id. The copy constructor would keep this node's id.
    auto copy = std::make_unique<OutputNode>();
    copy->name = name + " (Copy)";
    copy->startTime = startTime;
    copy->endTime = endTime;
    copy->transitionIn = transitionIn;
    return copy;
}
