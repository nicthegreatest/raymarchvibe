#pragma once

#include "Effect.h"

#include <string>
#include <vector>

// Headless stand-in for a shader node. It never calls OpenGL.
class TestNode : public Effect {
public:
    explicit TestNode(int pins = 1)
        : m_inputs(static_cast<size_t>(pins < 0 ? 0 : pins), nullptr) {
        name = "test";
    }

    ~TestNode() override {
        alive = false;
        if (destroyedFlag != nullptr)
            *destroyedFlag = true;
    }

    std::unique_ptr<Effect> Clone() const override {
        auto copy = std::make_unique<TestNode>(static_cast<int>(m_inputs.size()));
        copy->name = name + " (Copy)";
        copy->startTime = startTime;
        copy->endTime = endTime;
        copy->transitionIn = transitionIn;
        copy->texture = texture;
        return copy;
    }

    void Load() override {}
    void Update(float) override {}
    void Render() override { ++renders; }
    void RenderUI() override {}

    int GetInputPinCount() const override { return static_cast<int>(m_inputs.size()); }

    void SetInputEffect(int pinIndex, Effect* inputEffect) override {
        if (pinIndex >= 0 && pinIndex < GetInputPinCount())
            m_inputs[static_cast<size_t>(pinIndex)] = inputEffect;
    }

    Effect* GetInputEffect(int pinIndex) const override {
        if (pinIndex < 0 || pinIndex >= GetInputPinCount())
            return nullptr;
        return m_inputs[static_cast<size_t>(pinIndex)];
    }

    GLuint GetOutputTexture() const override {
        ++fetches;
        return texture;
    }

    nlohmann::json Serialize() const override {
        return nlohmann::json{{"type", "Test"}, {"id", id}};
    }

    void Deserialize(const nlohmann::json&) override {}
    void ResetParameters() override {}

    mutable int fetches = 0;
    int renders = 0;
    GLuint texture = 1;
    bool alive = true;
    bool* destroyedFlag = nullptr;

private:
    std::vector<Effect*> m_inputs;
};
