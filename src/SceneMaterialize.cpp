#include "SceneMaterialize.h"

#include "EffectGraph.h"
#include "ImageEffect.h"
#include "NodeTemplates.h"
#include "OutputNode.h"
#include "ShaderEffect.h"

#include <unordered_map>

bool BuildSceneEffects(const SceneDocument& document, int width, int height, std::vector<std::unique_ptr<Effect>>& out, std::string& error) {
    out.clear();
    error.clear();
    std::unordered_map<int, Effect*> byFileId;
    try {
        for (const NodeSpec& spec : document.nodes) {
            std::unique_ptr<Effect> effect;
            if (spec.type == "ShaderEffect") {
                effect = std::make_unique<ShaderEffect>("", width, height, false);
            } else if (spec.type == "OutputNode") {
                effect = std::make_unique<OutputNode>();
            } else if (spec.type == "ImageEffect") {
                effect = RaymarchVibe::NodeTemplates::CreateImageLoaderEffect();
            } else {
                error = "Unknown node type '" + spec.type + "'. The scene was not replaced.";
                out.clear();
                return false;
            }

            effect->Deserialize(spec.raw);
            effect->Load();

            if (spec.type == "ImageEffect" && effect->GetOutputTexture() == 0) {
                error = "Could not load image asset '" + spec.imagePath + "'. The scene was not replaced.";
                out.clear();
                return false;
            }
            if (auto* shader = dynamic_cast<ShaderEffect*>(effect.get())) {
                if (shader->IsShadertoyMode() && spec.inputIds.size() > static_cast<size_t>(shader->GetInputPinCount()))
                    shader->EnsureInputPinCount(spec.inputIds.size());
            }

            byFileId[spec.fileId] = effect.get();
            out.push_back(std::move(effect));
        }

        for (size_t index = 0; index < document.nodes.size(); ++index) {
            const NodeSpec& spec = document.nodes[index];
            Effect* effect = out[index].get();
            if (auto* shader = dynamic_cast<ShaderEffect*>(effect)) {
                for (size_t pin = 0; pin < spec.inputIds.size(); ++pin) {
                    const int sourceId = spec.inputIds[pin];
                    if (static_cast<int>(pin) >= shader->GetInputPinCount()) {
                        // A committed one-pin shader does not grow back to four. Empty saved slots are unused.
                        if (sourceId < 0)
                            continue;
                        error = "Shader input pin " + std::to_string(pin) + " is not available. The scene was not replaced.";
                        out.clear();
                        return false;
                    }
                    if (sourceId < 0) {
                        shader->SetInputEffect(static_cast<int>(pin), nullptr);
                        continue;
                    }
                    const auto found = byFileId.find(sourceId);
                    if (found == byFileId.end()) {
                        error = "Unresolved input " + std::to_string(sourceId) + ". The scene was not replaced.";
                        out.clear();
                        return false;
                    }
                    std::string linkError;
                    if (!TrySetInput(out, *shader, static_cast<int>(pin), found->second, linkError)) {
                        (void)linkError;
                        error = "Cycle rejected. The scene was not replaced.";
                        out.clear();
                        return false;
                    }
                }
            } else if (auto* output = dynamic_cast<OutputNode*>(effect)) {
                if (spec.inputIds.empty() || spec.inputIds[0] < 0) {
                    output->SetInputEffect(0, nullptr);
                    continue;
                }
                const auto found = byFileId.find(spec.inputIds[0]);
                if (found == byFileId.end()) {
                    error = "Unresolved input " + std::to_string(spec.inputIds[0]) + ". The scene was not replaced.";
                    out.clear();
                    return false;
                }
                std::string linkError;
                if (!TrySetInput(out, *output, 0, found->second, linkError)) {
                    (void)linkError;
                    error = "Cycle rejected. The scene was not replaced.";
                    out.clear();
                    return false;
                }
            }
        }
    } catch (const std::exception& exception) {
        error = std::string(exception.what()) + " The scene was not replaced.";
        out.clear();
        return false;
    }
    return true;
}
