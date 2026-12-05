#pragma once

#include <string>
#include <vector>
#include <memory> // For std::unique_ptr
#include <glad/glad.h> // For GLuint in GetOutputTexture
#include <nlohmann/json.hpp> // Added for nlohmann::json serialization
#include "TransitionSettings.h"
#include <iostream> // Required for std::cout (for temporary debugging ID assignment)

// Forward declaration for ImGui (if RenderUI directly uses ImGui types)
// For now, assuming RenderUI doesn't need specific ImGui types in its signature.

class Effect {
public:
    virtual ~Effect() = default;

    // Create a deep copy of the effect.
    virtual std::unique_ptr<Effect> Clone() const = 0;

    // Load resources like shaders, textures, etc.
    virtual void Load() = 0;

    // Update effect's internal state based on the current time.
    virtual void Update(float currentTime) = 0;

    // Render the effect (potentially to an FBO).
    virtual void Render() = 0;

    // Render ImGui controls specific to this effect.
    virtual void RenderUI() = 0;

    // --- New for Node Editor ---
    virtual int GetInputPinCount() const { return 0; }
    virtual int GetOutputPinCount() const { return 1; } // Default to one output texture
    // Sets the effect that provides input to a given input pin of this effect.
    virtual void SetInputEffect(int pinIndex, Effect* inputEffect) { (void)pinIndex; (void)inputEffect; }
    virtual Effect* GetInputEffect(int pinIndex) const { (void)pinIndex; return nullptr; }
    // Gets the primary output texture of this effect (e.g., its FBO texture).
    virtual GLuint GetOutputTexture() const { return 0; }
    // False when this node has no picture size of its own. Callers then read the GL texture.
    virtual bool GetOutputSize(int& width, int& height) const {
        (void)width;
        (void)height;
        return false;
    }
    virtual const std::string& LoadNotice() const {
        static const std::string empty;
        return empty;
    }

    // --- File Path and Naming ---
    virtual void SetSourceFilePath(const std::string& path) { (void)path; /* Base implementation can be empty */ }
    virtual const std::string& GetSourceFilePath() const { static std::string temp = ""; return temp; }
    virtual void SetEffectName(const std::string& name) { this->name = name; }
    virtual const std::string& GetEffectName() const { return this->name; }

    // --- Serialization ---
    virtual nlohmann::json Serialize() const = 0;
    virtual void Deserialize(const nlohmann::json& data) = 0;

    // --- Parameter Reset ---
    virtual void ResetParameters() = 0;

    // --- Common properties for all effects ---
    std::string name = "Untitled Effect";
    float startTime = 0.0f;
    float endTime = 10.0f;
    // -1 until seeded once from the node's place in the scene (index % 4). It then stays put.
    int track = -1;
    // Blend used when this node becomes the selected picture. overrideGlobal false uses the global settings.
    // Not a pin and not a link.
    TransitionSettings transitionIn;
    const int id; // Unique ID for each effect instance

private:
    static inline int nextId = 1; // Start IDs from 1 (0 can be invalid/none)

protected:
    // Protected constructor to ensure ID assignment
    Effect() : id(nextId++) {
        // Debugging log removed
    }

public:
    // Static method to update nextId, typically after loading a scene
    static void UpdateNextId(int potential_next_id) {
        if (potential_next_id > nextId) {
            nextId = potential_next_id;
        }
    }
};
