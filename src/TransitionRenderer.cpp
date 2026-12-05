#include "TransitionRenderer.h"

#include "Effect.h"
#include "PopupTarget.h"
#include "Renderer.h"

#include "imgui.h"

#include <glad/glad.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

namespace {

enum class FileRead {
    Ok,
    Missing,
    Unreadable
};

// Missing is not an empty file. An empty file is Ok and its text is "".
FileRead ReadFile(const std::string& path, std::string& text, std::string& error) {
    text.clear();
    error.clear();
    std::ifstream file(path);
    if (!file.is_open()) {
        error = "Could not open " + path;
        return FileRead::Missing;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    if (file.bad()) {
        error = "Could not read " + path;
        return FileRead::Unreadable;
    }
    text = buffer.str();
    return FileRead::Ok;
}

void DeleteGlPrograms(const std::vector<uint64_t>& tokens) {
    for (uint64_t token : tokens) {
        if (token == 0) continue;
        glDeleteProgram(static_cast<GLuint>(token));
    }
}

unsigned int CompileShader(unsigned int type, const std::string& source, std::string& error) {
    error.clear();
    const char* text = source.c_str();
    unsigned int shader = glCreateShader(type);
    glShaderSource(shader, 1, &text, nullptr);
    glCompileShader(shader);
    int success = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        int logLength = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
        std::vector<char> log(logLength > 0 ? static_cast<size_t>(logLength) + 1 : 256);
        glGetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        error = log.data();
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

unsigned int LinkProgram(unsigned int vertexShader, const std::string& fragmentSource, std::string& error) {
    unsigned int fragmentShader = CompileShader(GL_FRAGMENT_SHADER, fragmentSource, error);
    if (fragmentShader == 0) return 0;
    unsigned int program = glCreateProgram();
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);
    glDeleteShader(fragmentShader);
    int success = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        int logLength = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
        std::vector<char> log(logLength > 0 ? static_cast<size_t>(logLength) + 1 : 256);
        glGetProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        error = log.data();
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

bool DrawTypeCombo(const char* label, std::string& type, const std::vector<std::string>& types) {
    std::vector<std::string> shown = types;
    if (std::find(shown.begin(), shown.end(), type) == shown.end())
        shown.push_back(type);
    if (shown.empty()) shown.push_back("cut");

    int current = 0;
    for (int i = 0; i < static_cast<int>(shown.size()); ++i) {
        if (shown[static_cast<size_t>(i)] == type) current = i;
    }

    bool changed = false;
    const std::string preview = TransitionRenderer::LabelFor(shown[static_cast<size_t>(current)]);
    if (ImGui::BeginCombo(label, preview.c_str())) {
        for (int i = 0; i < static_cast<int>(shown.size()); ++i) {
            const bool selected = i == current;
            const std::string itemLabel = TransitionRenderer::LabelFor(shown[static_cast<size_t>(i)]);
            if (ImGui::Selectable(itemLabel.c_str(), selected)) {
                type = shown[static_cast<size_t>(i)];
                changed = true;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

bool DrawEasingCombo(const char* label, TransitionEasing& easing) {
    const char* preview = easing == TransitionEasing::Linear ? "Linear" : "Smoothstep";
    bool changed = false;
    if (ImGui::BeginCombo(label, preview)) {
        const TransitionEasing options[] = {TransitionEasing::Linear, TransitionEasing::Smoothstep};
        const char* names[] = {"Linear", "Smoothstep"};
        for (int i = 0; i < 2; ++i) {
            const bool selected = easing == options[i];
            if (ImGui::Selectable(names[i], selected)) {
                easing = options[i];
                changed = true;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

void DrawSettingFields(const char* idSuffix, std::string& type, float& duration, TransitionEasing& easing, const std::vector<std::string>& types) {
    ImGui::PushID(idSuffix);
    DrawTypeCombo("Type", type, types);
    ImGui::SliderFloat("Duration", &duration, 0.1f, 5.0f, "%.2f s");
    duration = ClampTransitionDuration(duration);
    DrawEasingCombo("Easing", easing);
    ImGui::PopID();
}

} // namespace

std::string TransitionRenderer::LabelFor(const std::string& type) {
    if (type == "cut") return "Cut";
    if (type == "crossfade") return "Crossfade";
    if (type == "fade_through_black") return "Fade Through Black";
    if (type == "luma_dissolve") return "Luma Dissolve";
    if (type == "zoom_blur") return "Zoom Blur";
    std::string label = type;
    for (char& character : label) {
        if (character == '_') character = ' ';
    }
    return label;
}

bool TransitionRenderer::IsSafeTypeName(const std::string& type) {
    return TransitionCache::IsSafeTypeName(type);
}

void TransitionRenderer::Init(Renderer& renderer, int width, int height) {
    // Drop programs from any previous context before the generation advances.
    DeleteGlPrograms(m_cache.BumpGeneration());
    if (m_vertexShader != 0) {
        glDeleteShader(m_vertexShader);
        m_vertexShader = 0;
    }
    m_vertexFailed = false;
    Cancel();

    m_renderer = &renderer;
    m_width = width;
    m_height = height;
    std::string error;
    std::string vertexSource;
    const FileRead vertexRead = ReadFile("shaders/texture.vert", vertexSource, error);
    if (vertexRead != FileRead::Ok || vertexSource.empty()) {
        if (error.empty()) error = "Could not read shaders/texture.vert";
        std::cerr << "Transition: " << error << ". Blends will fall back to Cut." << std::endl;
        m_vertexFailed = true;
    } else {
        m_vertexShader = CompileShader(GL_VERTEX_SHADER, vertexSource, error);
        if (m_vertexShader == 0) {
            std::cerr << "Transition vertex shader: " << error << std::endl;
            m_vertexFailed = true;
        }
    }
    CreateTargets();
    ScanTypes();
}

void TransitionRenderer::Shutdown() {
    DestroyProgramCache();
    DestroyTargets();
    if (m_vertexShader != 0) {
        glDeleteShader(m_vertexShader);
        m_vertexShader = 0;
    }
    Cancel();
    m_renderer = nullptr;
}

void TransitionRenderer::Resize(int width, int height) {
    if (width <= 0 || height <= 0) return;
    if (width == m_width && height == m_height && m_blend.fbo != 0) return;
    m_width = width;
    m_height = height;
    // The snapshot was the previous size. Drop the blend instead of showing a stretched frame.
    const bool wasActive = m_active;
    CreateTargets();
    if (wasActive) Cancel();
}

void TransitionRenderer::CreateTargets() {
    DestroyTargets();
    if (m_width <= 0 || m_height <= 0) return;

    const int width = m_width;
    const int height = m_height;
    auto makeBuffer = [width, height](TargetBuffer& buffer) {
        glGenFramebuffers(1, &buffer.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, buffer.fbo);
        glGenTextures(1, &buffer.texture);
        glBindTexture(GL_TEXTURE_2D, buffer.texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, buffer.texture, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            std::cerr << "Transition: blend framebuffer is incomplete." << std::endl;
            glDeleteFramebuffers(1, &buffer.fbo);
            glDeleteTextures(1, &buffer.texture);
            buffer.fbo = 0;
            buffer.texture = 0;
        }
    };

    makeBuffer(m_snapshot);
    makeBuffer(m_blend);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    m_blendValid = false;
}

void TransitionRenderer::DestroyTargets() {
    if (m_snapshot.fbo != 0) glDeleteFramebuffers(1, &m_snapshot.fbo);
    if (m_snapshot.texture != 0) glDeleteTextures(1, &m_snapshot.texture);
    if (m_blend.fbo != 0) glDeleteFramebuffers(1, &m_blend.fbo);
    if (m_blend.texture != 0) glDeleteTextures(1, &m_blend.texture);
    m_snapshot = {};
    m_blend = {};
    m_blendValid = false;
}

void TransitionRenderer::DestroyProgramCache() {
    // Shutdown drops every token. The context generation advances on the next Init.
    DeleteGlPrograms(m_cache.Clear());
}

void TransitionRenderer::ScanTypes() {
    std::vector<std::string> found;
    try {
        const std::filesystem::path directory("shaders/transitions");
        if (std::filesystem::is_directory(directory)) {
            for (const auto& entry : std::filesystem::directory_iterator(directory)) {
                if (!entry.is_regular_file()) continue;
                if (entry.path().extension() != ".frag") continue;
                found.push_back(entry.path().stem().string());
            }
        } else if (!m_scanLogged) {
            std::cerr << "Transition: shaders/transitions is missing. Only Cut is available." << std::endl;
            m_scanLogged = true;
        }
    } catch (const std::filesystem::filesystem_error& error) {
        if (!m_scanLogged) {
            std::cerr << "Transition: " << error.what() << std::endl;
            m_scanLogged = true;
        }
    }

    m_types = TransitionCache::DiscoverTypes(found);
    // Opening the list may retry a type that never compiled. It does not drop
    // a program that did, and it does not recompile one.
    m_cache.ClearFailureMarks();
}

bool TransitionRenderer::EnsureProgram(const std::string& type) {
    if (type == "cut" || !IsSafeTypeName(type) || m_vertexFailed || m_vertexShader == 0)
        return false;
    // A compiled program stays until Reload. Editing the file is not enough.
    if (m_cache.Ensure(type) != 0)
        return true;
    if (m_cache.HasFailure(type))
        return false;

    std::string error;
    std::string source;
    const std::string path = "shaders/transitions/" + type + ".frag";
    const FileRead read = ReadFile(path, source, error);
    if (read != FileRead::Ok) {
        std::cerr << "Transition: " << error << std::endl;
        m_cache.MarkLookupFailure(type);
        return false;
    }

    std::string compileError;
    const TransitionCacheResult result = m_cache.Reload(type, source, [&](const std::string& text, std::string& err) {
        const unsigned int program = LinkProgram(m_vertexShader, text, err);
        compileError = err;
        return static_cast<uint64_t>(program);
    });
    DeleteGlPrograms(result.release);
    if (result.token == 0) {
        std::cerr << "Transition shader '" << type << "': " << compileError << std::endl;
        return false;
    }
    return true;
}

void TransitionRenderer::ReloadTransitionShaders() {
    // The fullscreen vertex shader is created in Init. Reloading fragments
    // cannot rebuild it, so a vertex failure stays restart-only.
    if (m_vertexFailed || m_vertexShader == 0) {
        std::cerr << "Transition: vertex shader failed at startup. Reload needs a restart." << std::endl;
        return;
    }

    for (const std::string& type : m_types) {
        if (type == "cut" || !IsSafeTypeName(type))
            continue;
        std::string error;
        std::string source;
        const std::string path = "shaders/transitions/" + type + ".frag";
        const FileRead read = ReadFile(path, source, error);
        if (read != FileRead::Ok) {
            const TransitionCacheResult missed = m_cache.MarkLookupFailure(type);
            std::cerr << "Transition: " << error;
            if (missed.keptLastGood)
                std::cerr << " Keeping the last blend that compiled.";
            std::cerr << std::endl;
            continue;
        }

        std::string compileError;
        const TransitionCacheResult result = m_cache.Reload(type, source, [&](const std::string& text, std::string& err) {
            const unsigned int program = LinkProgram(m_vertexShader, text, err);
            compileError = err;
            return static_cast<uint64_t>(program);
        });
        // A program the running blend still holds is not in this list.
        DeleteGlPrograms(result.release);
        if (result.compiled && result.token == 0) {
            std::cerr << "Transition shader '" << type << "': " << compileError << std::endl;
        } else if (result.keptLastGood) {
            std::cerr << "Transition shader '" << type << "': " << compileError
                      << " Keeping the last blend that compiled." << std::endl;
        }
    }
}

void TransitionRenderer::CopyTextureToSnapshot(unsigned int texture) {
    if (texture == 0 || m_snapshot.fbo == 0 || m_renderer == nullptr) return;

    GLint viewport[4] = {0, 0, m_width, m_height};
    glGetIntegerv(GL_VIEWPORT, viewport);
    const GLboolean depthWasOn = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean blendWasOn = glIsEnabled(GL_BLEND);
    const GLboolean scissorWasOn = glIsEnabled(GL_SCISSOR_TEST);
    if (depthWasOn) glDisable(GL_DEPTH_TEST);
    if (blendWasOn) glDisable(GL_BLEND);
    if (scissorWasOn) glDisable(GL_SCISSOR_TEST);

    glBindFramebuffer(GL_FRAMEBUFFER, m_snapshot.fbo);
    glViewport(0, 0, m_width, m_height);
    m_renderer->RenderFullscreenTexture(texture);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (depthWasOn) glEnable(GL_DEPTH_TEST);
    if (blendWasOn) glEnable(GL_BLEND);
    if (scissorWasOn) glEnable(GL_SCISSOR_TEST);
}

void TransitionRenderer::Cancel() {
    DeleteGlPrograms(m_cache.EndRun());
    m_active = false;
    m_justStarted = false;
    m_useSnapshot = false;
    m_blendValid = false;
    m_from = nullptr;
    m_to = nullptr;
    m_progress = 0.0f;
}

void TransitionRenderer::SetNextOverride(const TransitionSettings& settings) {
    m_nextOverride = settings;
    m_hasNextOverride = true;
}

void TransitionRenderer::ClearNextOverride() {
    m_hasNextOverride = false;
}

float TransitionRenderer::Progress() const {
    if (!m_active)
        return 0.0f;
    if (m_progress < 0.0f)
        return 0.0f;
    if (m_progress > 1.0f)
        return 1.0f;
    return m_progress;
}

const std::vector<std::string>& TransitionRenderer::OfferedTypes() {
    ScanTypes();
    return m_types;
}

void TransitionRenderer::OnPresentedChanged(Effect* outgoing, Effect* incoming, bool forceCut) {
    const bool useOverride = m_hasNextOverride;
    TransitionSettings overrideSettings = m_nextOverride;
    m_hasNextOverride = false;
    if (outgoing == incoming) return;
    if (forceCut || incoming == nullptr) {
        Cancel();
        return;
    }
    TransitionSettings resolved = useOverride
        ? overrideSettings
        : ResolveTransitionSettings(m_global, incoming->transitionIn);
    if (useOverride) {
        if (resolved.type.empty())
            resolved.type = "cut";
        resolved.duration = ClampTransitionDuration(resolved.duration);
    }
    Begin(outgoing, incoming, resolved);
}

void TransitionRenderer::Begin(Effect* outgoing, Effect* incoming, const TransitionSettings& settings) {
    if (incoming == nullptr || incoming->GetOutputTexture() == 0 || settings.type == "cut") {
        Cancel();
        return;
    }
    // A saved name that is no longer a discovered file cuts. The cache is left
    // as it is; aliases for a renamed file are later.
    if (!TransitionCache::IsOffered(m_types, settings.type)) {
        if (IsSafeTypeName(settings.type) && !m_cache.HasFailure(settings.type)) {
            std::cerr << "Transition: '" << settings.type << "' is not available. Cutting." << std::endl;
            m_cache.MarkLookupFailure(settings.type);
        }
        Cancel();
        return;
    }
    if (!IsSafeTypeName(settings.type) || !EnsureProgram(settings.type)) {
        Cancel();
        return;
    }
    const uint64_t token = m_cache.Ensure(settings.type);
    if (token == 0) {
        Cancel();
        return;
    }

    // A click mid-blend must start from the picture on screen, not from black and not from
    // the raw outgoing node (that picture is already mixed away).
    if (m_active) {
        unsigned int source = 0;
        if (m_blendValid) source = m_blend.texture;
        else if (m_useSnapshot) source = m_snapshot.texture;
        else if (m_from != nullptr) source = m_from->GetOutputTexture();
        if (source == 0) {
            Cancel();
            return;
        }
        CopyTextureToSnapshot(source);
        m_useSnapshot = true;
        m_from = nullptr;
    } else {
        if (outgoing == nullptr || outgoing->GetOutputTexture() == 0) {
            Cancel();
            return;
        }
        m_useSnapshot = false;
        m_from = outgoing;
    }

    m_to = incoming;
    m_duration = ClampTransitionDuration(settings.duration);
    m_easing = settings.easing;
    m_progress = 0.0f;
    // Hold the program this run started with. A later Reload must not delete it
    // or retarget this blend. The snapshot above still uses the mixed frame.
    DeleteGlPrograms(m_cache.StartRun(token));
    m_justStarted = true;
    m_active = true;
}

void TransitionRenderer::NotifyRemoved(Effect* effect) {
    if (!m_active || effect == nullptr) return;
    if (effect == m_to) {
        Cancel();
        return;
    }
    if (effect == m_from) {
        // The node's FBO is about to be deleted. Keep its last picture for the rest of the blend.
        const unsigned int texture = effect->GetOutputTexture();
        if (texture == 0) {
            Cancel();
            return;
        }
        CopyTextureToSnapshot(texture);
        m_useSnapshot = true;
        m_from = nullptr;
    }
}

float TransitionRenderer::EasedProgress() const {
    const float t = std::clamp(m_progress, 0.0f, 1.0f);
    if (m_easing == TransitionEasing::Linear) return t;
    return t * t * (3.0f - 2.0f * t);
}

unsigned int TransitionRenderer::Compose(float deltaTime) {
    if (!m_active) return 0;
    // The run's token, not whatever Reload has since put in the cache.
    const unsigned int program = static_cast<unsigned int>(m_cache.ActiveToken());
    if (m_blend.fbo == 0 || program == 0) {
        Cancel();
        return 0;
    }

    // Hold the first frame on the outgoing picture so a click does not skip ahead,
    // and so a mid-blend click starts exactly on the frame that was just on screen.
    if (m_justStarted) {
        m_justStarted = false;
    } else if (m_duration > 0.0f) {
        m_progress += deltaTime / m_duration;
    }
    const bool finished = m_progress >= 1.0f;
    if (finished) m_progress = 1.0f;

    const unsigned int fromTexture = m_useSnapshot ? m_snapshot.texture : (m_from != nullptr ? m_from->GetOutputTexture() : 0);
    const unsigned int toTexture = m_to != nullptr ? m_to->GetOutputTexture() : 0;
    if (fromTexture == 0 || toTexture == 0) {
        Cancel();
        return 0;
    }

    GLint viewport[4] = {0, 0, m_width, m_height};
    glGetIntegerv(GL_VIEWPORT, viewport);
    const GLboolean depthWasOn = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean blendWasOn = glIsEnabled(GL_BLEND);
    const GLboolean scissorWasOn = glIsEnabled(GL_SCISSOR_TEST);
    if (depthWasOn) glDisable(GL_DEPTH_TEST);
    if (blendWasOn) glDisable(GL_BLEND);
    if (scissorWasOn) glDisable(GL_SCISSOR_TEST);

    glBindFramebuffer(GL_FRAMEBUFFER, m_blend.fbo);
    glViewport(0, 0, m_width, m_height);

    glUseProgram(program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, fromTexture);
    glUniform1i(glGetUniformLocation(program, "u_from"), 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, toTexture);
    glUniform1i(glGetUniformLocation(program, "u_to"), 1);
    glUniform1f(glGetUniformLocation(program, "u_progress"), EasedProgress());
    glUniform2f(glGetUniformLocation(program, "u_resolution"), static_cast<float>(m_width), static_cast<float>(m_height));
    Renderer::RenderQuad();

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (depthWasOn) glEnable(GL_DEPTH_TEST);
    if (blendWasOn) glEnable(GL_BLEND);
    if (scissorWasOn) glEnable(GL_SCISSOR_TEST);

    m_blendValid = true;
    if (finished) {
        // This frame is exactly the incoming picture. The next frame shows that node's live texture.
        // Drop the run's hold. If Reload already replaced the cache, the old program goes now.
        DeleteGlPrograms(m_cache.EndRun());
        m_active = false;
        m_justStarted = false;
        m_useSnapshot = false;
        m_from = nullptr;
        m_to = nullptr;
    }
    return m_blend.texture;
}

void TransitionRenderer::RenderSettingsUI(Effect* selectedNode) {
    if (!ImGui::CollapsingHeader("Transition")) return;
    ScanTypes();

    ImGui::TextWrapped("Blends the previous node's picture into the one you select. Cut is instant. This does not use pins or links. Shift+click a node to cut.");
    DrawSettingFields(GlobalTransitionScope(), m_global.type, m_global.duration, m_global.easing, m_types);
    if (ImGui::Button("Reload transition shaders"))
        ReloadTransitionShaders();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("Recompiles transition shaders from disk. A blend already on screen keeps its shader until it finishes. The next blend uses the reloaded one.");
    }

    if (selectedNode == nullptr) return;

    ImGui::Separator();
    ImGui::TextUnformatted("Transition In");
    ImGui::PushID(TransitionOverrideScope(selectedNode->id).c_str());
    TransitionSettings& nodeSettings = selectedNode->transitionIn;
    bool overrideOn = nodeSettings.overrideGlobal;
    if (ImGui::Checkbox("Override global", &overrideOn)) {
        // Turning the override on starts from the global values so the picture does not jump to Cut.
        if (overrideOn && !nodeSettings.overrideGlobal) {
            nodeSettings.type = m_global.type;
            nodeSettings.duration = m_global.duration;
            nodeSettings.easing = m_global.easing;
        }
        nodeSettings.overrideGlobal = overrideOn;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("Used when this node becomes the selection. A later playlist mode will use the same settings.");
    }
    if (!nodeSettings.overrideGlobal) ImGui::BeginDisabled();
    DrawSettingFields("fields", nodeSettings.type, nodeSettings.duration, nodeSettings.easing, m_types);
    if (!nodeSettings.overrideGlobal) ImGui::EndDisabled();
    ImGui::PopID();
}
