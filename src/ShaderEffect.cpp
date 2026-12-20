#include "ShaderEffect.h"
#include "PerformSliderControls.h"
#include "SliderGlide.h"
#include "EffectGraph.h"
#include "EditorSession.h"
#include "PopupTarget.h"
#include "Renderer.h"
#include "SceneDocument.h"
#include "ShaderCandidate.h"
#include "TextureCache.h"
#include "TimelineModel.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "ImGuiFileDialog.h"
#include <cmath> // For sin, cos in color cycling
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sstream>
#include <vector>
#include <algorithm>
#include <regex>
#include <glm/gtc/type_ptr.hpp>

// Define the static member
GLuint ShaderEffect::s_dummyTexture = 0;
ShaderEffect::ShaderPinUnlinkFn ShaderEffect::s_pinUnlink = nullptr;
BindSession* ShaderEffect::s_bindSession = nullptr;
std::string* ShaderEffect::s_bindStatus = nullptr;
MidiLearnSession* ShaderEffect::s_midiLearn = nullptr;
std::string* ShaderEffect::s_midiStatus = nullptr;
float ShaderEffect::s_glidePercent = 0.0f;

namespace {

std::vector<std::array<float, 3>> ColorsFromGlm(const std::vector<glm::vec3>& colors) {
    std::vector<std::array<float, 3>> out;
    out.reserve(colors.size());
    for (const glm::vec3& color : colors)
        out.push_back({color.x, color.y, color.z});
    return out;
}

std::vector<glm::vec3> ColorsToGlm(const std::vector<std::array<float, 3>>& colors) {
    std::vector<glm::vec3> out;
    out.reserve(colors.size());
    for (const std::array<float, 3>& color : colors)
        out.emplace_back(color[0], color[1], color[2]);
    return out;
}

} // namespace

namespace {

PopupTarget g_palettePopup;

PopupOwner PaletteOwnerFor(int nodeId, const ShaderToyUniformControl& control, size_t paletteSize, uint64_t sceneEpoch) {
    PopupOwner owner;
    owner.nodeId = nodeId;
    owner.parameter = control.name;
    owner.revision = PaletteOwnerRevision(control.paletteRevision, control.gradientMode);
    owner.paletteSize = paletteSize;
    owner.sceneEpoch = sceneEpoch;
    owner.alive = true;
    return owner;
}

} // namespace

// Helper function declarations
static GLuint CompileShader(const char* source, GLenum type, std::string& errorLogString);
static GLuint CreateShaderProgram(GLuint vertexShaderID, GLuint fragmentShaderID, std::string& errorLogString);
static std::string LoadPassthroughVertexShaderSource(std::string& errorMsg);

ShaderEffect::ShaderEffect(const std::string& initialShaderPath, int initialWidth, int initialHeight, bool isShadertoy)
    : Effect(),
      m_shaderProgram(0),
      m_isShadertoyMode(isShadertoy),
      m_shaderLoaded(false),
      m_time(0.0f),
      m_deltaTime(0.0f),
      m_frameCount(0),
      m_audioAmp(0.0f),
      m_iAudioAmpLoc(-1),
      m_iAudioBandsLoc(-1),
      m_iAudioBandsAttLoc(-1),
      m_shaderParser(),
      m_iChannel0SamplerLoc(-1),
      m_iChannel1SamplerLoc(-1),
      m_iChannel2SamplerLoc(-1),
      m_iChannel3SamplerLoc(-1),
      m_fboID(0),
      m_fboTextureID(0),
      m_rboID(0),
      m_fboWidth(initialWidth),
      m_fboHeight(initialHeight),
      m_lastWriteTime{},
      m_debugLogged(false)
{
    if (m_isShadertoyMode) {
        m_inputs.resize(4, nullptr);
    } else {
        m_inputs.resize(1, nullptr);
    }

    std::fill_n(m_mouseState, 4, 0.0f);
    m_audioBands.fill(0.0f);
    m_audioBandsAtt.fill(0.0f);

    if (!initialShaderPath.empty()) {
        m_shaderFilePath = initialShaderPath;
        m_origin = OriginFromLocator(initialShaderPath);
    }
}

namespace {

void DeleteGlTarget(GLuint fbo, GLuint texture, GLuint rbo) {
    if (fbo != 0) glDeleteFramebuffers(1, &fbo);
    if (texture != 0) glDeleteTextures(1, &texture);
    if (rbo != 0) glDeleteRenderbuffers(1, &rbo);
}

std::string FramebufferStatusName(GLenum status) {
    switch (status) {
    case GL_FRAMEBUFFER_COMPLETE: return "GL_FRAMEBUFFER_COMPLETE";
    case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT: return "GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT";
    case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT: return "GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT";
    case GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER: return "GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER";
    case GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER: return "GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER";
    case GL_FRAMEBUFFER_UNSUPPORTED: return "GL_FRAMEBUFFER_UNSUPPORTED";
    case GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE: return "GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE";
    case GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS: return "GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS";
    case GL_FRAMEBUFFER_UNDEFINED: return "GL_FRAMEBUFFER_UNDEFINED";
    default: break;
    }
    std::ostringstream out;
    out << "GL framebuffer status 0x" << std::hex << status;
    return out.str();
}

std::string GlErrorName(GLenum error) {
    switch (error) {
    case GL_INVALID_ENUM: return "GL_INVALID_ENUM";
    case GL_INVALID_VALUE: return "GL_INVALID_VALUE";
    case GL_INVALID_OPERATION: return "GL_INVALID_OPERATION";
    case GL_OUT_OF_MEMORY: return "GL_OUT_OF_MEMORY";
    case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
    default: break;
    }
    std::ostringstream out;
    out << "GL error 0x" << std::hex << error;
    return out.str();
}

void DrainGlErrors() {
    for (int i = 0; i < 32; ++i) {
        if (glGetError() == GL_NO_ERROR)
            return;
    }
}

FramebufferObjects AllocateFramebufferCandidate(int width, int height) {
    DrainGlErrors();
    FramebufferObjects objects;
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    objects.fbo = fbo;
    if (fbo == 0)
        return objects;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);

    GLuint texture = 0;
    glGenTextures(1, &texture);
    objects.colour = texture;
    if (texture == 0)
        return objects;
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);

    GLuint rbo = 0;
    glGenRenderbuffers(1, &rbo);
    objects.depthStencil = rbo;
    if (rbo == 0)
        return objects;
    glBindRenderbuffer(GL_RENDERBUFFER, rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rbo);
    return objects;
}

FramebufferCompleteness InspectFramebufferCandidate(std::uint32_t fbo, std::uint32_t colour, std::uint32_t depthStencil) {
    (void)colour;
    (void)depthStencil;
    FramebufferCompleteness result;
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    GLenum error = GL_NO_ERROR;
    for (int i = 0; i < 32; ++i) {
        const GLenum next = glGetError();
        if (next == GL_NO_ERROR)
            break;
        error = next;
    }
    if (status == GL_FRAMEBUFFER_COMPLETE && error == GL_NO_ERROR) {
        result.complete = true;
        return result;
    }
    if (status != GL_FRAMEBUFFER_COMPLETE)
        result.status = FramebufferStatusName(status);
    if (error != GL_NO_ERROR) {
        if (!result.status.empty())
            result.status += ", ";
        result.status += GlErrorName(error);
    }
    if (result.status.empty())
        result.status = "framebuffer incomplete";
    return result;
}

void DeleteFramebufferCandidate(std::uint32_t fbo, std::uint32_t colour, std::uint32_t depthStencil) {
    // Drop the binding before deleting. The candidate or the retired target may be current.
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    DeleteGlTarget(static_cast<GLuint>(fbo), static_cast<GLuint>(colour), static_cast<GLuint>(depthStencil));
}

} // namespace

ShaderEffect::~ShaderEffect() {
    ReleaseChannelTextures();
    if (m_shaderProgram != 0) glDeleteProgram(m_shaderProgram);
    DeleteGlTarget(m_fboID, m_fboTextureID, m_rboID);
}

GLuint ShaderEffect::GetOutputTexture() const {
    return m_fboTextureID;
}

bool ShaderEffect::GetOutputSize(int& width, int& height) const {
    if (m_fboTextureID == 0 || m_fboWidth <= 0 || m_fboHeight <= 0)
        return false;
    width = m_fboWidth;
    height = m_fboHeight;
    return true;
}

void ShaderEffect::ResizeFrameBuffer(int width, int height) {
    auto report = [&](const std::string& status) {
        if (!m_fboFailure.Remember(width, height, status))
            return;
        std::cerr << "Framebuffer resize failed for '" << name << "' at "
                  << width << "x" << height << ": " << status << std::endl;
    };

    // A minimized window is 0x0. Leave the last complete target and its size.
    if (width <= 0 || height <= 0) {
        report("invalid size");
        return;
    }

    FramebufferTarget current;
    current.fbo = m_fboID;
    current.colour = m_fboTextureID;
    current.depthStencil = m_rboID;
    current.width = m_fboWidth;
    current.height = m_fboHeight;
    current.complete = m_fboID != 0 && m_fboTextureID != 0 && m_rboID != 0;

    const FramebufferResizeResult result = ResizeTarget(
        current, width, height,
        AllocateFramebufferCandidate,
        InspectFramebufferCandidate,
        DeleteFramebufferCandidate);

    m_fboID = static_cast<GLuint>(result.target.fbo);
    m_fboTextureID = static_cast<GLuint>(result.target.colour);
    m_rboID = static_cast<GLuint>(result.target.depthStencil);
    m_fboWidth = result.target.width;
    m_fboHeight = result.target.height;

    if (result.ok)
        m_fboFailure.Clear();
    else if (!result.error.empty())
        report(result.error);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

int ShaderEffect::GetInputPinCount() const {
    return m_inputs.size();
}

void ShaderEffect::SetInputEffect(int pinIndex, Effect* inputEffect) {
    if (pinIndex >= 0 && static_cast<size_t>(pinIndex) < m_inputs.size()) {
        m_inputs[static_cast<size_t>(pinIndex)] = inputEffect;
        if (!m_deferTextureSync)
            SyncChannelTextures();
    }
}

Effect* ShaderEffect::GetInputEffect(int pinIndex) const {
    if (pinIndex < 0 || static_cast<size_t>(pinIndex) >= m_inputs.size())
        return nullptr;
    return m_inputs[static_cast<size_t>(pinIndex)];
}

void ShaderEffect::EnsureInputPinCount(size_t count) {
    // Shadertoy scenes can restore a saved four-pin list. A standard shader's
    // pin count comes from its declared iChannelN lines when the source commits.
    if (!m_isShadertoyMode)
        return;
    if (m_inputs.size() < count)
        m_inputs.resize(count, nullptr);
}

void ShaderEffect::SetShaderPinUnlink(ShaderPinUnlinkFn unlink) {
    s_pinUnlink = unlink;
}

const std::string& ShaderEffect::LoadNotice() const {
    if (m_textureNotice.empty())
        return m_loadNotice;
    m_shownNotice = m_loadNotice;
    if (!m_shownNotice.empty())
        m_shownNotice += "\n";
    m_shownNotice += m_textureNotice;
    return m_shownNotice;
}

void ShaderEffect::ReleaseChannelTextures() {
    for (TextureLease& lease : m_channelLease)
        ReleaseCachedTexture(lease);
}

const SamplerDeclaration* ShaderEffect::DeclarationFor(int channel) const {
    const SamplerDeclaration* found = nullptr;
    for (const SamplerDeclaration& decl : m_samplerDecls) {
        if (decl.channel == channel)
            found = &decl;
    }
    return found;
}

std::string ShaderEffect::ChannelSourceLabel(int channel) const {
    if (channel >= 0 && static_cast<size_t>(channel) < m_inputs.size() && m_inputs[static_cast<size_t>(channel)] != nullptr)
        return "Linked: " + m_inputs[static_cast<size_t>(channel)]->name;
    if (channel < 0 || channel >= 4)
        return "Empty";
    if (m_overrides[static_cast<size_t>(channel)].set && !m_overrides[static_cast<size_t>(channel)].texture.empty())
        return "Picked: " + m_overrides[static_cast<size_t>(channel)].texture;
    if (!m_isShadertoyMode) {
        const SamplerDeclaration* decl = DeclarationFor(channel);
        if (decl != nullptr && decl->hasDefault && !decl->defaultPath.empty())
            return "Default: " + decl->defaultPath;
    }
    return "Empty";
}

void ShaderEffect::SetTexturePick(int channel, const ManifestTexture& entry) {
    if (channel < 0 || channel >= 4)
        return;
    TextureOverrideSpec spec;
    spec.pin = channel;
    spec.set = true;
    spec.texture = entry.id;
    spec.wrap = entry.wrap;
    spec.filter = entry.filter;
    m_overrides[static_cast<size_t>(channel)] = spec;
    if (!m_deferTextureSync)
        SyncChannelTextures();
}

void ShaderEffect::ClearTexturePick(int channel) {
    if (channel < 0 || channel >= 4)
        return;
    m_overrides[static_cast<size_t>(channel)] = TextureOverrideSpec{};
    if (!m_deferTextureSync)
        SyncChannelTextures();
}

void ShaderEffect::SyncChannelTextures() {
    m_samplerDecls = ParseSamplerDeclarations(m_shaderSourceCode);

    std::array<bool, 4> parseErrorNow{};
    for (const SamplerDeclaration& decl : m_samplerDecls) {
        if (decl.channel >= 0 && decl.channel < 4 && decl.parseError)
            parseErrorNow[static_cast<size_t>(decl.channel)] = true;
    }
    for (int channel = 0; channel < 4; ++channel) {
        const size_t index = static_cast<size_t>(channel);
        if (parseErrorNow[index] && !m_parseErrorLogged[index]) {
            LogTextureLine("Shader '" + name + "' iChannel" + std::to_string(channel)
                + ": texture comment is not valid JSON. No default texture.");
        }
        m_parseErrorLogged[index] = parseErrorNow[index];
        m_pinWarning[index].clear();
        if (parseErrorNow[index])
            m_pinWarning[index] = "Texture comment is not valid JSON.";
    }

    struct Pending {
        bool want = false;
        std::string spec;
        std::string path;
        TextureWrap wrap = TextureWrap::Repeat;
        TextureFilter filter = TextureFilter::Mipmap;
    };
    std::array<Pending, 4> pending{};
    for (int channel = 0; channel < 4; ++channel) {
        const size_t index = static_cast<size_t>(channel);
        if (index >= m_inputs.size() || m_inputs[index] != nullptr)
            continue;
        Pending& slot = pending[index];
        if (m_overrides[index].set && !m_overrides[index].texture.empty()) {
            slot.want = true;
            slot.spec = m_overrides[index].texture;
            slot.wrap = m_overrides[index].wrap;
            slot.filter = m_overrides[index].filter;
        } else if (!m_isShadertoyMode) {
            const SamplerDeclaration* decl = DeclarationFor(channel);
            if (decl != nullptr && decl->hasDefault && !decl->defaultPath.empty()) {
                slot.want = true;
                slot.spec = decl->defaultPath;
                slot.wrap = decl->wrap;
                slot.filter = decl->filter;
            }
        }
        if (slot.want)
            slot.path = ResolveAppTexture(slot.spec);
    }

    // Acquire every new lease before releasing the old ones, so a shared texture stays loaded.
    std::array<TextureLease, 4> fresh{};
    for (int channel = 0; channel < 4; ++channel) {
        const size_t index = static_cast<size_t>(channel);
        const Pending& slot = pending[index];
        if (!slot.want)
            continue;
        fresh[index] = AcquireCachedTexture(slot.path, slot.wrap, slot.filter);
        if (fresh[index].ok && fresh[index].id != 0)
            continue;
        const std::string shown = slot.path.empty() ? slot.spec : slot.path;
        m_pinWarning[index] = "Could not load texture '" + slot.spec + "'.";
        ReportTextureWarningOnce(
            name + "\n" + std::to_string(channel) + "\n" + shown,
            "Shader '" + name + "' iChannel" + std::to_string(channel) + ": could not load '" + shown + "'.");
    }

    for (TextureLease& lease : m_channelLease)
        ReleaseCachedTexture(lease);
    m_channelLease = fresh;

    m_textureNotice.clear();
    for (int channel = 0; channel < 4; ++channel) {
        const std::string& warning = m_pinWarning[static_cast<size_t>(channel)];
        if (warning.empty())
            continue;
        if (!m_textureNotice.empty())
            m_textureNotice += "\n";
        m_textureNotice += "iChannel" + std::to_string(channel) + ": " + warning;
    }
}

void ShaderEffect::RememberSourceStamp() {
    if (!HotReloadEligible(m_origin))
        return;
    std::error_code ec;
    const auto stamp = std::filesystem::last_write_time(m_origin.locator, ec);
    if (!ec)
        m_lastWriteTime = stamp;
}

bool ShaderEffect::LoadShaderFromFile(const std::string& filePath) {
    std::string loadError;
    const std::string text = LoadShaderSourceFile(filePath, loadError);
    if (!loadError.empty()) {
        m_compileErrorLog = "File load error: " + loadError;
        m_lastApplyCommitted = false;
        return false;
    }
    const ShaderOrigin previousOrigin = m_origin;
    const std::string previousPath = m_shaderFilePath;
    SetSourceFilePath(filePath);
    m_carryAfterParse.clear();
    m_deserialized_controls = nlohmann::json();
    ApplyTransactional(text, nullptr);
    if (!m_lastApplyCommitted) {
        m_origin = previousOrigin;
        m_shaderFilePath = previousPath;
        return false;
    }
    std::error_code stampError;
    const auto stamp = std::filesystem::last_write_time(filePath, stampError);
    if (!stampError)
        m_lastWriteTime = stamp;
    return true;
}

bool ShaderEffect::LoadShaderFromSource(const std::string& sourceCode) {
    // Refreshing or importing text must not replace a file path or a Shadertoy id.
    m_origin = OriginAfterLoadingText(m_origin);
    if (m_origin.kind == ShaderOriginKind::None || m_origin.locator.empty())
        m_origin = MakeDynamicOrigin();
    m_shaderFilePath = m_origin.locator;
    m_pendingText = sourceCode;
    m_hasPendingText = true;
    return true;
}

void ShaderEffect::Load() {
    m_loadNotice.clear();
    if (m_fboWidth > 0 && m_fboHeight > 0) {
        ResizeFrameBuffer(m_fboWidth, m_fboHeight);
    }

    std::string text;
    const std::vector<ShaderControlState>* carry = nullptr;
    if (m_hasPendingText) {
        text = m_pendingText;
        m_pendingText.clear();
        m_hasPendingText = false;
        m_carryAfterParse.clear();
        m_deserialized_controls = nlohmann::json();
    } else {
        LoadedShaderFields saved;
        saved.ok = true;
        saved.hasSnapshot = m_hasSnapshot;
        saved.appliedSource = m_snapshotSource;
        saved.inlineSource = m_inlineSource.empty() ? m_shaderSourceCode : m_inlineSource;
        saved.locator = m_shaderFilePath;
        saved.origin = m_origin;

        std::string diskText;
        bool diskOk = false;
        if (HotReloadEligible(m_origin)) {
            std::string loadError;
            diskText = LoadShaderSourceFile(m_origin.locator, loadError);
            diskOk = loadError.empty();
        }
        const SnapshotPlan plan = PlanSnapshotLoad(saved, diskText, diskOk);
        m_loadNotice = plan.notice;
        if (plan.action == SnapshotPlan::Action::ReadLocator) {
            if (!diskOk) {
                std::string loadError;
                LoadShaderSourceFile(m_shaderFilePath, loadError);
                m_compileErrorLog = "File load error during Load(): " + loadError;
                m_shaderLoaded = m_shaderProgram != 0;
                m_lastApplyCommitted = false;
                m_hasSnapshot = false;
                m_inlineSource.clear();
                RememberSourceStamp();
                return;
            }
            text = diskText;
        } else if (plan.action == SnapshotPlan::Action::Empty || plan.source.empty()) {
            m_compileErrorLog = "Shader source code for " + name + " is empty. Cannot load.";
            m_shaderLoaded = false;
            m_lastApplyCommitted = false;
            m_hasSnapshot = false;
            m_inlineSource.clear();
            RememberSourceStamp();
            return;
        } else {
            text = plan.source;
        }
        if (!m_carryAfterParse.empty())
            carry = &m_carryAfterParse;
    }

    ApplyTransactional(text, carry);
    m_carryAfterParse.clear();
    m_hasSnapshot = false;
    m_inlineSource.clear();
    m_snapshotSource.clear();
    RememberSourceStamp();
}

void ShaderEffect::ApplyShaderCode(const std::string& newShaderCode) {
    // A successful recompile goes back to the source defaults. Saved values are a separate layer.
    m_carryAfterParse.clear();
    m_deserialized_controls = nlohmann::json();
    ApplyTransactional(newShaderCode, nullptr);
}

void ShaderEffect::SetShadertoyMode(bool mode) {
    // Mode follows mainImage in the source at commit time. Flipping it here used to
    // resize pins before that compile, so a failed apply dropped links the running program still used.
    (void)mode;
}

void ShaderEffect::AdvanceClock(const ShaderClockStep& step) {
    // The clock uses the target (fValue). Per-uniform "smooth" and Perform Glide
    // both ease what is uploaded and do not scale the clock.
    // A missing control, including one hidden because its #if branches can't be
    // told apart, leaves speed at 1.0. That is the same as a shader with no u_speed.
    float speed = 1.0f;
    for (const auto& control : m_shadertoyUniformControls) {
        if (control.name == "u_speed")
            speed = control.fValue;
    }
    // Phases sync to iTime before it steps, so one made mid-run starts level with it.
    // Each phase then takes the same step at u_speed times its slider's target.
    const std::vector<ShaderPhaseRate> rates = PhaseRates();
    m_phases.sync(rates, m_clock.seconds());
    m_phases.apply(step, static_cast<double>(speed), rates);
    m_clock.apply(step, static_cast<double>(speed));
    m_time = static_cast<float>(m_clock.seconds());
}

std::vector<ShaderPhaseRate> ShaderEffect::PhaseRates() const {
    // The slider's target (fValue), as u_speed uses, so Glide is not applied twice.
    std::vector<ShaderPhaseRate> rates;
    rates.reserve(m_phaseSlots.size());
    for (const PhaseSlot& slot : m_phaseSlots) {
        double rate = 0.0;
        for (const auto& control : m_shadertoyUniformControls) {
            if (control.name == slot.decl.driver) {
                rate = static_cast<double>(control.fValue);
                break;
            }
        }
        rates.push_back(ShaderPhaseRate{slot.decl.target, rate});
    }
    return rates;
}

void ShaderEffect::RebuildPhaseDrivers() {
    m_phaseSlots.clear();
    std::vector<PhaseDriverInput> inputs;
    inputs.reserve(m_shadertoyUniformControls.size());
    for (const auto& control : m_shadertoyUniformControls) {
        PhaseDriverInput input;
        input.name = control.name;
        input.glslType = control.glslType;
        if (control.metadata.is_object() && control.metadata.contains("drivesPhase")) {
            input.present = true;
            const auto& value = control.metadata["drivesPhase"];
            if (value.is_string()) {
                input.isString = true;
                input.target = value.get<std::string>();
            }
        }
        inputs.push_back(std::move(input));
    }
    const PhaseDriverScan scan = ScanPhaseDrivers(inputs);
    for (const std::string& warning : scan.warnings)
        m_uniformWarnings.push_back(warning);
    if (scan.drivers.empty())
        return;

    // A phase uniform is written by the app, so it gets no slider, group or bind.
    // Without a JSON comment it was never a control. With one, it is dropped here,
    // before defaults, locks and binds are set up from the list.
    std::vector<ShaderToyUniformControl> kept;
    kept.reserve(m_shadertoyUniformControls.size());
    for (auto& control : m_shadertoyUniformControls) {
        bool isTarget = false;
        for (const PhaseDriver& driver : scan.drivers) {
            if (driver.target == control.name)
                isTarget = true;
        }
        if (!isTarget)
            kept.push_back(std::move(control));
    }
    m_shadertoyUniformControls = std::move(kept);
    for (const PhaseDriver& driver : scan.drivers) {
        PhaseSlot slot;
        slot.decl = driver;
        m_phaseSlots.push_back(slot);
    }
}

void ShaderEffect::Update(float currentTime) {
    (void)currentTime;
    // Colour cycle and palette sync write targets. Glide runs after them so this
    // frame eases toward the target they just set.

    if (m_colorCycleState.isEnabled) {
        m_colorCycleState.cycleTime += m_deltaTime * m_colorCycleState.speed;
        for (auto& control : m_shadertoyUniformControls) {
            if (control.name == "u_objectColor") { // Or another designated target uniform for cycling
                // Fix: GetGradientColor expects float* output
                float color[3];
                GetGradientColor(m_colorCycleState.cycleTime, color);
                control.v3Value[0] = color[0];
                control.v3Value[1] = color[1];
                control.v3Value[2] = color[2];
                break;
            }
        }
    }

    // REAL-TIME PALETTE SYNCHRONIZATION
    // Continuously sync secondary palette controls from primary gradients
    updatePaletteSync();
    ApplyControlGlide();
}

bool ShaderEffect::GlideActive() {
    return GlideTauFromPercent(s_glidePercent) > 0.0f;
}

void ShaderEffect::SetGlidePercent(float percent) {
    s_glidePercent = ClampGlidePercent(percent);
}

float ShaderEffect::GlidePercent() {
    return s_glidePercent;
}

void ShaderEffect::ApplyControlGlide() {
    // Hold-to-ramp already wrote the target this frame. This step is the only ease.
    // The old per-frame "smooth" factor runs only while Glide is off, and only for floats.
    const float tau = GlideTauFromPercent(s_glidePercent);
    const bool gliding = tau > 0.0f;
    for (ShaderToyUniformControl& control : m_shadertoyUniformControls) {
        if (control.glslType == "float") {
            const float minValue = control.metadata.value("min", 0.0f);
            const float maxValue = control.metadata.value("max", 1.0f);
            const FloatEaseSample step = AdvanceFloatValue(control.fCurrentValue, control.fValue, m_deltaTime, tau,
                control.smooth, minValue, maxValue);
            control.fCurrentValue = step.displayed;
            continue;
        }
        if (control.glslType == "bool")
            continue;
        if (control.glslType == "int") {
            const int minValue = control.metadata.value("min", 0);
            const int maxValue = control.metadata.value("max", 100);
            auto found = m_intGlide.find(control.name);
            if (found == m_intGlide.end()) {
                IntGlideDisplayed seeded;
                seeded.displayed = static_cast<float>(control.iValue);
                seeded.uploaded = control.iValue;
                found = m_intGlide.emplace(control.name, seeded).first;
            }
            IntGlideDisplayed& memory = found->second;
            if (!gliding) {
                memory.displayed = static_cast<float>(control.iValue);
                memory.uploaded = control.iValue;
            } else {
                const IntGlideSample step = StepIntGlide(memory.displayed, control.iValue, m_deltaTime, tau, minValue, maxValue);
                memory.displayed = step.displayed;
                memory.uploaded = step.uploaded;
            }
            continue;
        }
        const int count = control.glslType == "vec2" ? 2 : control.glslType == "vec4" ? 4 : control.glslType == "vec3" ? 3 : 0;
        if (count == 0)
            continue;
        float* values = control.glslType == "vec2" ? control.v2Value : control.glslType == "vec4" ? control.v4Value : control.v3Value;
        auto found = m_vecGlide.find(control.name);
        if (found == m_vecGlide.end()) {
            std::array<float, 4> seeded = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int index = 0; index < count; ++index)
                seeded[static_cast<size_t>(index)] = values[index];
            found = m_vecGlide.emplace(control.name, seeded).first;
        }
        std::array<float, 4>& displayed = found->second;
        const float minValue = control.isColor ? 0.0f : control.metadata.value("min", 0.0f);
        const float maxValue = control.isColor ? 1.0f : control.metadata.value("max", 1.0f);
        if (control.isColor && count >= 3 && gliding) {
            // A colour eases in OKLCH, along the shortest hue path, so a hue sweep passes through
            // clean colours instead of a muddy grey. Alpha eases as a plain number.
            const ColourRgb from = {displayed[0], displayed[1], displayed[2]};
            const ColourRgb to = {values[0], values[1], values[2]};
            const ColourRgb next = StepColourGlide(from, to, m_deltaTime, tau);
            for (size_t index = 0; index < 3; ++index)
                displayed[index] = next[index];
            if (count == 4)
                displayed[3] = StepGlide(displayed[3], values[3], m_deltaTime, tau, minValue, maxValue).displayed;
            continue;
        }
        for (int index = 0; index < count; ++index) {
            float& channel = displayed[static_cast<size_t>(index)];
            if (!gliding)
                channel = values[index];
            else
                channel = StepGlide(channel, values[index], m_deltaTime, tau, minValue, maxValue).displayed;
        }
    }
}

void ShaderEffect::Render() {
    if (!m_shaderLoaded || m_shaderProgram == 0 || m_fboID == 0) {
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_fboID);
    glViewport(0, 0, m_fboWidth, m_fboHeight);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glUseProgram(m_shaderProgram);

    // Link, then a library pick or declared default, then the shared 1x1 stand-in.
    // The stand-in uploads iChannelResolution as vec3(0) and iChannelN_active as false.
    GLint samplerLocs[] = {m_iChannel0SamplerLoc, m_iChannel1SamplerLoc, m_iChannel2SamplerLoc, m_iChannel3SamplerLoc};
    GLint activeLocs[] = {m_iChannel0ActiveLoc, m_iChannel1ActiveLoc, m_iChannel2ActiveLoc, m_iChannel3ActiveLoc};
    float channelResolution[12] = {};
    for (int i = 0; i < 4; ++i) {
        GLuint texture = s_dummyTexture;
        bool active = false;
        int width = 0;
        int height = 0;
        const size_t index = static_cast<size_t>(i);
        const bool linked = index < m_inputs.size() && m_inputs[index] != nullptr;
        if (linked) {
            Effect* input = m_inputs[index];
            const GLuint inputTexture = input->GetOutputTexture();
            if (inputTexture != 0) {
                texture = inputTexture;
                active = true;
                if (!input->GetOutputSize(width, height)) {
                    glActiveTexture(GL_TEXTURE0 + i);
                    glBindTexture(GL_TEXTURE_2D, texture);
                    GLint texWidth = 0;
                    GLint texHeight = 0;
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &texWidth);
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &texHeight);
                    width = texWidth;
                    height = texHeight;
                }
            }
        } else if (m_channelLease[index].ok && m_channelLease[index].id != 0) {
            texture = static_cast<GLuint>(m_channelLease[index].id);
            active = true;
            width = m_channelLease[index].width;
            height = m_channelLease[index].height;
        }

        if (samplerLocs[i] != -1) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, texture);
            glUniform1i(samplerLocs[i], i);
        }
        if (activeLocs[i] != -1)
            glUniform1i(activeLocs[i], active ? 1 : 0);
        if (active) {
            channelResolution[i * 3] = static_cast<float>(width);
            channelResolution[i * 3 + 1] = static_cast<float>(height);
            channelResolution[i * 3 + 2] = 1.0f;
        }
    }
    if (m_iChannelResolutionLoc != -1)
        glUniform3fv(m_iChannelResolutionLoc, 4, channelResolution);

    // Set uniforms from parsed controls. A location from an older program is not uploaded.
    // Glide uploads the eased value. With Glide off, a "smooth" float still uploads
    // fCurrentValue and every other control uploads its target, as before.
    const bool gliding = GlideActive();
    for (auto& control : m_shadertoyUniformControls) {
        if (control.location != -1 && control.programGeneration == m_programGeneration) {
            if (control.glslType == "float") {
                const float uploaded = (gliding || control.smooth) ? control.fCurrentValue : control.fValue;
                glUniform1f(control.location, uploaded);
            } else if (control.glslType == "int") {
                int uploaded = control.iValue;
                if (gliding) {
                    const auto found = m_intGlide.find(control.name);
                    if (found != m_intGlide.end())
                        uploaded = found->second.uploaded;
                }
                glUniform1i(control.location, uploaded);
            } else if (control.glslType == "vec2" || control.glslType == "vec3" || control.glslType == "vec4") {
                const int count = control.glslType == "vec2" ? 2 : control.glslType == "vec4" ? 4 : 3;
                const float* source = control.glslType == "vec2" ? control.v2Value : control.glslType == "vec4" ? control.v4Value : control.v3Value;
                float stored[4];
                if (gliding) {
                    const auto found = m_vecGlide.find(control.name);
                    if (found != m_vecGlide.end()) {
                        for (int index = 0; index < count; ++index)
                            stored[index] = found->second[static_cast<size_t>(index)];
                        source = stored;
                    }
                }
                if (count == 2)
                    glUniform2fv(control.location, 1, source);
                else if (count == 4)
                    glUniform4fv(control.location, 1, source);
                else
                    glUniform3fv(control.location, 1, source);
            } else if (control.glslType == "bool") {
                glUniform1i(control.location, control.bValue);
            }
        }
    }

    // drivesPhase targets. The phase is written as iTime is. A target the program does
    // not declare or keep active has location -1 and is skipped (logged once at link time).
    if (!m_phaseSlots.empty()) {
        m_phases.sync(PhaseRates(), m_clock.seconds());
        for (const PhaseSlot& slot : m_phaseSlots) {
            double phase = 0.0;
            if (slot.location != -1 && slot.programGeneration == m_programGeneration
                && m_phases.value(slot.decl.target, phase)) {
                glUniform1f(slot.location, static_cast<float>(phase));
            }
        }
    }

    if (m_isShadertoyMode) {
        if (m_iResolutionLocation != -1) glUniform3f(m_iResolutionLocation, (float)m_fboWidth, (float)m_fboHeight, (float)m_fboWidth / (float)m_fboHeight);
        if (m_iTimeLocation != -1) glUniform1f(m_iTimeLocation, m_time);
        if (m_iTimeDeltaLocation != -1) glUniform1f(m_iTimeDeltaLocation, m_deltaTime);
        if (m_iFrameLocation != -1) glUniform1i(m_iFrameLocation, m_frameCount);
        if (m_iMouseLocation != -1) glUniform4fv(m_iMouseLocation, 1, m_mouseState);
    } else {
        if (m_iResolutionLocation != -1) glUniform2f(m_iResolutionLocation, (float)m_fboWidth, (float)m_fboHeight);
        if (m_iTimeLocation != -1) glUniform1f(m_iTimeLocation, m_time);
    }
    if (m_iAudioAmpLoc != -1) {
        glUniform1f(m_iAudioAmpLoc, m_audioAmp);
    }
    // iAudioBands: the raw normalised band vector (this lookup was missing entirely before
    // the band contract - the uniform was never uploaded, so every shader that declared it
    // read a permanent zero).
    if (m_iAudioBandsLoc != -1) {
        glUniform4fv(m_iAudioBandsLoc, 1, m_audioBands.data());
    }
    if (m_iAudioBandsAttLoc != -1) {
        glUniform4fv(m_iAudioBandsAttLoc, 1, m_audioBandsAtt.data());
    }

    if (m_iCameraPositionLocation != -1) {
        glUniform3fv(m_iCameraPositionLocation, 1, glm::value_ptr(m_cameraPosition));
    }
    if (m_iCameraMatrixLocation != -1) {
        glUniformMatrix4fv(m_iCameraMatrixLocation, 1, GL_FALSE, glm::value_ptr(m_cameraMatrix));
    }

    if (m_iLightPositionLocation != -1) {
        glUniform3fv(m_iLightPositionLocation, 1, glm::value_ptr(m_lightPosition));
    }

    Renderer::RenderQuad();
}

void ShaderEffect::SetAudioAmplitude(float amp) {
    m_audioAmp = amp;
}

void ShaderEffect::SetAudioBands(const std::array<float, 4>& bands) {
    m_audioBands = bands;
}

void ShaderEffect::SetAudioBandsAtt(const std::array<float, 4>& bandsAtt) {
    m_audioBandsAtt = bandsAtt;
}

void ShaderEffect::SetCameraState(const glm::vec3& pos, const glm::mat4& viewMatrix) {
    m_cameraPosition = pos;
    m_cameraMatrix = viewMatrix;
}

void ShaderEffect::SetLightPosition(const glm::vec3& pos) {
    m_lightPosition = pos;
}

void ShaderEffect::SetMouseState(float x, float y, float click_x, float click_y) {
    m_mouseState[0] = x; m_mouseState[1] = y; m_mouseState[2] = click_x; m_mouseState[3] = click_y;
}

void ShaderEffect::SetDisplayResolution(int width, int height) {
    m_currentDisplayWidth = width; m_currentDisplayHeight = height;
}

std::string ShaderEffect::LoadShaderSourceFile(const std::string& filePath, std::string& errorMsg) {
    errorMsg.clear();
    std::ifstream shaderFile;
    std::stringstream shaderStream;
    shaderFile.exceptions(std::ifstream::failbit | std::ifstream::badbit);
    try {
        shaderFile.open(filePath);
        shaderStream << shaderFile.rdbuf();
        shaderFile.close();
    } catch (const std::ifstream::failure& e) {
        errorMsg = "ERROR::SHADER::FILE_NOT_SUCCESSFULLY_READ: " + filePath + " - " + e.what();
        return "";
    }
    return shaderStream.str();
}

static std::string LoadPassthroughVertexShaderSource(std::string& errorMsg) {
    const char* vsPath = "shaders/passthrough.vert";
    std::ifstream vsFile;
    std::stringstream vsStream;
    vsFile.exceptions(std::ifstream::failbit | std::ifstream::badbit);
    try {
        vsFile.open(vsPath);
        vsStream << vsFile.rdbuf();
        vsFile.close();
    } catch (std::ifstream::failure& e) {
        errorMsg = "CRITICAL: Vertex shader (" + std::string(vsPath) + ") load failed: " + e.what();
        return "";
    }
    errorMsg.clear();
    return vsStream.str();
}

static GLuint CompileShader(const char* source, GLenum type, std::string& errorLogString) {
    errorLogString.clear();
    if (!source || std::string(source).empty()) {
        errorLogString = "ERROR::SHADER::COMPILE_EMPTY_SOURCE Type: " + std::to_string(type);
        return 0;
    }
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    int success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLint logLength;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
        std::vector<char> infoLog(logLength > 0 ? logLength + 1 : 257);
        glGetShaderInfoLog(shader, static_cast<GLsizei>(infoLog.size()-1), NULL, infoLog.data());
        errorLogString = "ERROR::SHADER::COMPILE_FAIL (" + std::string(type == GL_VERTEX_SHADER ? "VERTEX" : "FRAGMENT") + ")\n" + infoLog.data();
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint CreateShaderProgram(GLuint vertexShaderID, GLuint fragmentShaderID, std::string& errorLogString) {
    errorLogString.clear();
    if (vertexShaderID == 0 || fragmentShaderID == 0) {
        errorLogString = "ERROR::PROGRAM::LINK_INVALID_SHADER_ID - One or both shaders failed to compile.";
        if (vertexShaderID != 0) glDeleteShader(vertexShaderID);
        if (fragmentShaderID != 0) glDeleteShader(fragmentShaderID);
        return 0;
    }
    GLuint program = glCreateProgram();
    glAttachShader(program, vertexShaderID);
    glAttachShader(program, fragmentShaderID);
    glLinkProgram(program);

    int success;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        GLint logLength;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
        std::vector<char> infoLog(logLength > 0 ? logLength + 1 : 257);
        glGetProgramInfoLog(program, static_cast<GLsizei>(infoLog.size()-1), NULL, infoLog.data());
        errorLogString = "ERROR::PROGRAM::LINK_FAIL\n" + std::string(infoLog.data());
        glDeleteProgram(program);
        program = 0;
    }

    glDetachShader(program, vertexShaderID);
    glDetachShader(program, fragmentShaderID);
    glDeleteShader(vertexShaderID);
    glDeleteShader(fragmentShaderID);

    return program;
}

void ShaderEffect::RenderUI() {
    // The Perform panel stays on the sliders: no details or Shadertoy toggle here
    // (Shadertoy Mode lives in File and the Shader Editor). Compile errors still show.
    if (!m_shaderLoaded && !m_compileErrorLog.empty()) {
        ImGui::TextColored(ImVec4(1.f, 0.f, 0.f, 1.f), "Shader Error:");
        ImGui::TextWrapped("%s", m_compileErrorLog.c_str());
        ImGui::Separator();
    }

    if (ImGui::CollapsingHeader("Textures###Inputs##EffectInputs")) {
        const TextureManifest& library = TextureLibrary();
        for (size_t i = 0; i < m_inputs.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::Text("iChannel%zu", i);
            ImGui::SameLine();
            ImGui::TextUnformatted(ChannelSourceLabel(static_cast<int>(i)).c_str());
            if (i < 4) {
                if (!m_pinWarning[i].empty())
                    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f), "%s", m_pinWarning[i].c_str());

                if (!library.ok) {
                    ImGui::TextDisabled("textures/manifest.json not found");
                } else if (ImGui::BeginCombo("Library", m_overrides[i].set ? m_overrides[i].texture.c_str() : "Choose texture")) {
                    for (const std::string& category : library.categories) {
                        if (!category.empty())
                            ImGui::TextDisabled("%s", category.c_str());
                        for (const ManifestTexture& entry : library.entries) {
                            if (entry.category != category)
                                continue;
                            const bool selected = m_overrides[i].set && m_overrides[i].texture == entry.id;
                            if (ImGui::Selectable(entry.id.c_str(), selected))
                                SetTexturePick(static_cast<int>(i), entry);
                        }
                        ImGui::Separator();
                    }
                    ImGui::EndCombo();
                }
                const bool pickSet = m_overrides[i].set;
                if (!pickSet)
                    ImGui::BeginDisabled();
                if (ImGui::Button("Clear pick"))
                    ClearTexturePick(static_cast<int>(i));
                if (!pickSet)
                    ImGui::EndDisabled();
            }

            if (m_inputs[i]) {
                if (ImGui::Button("Unlink"))
                    SetInputEffect(static_cast<int>(i), nullptr);
                const GLuint textureID = static_cast<GLuint>(PreviewLinkedTexture(m_inputs[i]));
                if (textureID != 0) {
                    ImGui::Image((void*)(intptr_t)textureID, ImVec2(64, 64), ImVec2(0,1), ImVec2(1,0)); // Flipped UVs for OpenGL texture
                }
            } else {
                if (ImGui::Button("Load Texture")) {
                    SetChannelPendingTextureLoad(static_cast<int>(i));
                    NotifyTextureDialogOpened(id, static_cast<int>(i));
                    ImGuiFileDialog::Instance()->OpenDialog("LoadTextureForIChannelDlgKey", "Choose Texture File", ".png,.jpg,.jpeg,.bmp,.tga", IGFD::FileDialogConfig{".", "", "", 1, nullptr, ImGuiFileDialogFlags_None, {}, 250.0f, {}});
                }
            }
            ImGui::PopID();
            ImGui::Separator();
        }
    }

    RenderParsedUniformsUI();
}

bool ShaderEffect::IsShadertoyMode() const {
    return m_isShadertoyMode;
}

namespace {

std::string ExplicitGroupText(const ShaderToyUniformControl& control) {
    if (!control.metadata.is_object())
        return {};
    const auto found = control.metadata.find("group");
    if (found == control.metadata.end() || !found->is_string())
        return {};
    return found->get<std::string>();
}

SliderValueState ShaderValueStateFrom(const ShaderToyUniformControl& control) {
    SliderValueState state;
    state.fValue = control.fValue;
    state.fCurrentValue = control.fCurrentValue;
    state.iValue = control.iValue;
    state.bValue = control.bValue;
    for (int index = 0; index < 2; ++index)
        state.v2[index] = control.v2Value[index];
    for (int index = 0; index < 3; ++index)
        state.v3[index] = control.v3Value[index];
    for (int index = 0; index < 4; ++index)
        state.v4[index] = control.v4Value[index];
    state.paletteMode = control.paletteMode;
    state.harmony = control.selectedHarmonyType;
    state.gradientMode = control.gradientMode;
    return state;
}

void ApplyShaderValueState(ShaderToyUniformControl& control, const SliderValueState& state) {
    control.fValue = state.fValue;
    control.fCurrentValue = state.fCurrentValue;
    control.iValue = state.iValue;
    control.bValue = state.bValue;
    for (int index = 0; index < 2; ++index)
        control.v2Value[index] = state.v2[index];
    for (int index = 0; index < 3; ++index)
        control.v3Value[index] = state.v3[index];
    for (int index = 0; index < 4; ++index)
        control.v4Value[index] = state.v4[index];
    control.paletteMode = state.paletteMode;
    control.selectedHarmonyType = state.harmony;
    control.gradientMode = state.gradientMode;
}

int ClampedHarmony(int harmony) {
    const int last = static_cast<int>(ColorPaletteGenerator::HarmonyType::Square);
    if (harmony < 0 || harmony > last)
        return 0;
    return harmony;
}

float BindControlWidth(const std::string& caption) {
    const float height = ImGui::GetFrameHeight();
    const float text = ImGui::CalcTextSize(caption.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    return std::max(height, text);
}

float MidiControlsWidth(const std::string& learnCaption, const std::string& badge) {
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    float width = BindControlWidth(learnCaption);
    if (!badge.empty())
        width += gap + BindControlWidth(badge);
    return width;
}

float ValueRowWidth(bool showButtons, float bindWidth, float midiWidth, float indicatorWidth) {
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    if (showButtons) {
        const float button = ImGui::GetFrameHeight();
        // L, R, the key-bind button, the MIDI learn button, and the gaps between them.
        // midiWidth already includes the badge and the gap in front of it.
        return std::max(1.0f, ImGui::GetContentRegionAvail().x - 2.0f * button - bindWidth - midiWidth - 4.0f * gap);
    }
    if (indicatorWidth > 0.0f)
        return std::max(1.0f, ImGui::GetContentRegionAvail().x - indicatorWidth - gap);
    return std::max(1.0f, ImGui::GetContentRegionAvail().x);
}

std::string JoinRampNumbers(const float* values, int count) {
    std::string text;
    for (int index = 0; index < count; ++index) {
        if (index > 0)
            text += ", ";
        text += FormatRampNumber(values[index]);
    }
    return text;
}

int ComponentUnderItem(int count) {
    if (count <= 1)
        return 0;
    const float minX = ImGui::GetItemRectMin().x;
    const float width = ImGui::GetItemRectMax().x - minX;
    if (!(width > 0.0f))
        return 0;
    int index = static_cast<int>((ImGui::GetIO().MousePos.x - minX) / width * static_cast<float>(count));
    if (index < 0)
        index = 0;
    if (index >= count)
        index = count - 1;
    return index;
}

std::vector<glm::vec3> HeaderSwatchColors(const ShaderToyUniformControl& control) {
    if (control.paletteMode == 1 && control.gradientMode && !control.gradientColors.empty())
        return control.gradientColors;
    if (control.paletteMode == 1 && !control.generatedPalette.empty())
        return control.generatedPalette;
    if (control.paletteMode == 1) {
        const glm::vec3 base(control.v3Value[0], control.v3Value[1], control.v3Value[2]);
        const auto harmony = static_cast<ColorPaletteGenerator::HarmonyType>(ClampedHarmony(control.selectedHarmonyType));
        const std::vector<glm::vec3> generated = ColorPaletteGenerator::GeneratePalette(base, harmony, 5);
        if (!generated.empty())
            return generated;
    }
    return {glm::vec3(control.v3Value[0], control.v3Value[1], control.v3Value[2])};
}

void DrawHeaderSwatches(const std::vector<glm::vec3>& colors) {
    if (colors.empty())
        return;
    const int shown = std::min(static_cast<int>(colors.size()), 5);
    const float box = 10.0f;
    const float gap = 2.0f;
    const ImVec2 headerMin = ImGui::GetItemRectMin();
    const ImVec2 headerMax = ImGui::GetItemRectMax();
    const float row = static_cast<float>(shown) * box + static_cast<float>(shown - 1) * gap;
    float x = headerMax.x - ImGui::GetStyle().FramePadding.x - row;
    const float minX = headerMin.x + ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.x * 2.0f;
    if (x < minX)
        x = minX;
    const float y = headerMin.y + (headerMax.y - headerMin.y - box) * 0.5f;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (int index = 0; index < shown; ++index) {
        const size_t source = shown == 1
            ? 0
            : static_cast<size_t>(index) * (colors.size() - 1) / static_cast<size_t>(shown - 1);
        const glm::vec3& color = colors[source];
        const ImVec2 minCorner(x, y);
        const ImVec2 maxCorner(x + box, y + box);
        draw->AddRectFilled(minCorner, maxCorner, ImGui::ColorConvertFloat4ToU32(ImVec4(color.x, color.y, color.z, 1.0f)));
        draw->AddRect(minCorner, maxCorner, ImGui::GetColorU32(ImVec4(0.0f, 0.0f, 0.0f, 0.85f)));
        x += box + gap;
    }
}

} // namespace

void ShaderEffect::RememberDeclaredDefaults() {
    // Parser output is still the shader's declared values. Sync and saved overlays come later.
    m_declaredDefaults.clear();
    for (const ShaderToyUniformControl& control : m_shadertoyUniformControls)
        m_declaredDefaults[control.name] = ShaderValueStateFrom(control);
}

void ShaderEffect::RetainSliderLocks() {
    std::vector<std::string> names;
    names.reserve(m_shadertoyUniformControls.size());
    for (const ShaderToyUniformControl& control : m_shadertoyUniformControls)
        names.push_back(control.name);
    m_sliderLocks.Retain(id, names);
}

void ShaderEffect::RebuildPaletteFromBase(ShaderToyUniformControl& control) {
    if (!control.isPalette || control.paletteMode != 1)
        return;
    const glm::vec3 base(control.v3Value[0], control.v3Value[1], control.v3Value[2]);
    const auto harmony = static_cast<ColorPaletteGenerator::HarmonyType>(ClampedHarmony(control.selectedHarmonyType));
    control.generatedPalette = ColorPaletteGenerator::GeneratePalette(base, harmony, 5);
    if (control.gradientMode)
        control.gradientColors = ColorPaletteGenerator::GenerateGradient(control.generatedPalette, 10);
    else
        control.gradientColors.clear();
    ++control.paletteRevision;
}

void ShaderEffect::ResetUniformToDeclared(ShaderToyUniformControl& control) {
    const auto found = m_declaredDefaults.find(control.name);
    if (found == m_declaredDefaults.end())
        return;
    // The target becomes the declared default even when the slider is locked.
    // While Glide is on, the displayed float stays put and eases there. Int and
    // vector displayed values live in the glide maps, which this does not clear.
    const float keptDisplayed = control.fCurrentValue;
    SliderValueState live = ShaderValueStateFrom(control);
    ApplyDeclaredSliderValue(live, found->second);
    ApplyShaderValueState(control, live);
    if (GlideActive())
        control.fCurrentValue = keptDisplayed;
    control.generatedPalette.clear();
    control.gradientColors.clear();
    ++control.paletteRevision;
    RebuildPaletteFromBase(control);
}

void ShaderEffect::ClaimPerformWheel() {
    // SetItemUsingMouseWheel claims the last item when that item is hovered.
    // SetKeyOwner covers a colour editor made of several items, where the last item is not the one under the cursor.
    ImGui::SetItemUsingMouseWheel();
    ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, ImGui::GetID("##wheel"));
    m_performWheelClaimed = true;
}

void ShaderEffect::HandleUniformHover(ShaderToyUniformControl& control, bool hovered, int componentIndex) {
    const bool locked = m_sliderLocks.IsLocked(id, control.name);
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
        ImGui::OpenPopup("##sliderMenu");
    if (!hovered || locked)
        return;

    ClaimPerformWheel();
    const int notches = WheelNotches(ImGui::GetIO().MouseWheel);
    if (notches == 0)
        return;
    const NudgeModifier modifier = NudgeModifierFromKeys(ImGui::GetIO().KeyShift, ImGui::GetIO().KeyCtrl);
    if (control.glslType == "bool") {
        // One notch toggles. Zero notches leave the checkbox alone. Bools do not glide.
        control.bValue = NudgeBool(control.bValue, notches);
    } else if (control.glslType == "int") {
        const int next = NudgeInt(control.iValue, control.metadata.value("min", 0), control.metadata.value("max", 100), modifier, notches);
        SetTarget(control.iValue, next, locked);
    } else if (control.glslType == "float") {
        const float next = NudgeFloat(control.fValue, control.metadata.value("min", 0.0f), control.metadata.value("max", 1.0f), modifier, notches);
        SetTarget(control.fValue, next, locked);
    } else if (control.glslType == "vec2" || control.glslType == "vec3" || control.glslType == "vec4") {
        // Drag rows nudge the component under the cursor. Colour editors nudge every channel in 0..1.
        const bool color = control.isColor;
        const float minValue = color ? 0.0f : control.metadata.value("min", 0.0f);
        const float maxValue = color ? 1.0f : control.metadata.value("max", 1.0f);
        const int count = control.glslType == "vec2" ? 2 : control.glslType == "vec4" ? 4 : 3;
        float* values = control.glslType == "vec2" ? control.v2Value : control.glslType == "vec4" ? control.v4Value : control.v3Value;
        float next[4];
        for (int index = 0; index < count; ++index)
            next[index] = values[index];
        NudgeFloatComponents(next, count, color ? -1 : componentIndex, minValue, maxValue, modifier, notches);
        SetTargetComponents(values, next, count, locked);
        // Colour editors nudge every channel, so the keyboard keeps that as "all" (-1).
        m_vecRampComponent[control.name] = color ? -1 : componentIndex;
        if (control.isPalette && control.paletteMode == 1)
            RebuildPaletteFromBase(control);
    }
}

void ShaderEffect::DrawLockButton(const std::string& uniformName) {
    const bool locked = m_sliderLocks.IsLocked(id, uniformName);
    const float size = ImGui::GetFrameHeight();
    if (locked) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    }
    if (ImGui::Button("L##lock", ImVec2(size, size)))
        m_sliderLocks.Toggle(id, uniformName);
    if (locked)
        ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered()) {
        if (locked)
            ImGui::SetTooltip("Unlock this slider");
        else
            ImGui::SetTooltip("Lock this slider");
    }
}

void ShaderEffect::DrawResetButton(ShaderToyUniformControl& control) {
    const float size = ImGui::GetFrameHeight();
    if (ImGui::Button("R##reset", ImVec2(size, size)))
        ResetUniformToDeclared(control);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Reset to the shader default");
}

void ShaderEffect::SetPerformBindUi(BindSession* session, std::string* status) {
    s_bindSession = session;
    s_bindStatus = status;
}

std::string ShaderEffect::BindCaption(const ShaderToyUniformControl& control) const {
    if (s_bindSession != nullptr && s_bindSession->Listening() && s_bindSession->NodeId() == id && s_bindSession->UniformName() == control.name)
        return "...";
    const std::optional<SliderKeyPair> pair = m_keybinds.Find(id, control.name);
    if (!pair.has_value())
        return "B";
    return KeyToken(pair->down) + " / " + KeyToken(pair->up);
}

void ShaderEffect::DrawBindButton(const ShaderToyUniformControl& control) {
    const std::string caption = BindCaption(control);
    const float height = ImGui::GetFrameHeight();
    const float width = BindControlWidth(caption);
    const bool listening = caption == "...";
    if (listening) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    }
    const std::string button = caption + "###bind";
    const bool clicked = ImGui::Button(button.c_str(), ImVec2(width, height));
    if (listening)
        ImGui::PopStyleColor(2);

    const std::string label = control.metadata.value("label", control.name);
    if (s_bindSession != nullptr && s_bindStatus != nullptr) {
        if (clicked)
            *s_bindStatus = s_bindSession->Begin(id, control.name, label);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
            *s_bindStatus = s_bindSession->UseNextPair(id, control.name, label, m_keybinds);
    }
    if (ImGui::IsItemHovered()) {
        const std::optional<KeyPair> next = NextSuggestedPair(m_keybinds, id);
        std::string tip = "Bind two keys. Click, press the down key, then the up key. Esc cancels.";
        if (next.has_value())
            tip += " Right-click to use " + KeyToken(next->down) + " / " + KeyToken(next->up) + ".";
        else
            tip += " The suggested pairs are in use. Press any two free keys.";
        ImGui::SetTooltip("%s", tip.c_str());
    }
}

void ShaderEffect::SetPerformMidiUi(MidiLearnSession* session, std::string* status) {
    s_midiLearn = session;
    s_midiStatus = status;
}

namespace {
bool IsColourControl(const ShaderToyUniformControl& control) {
    return control.isColor && (control.glslType == "vec3" || control.glslType == "vec4");
}

// The Set to max and Set to min button slots drive the harmony on a colour.
std::string ButtonActionLabel(const ShaderToyUniformControl& control, MidiButtonAction action) {
    if (IsColourControl(control)) {
        if (action == MidiButtonAction::SetMax)
            return "Harmony next";
        if (action == MidiButtonAction::SetMin)
            return "Harmony previous";
    }
    return MidiButtonActionName(action);
}
} // namespace

std::string ShaderEffect::MidiLearnCaption(const ShaderToyUniformControl& control) const {
    if (s_midiLearn != nullptr && s_midiLearn->Listening() && s_midiLearn->NodeId() == id
        && (s_midiLearn->UniformName() == control.name
            || (IsColourControl(control) && s_midiLearn->UniformName().rfind(control.name + "#", 0) == 0)))
        return "...";
    return "M";
}

std::string ShaderEffect::MidiBadgeText(const ShaderToyUniformControl& control) const {
    const std::optional<MidiBinding> binding = m_midi.Find(id, control.name);
    // Colour dials bound apart from hue: "br" brightness, "sat" saturation.
    const auto dialMarks = [&](std::string badge) {
        if (!IsColourControl(control))
            return badge;
        if (m_midi.Find(id, MidiColourDialUniform(control.name, MidiColourDial::Brightness)).has_value())
            badge += std::string(badge.empty() ? "" : " ") + "br";
        if (m_midi.Find(id, MidiColourDialUniform(control.name, MidiColourDial::Saturation)).has_value())
            badge += std::string(badge.empty() ? "" : " ") + "sat";
        return badge;
    };
    if (!binding.has_value())
        return dialMarks({});
    std::string badge;
    if (binding->hasCc) {
        badge = FormatCcBadge(binding->channel, binding->cc);
        if (MidiEncoderIsRelative(binding->encoder))
            badge += " rel";
    } else if (binding->hasBend) {
        badge = FormatBendBadge(binding->bendChannel);
    } else if (binding->hasNote) {
        badge = FormatNoteBadge(binding->noteChannel, binding->note);
    }
    // Strip buttons from the auto-bind are one mark, "S5". Any other button bind is a short
    // mark after the value bind: "1:19 rel S5 +max/rst".
    std::string marks;
    bool stripButtons = false;
    for (const MidiButtonBind& button : binding->buttons)
        stripButtons = stripButtons || (button.has && button.autoBound);
    if (stripButtons) {
        const std::optional<int> strip = MidiStripFromBinding(*binding);
        if (strip.has_value())
            badge += std::string(badge.empty() ? "" : " ") + "S" + std::to_string(*strip + 1);
    }
    for (int index = 0; index < kMidiButtonActionCount; ++index) {
        if (!binding->buttons[static_cast<size_t>(index)].has || binding->buttons[static_cast<size_t>(index)].autoBound)
            continue;
        marks += marks.empty() ? "" : "/";
        marks += MidiButtonActionMark(static_cast<MidiButtonAction>(index));
    }
    if (!marks.empty())
        badge += std::string(badge.empty() ? "" : " ") + "+" + marks;
    return dialMarks(badge);
}

std::string ShaderEffect::ClearMidiBinding(const ShaderToyUniformControl& control, const std::string& label) {
    if (s_midiLearn != nullptr && s_midiLearn->Listening() && s_midiLearn->NodeId() == id && s_midiLearn->UniformName() == control.name)
        s_midiLearn->Cancel();
    // A colour's brightness and saturation binds go with it.
    const bool dials = m_midi.ClearColourDials(id, control.name);
    if (!m_midi.Clear(id, control.name) && !dials)
        return FormatMidiNoneStatus(label);
    return FormatMidiClearedStatus(label);
}

void ShaderEffect::DrawMidiLearnButton(const ShaderToyUniformControl& control) {
    const std::string caption = MidiLearnCaption(control);
    const float height = ImGui::GetFrameHeight();
    const float width = BindControlWidth(caption);
    const bool listening = caption == "...";
    if (listening) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    }
    const std::string button = caption + "###midi";
    const bool clicked = ImGui::Button(button.c_str(), ImVec2(width, height));
    if (listening)
        ImGui::PopStyleColor(2);

    const std::string label = control.metadata.value("label", control.name);
    if (s_midiLearn != nullptr && s_midiStatus != nullptr) {
        if (clicked)
            *s_midiStatus = s_midiLearn->Begin(id, control.name, label, control.glslType == "bool");
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
            *s_midiStatus = ClearMidiBinding(control, label);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("MIDI learn. Click, then move a knob or fader. Esc, or click again, cancels. Right-click to unbind.");
    }

    const std::string badge = MidiBadgeText(control);
    if (badge.empty())
        return;
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::SameLine(0.0f, gap);
    const std::string badgeButton = badge + "###midibadge";
    ImGui::Button(badgeButton.c_str(), ImVec2(BindControlWidth(badge), height));
    if (s_midiLearn != nullptr && s_midiStatus != nullptr && ImGui::IsItemClicked(ImGuiMouseButton_Right))
        *s_midiStatus = ClearMidiBinding(control, label);
    if (ImGui::IsItemHovered()) {
        std::string tip = "Right-click to unbind this MIDI control";
        const std::optional<MidiBinding> binding = m_midi.Find(id, control.name);
        if (binding.has_value()) {
            for (int index = 0; index < kMidiButtonActionCount; ++index) {
                const MidiButtonBind& button = binding->buttons[static_cast<size_t>(index)];
                if (button.has)
                    tip += std::string("\n") + ButtonActionLabel(control, static_cast<MidiButtonAction>(index)) + ": " + FormatNoteBadge(button.channel, button.note);
            }
        }
        ImGui::SetTooltip("%s", tip.c_str());
    }
}

SliderControlMarks ShaderEffect::MarksFor(const ShaderToyUniformControl& control) const {
    SliderControlMarks marks;
    marks.locked = m_sliderLocks.IsLocked(id, control.name);
    marks.keyBound = m_keybinds.Find(id, control.name).has_value();
    marks.midiBound = m_midi.Find(id, control.name).has_value()
        || (IsColourControl(control)
            && (m_midi.Find(id, MidiColourDialUniform(control.name, MidiColourDial::Brightness)).has_value()
                || m_midi.Find(id, MidiColourDialUniform(control.name, MidiColourDial::Saturation)).has_value()));
    return marks;
}

void ShaderEffect::DrawSliderContextMenu(ShaderToyUniformControl& control) {
    if (!ImGui::BeginPopup("##sliderMenu"))
        return;
    const std::string label = control.metadata.value("label", control.name);
    const bool locked = m_sliderLocks.IsLocked(id, control.name);
    if (ImGui::MenuItem(locked ? "Unlock" : "Lock"))
        m_sliderLocks.Toggle(id, control.name);
    if (ImGui::MenuItem("Reset"))
        ResetUniformToDeclared(control);
    if (ImGui::MenuItem("Bind key...")) {
        if (s_bindSession != nullptr && s_bindStatus != nullptr)
            *s_bindStatus = s_bindSession->Begin(id, control.name, label);
    }
    const bool colourControl = IsColourControl(control);
    if (ImGui::MenuItem(colourControl ? "MIDI bind hue (strip)..." : "MIDI bind...")) {
        if (s_midiLearn != nullptr && s_midiStatus != nullptr)
            *s_midiStatus = s_midiLearn->Begin(id, control.name, label, control.glslType == "bool");
    }
    if (ImGui::IsItemHovered() && colourControl)
        ImGui::SetTooltip("Move a strip's knob or fader. A knob becomes hue and the strip's fader brightness, and M, S, R and the select button follow (harmony next and previous, reset, lock). Turn this off in View > MIDI > Auto-bind strip buttons.");
    if (colourControl && ImGui::BeginMenu("MIDI bind dial")) {
        const MidiColourDial dials[] = {MidiColourDial::Brightness, MidiColourDial::Saturation};
        for (MidiColourDial dial : dials) {
            const std::string dialName = MidiColourDialUniform(control.name, dial);
            const bool dialBound = m_midi.Find(id, dialName).has_value();
            std::string caption = std::string(dial == MidiColourDial::Brightness ? "Brightness" : "Saturation") + (dialBound ? " (bound)" : "") + "...";
            if (ImGui::MenuItem((caption + "###dial" + dialName).c_str())) {
                if (s_midiLearn != nullptr && s_midiStatus != nullptr)
                    *s_midiStatus = s_midiLearn->Begin(id, dialName, label + " " + MidiColourDialName(dial), false);
            }
            if (dialBound && ImGui::MenuItem(("Clear " + std::string(MidiColourDialName(dial)) + "###clear" + dialName).c_str())) {
                m_midi.Clear(id, dialName);
                if (s_midiStatus != nullptr)
                    *s_midiStatus = label + ": " + MidiColourDialName(dial) + " bind cleared";
            }
        }
        ImGui::EndMenu();
    }
    const std::optional<MidiBinding> midiBinding = m_midi.Find(id, control.name);
    if (midiBinding.has_value() && midiBinding->hasCc) {
        // Absolute reads the value as a position. The relative modes read an endless knob.
        if (ImGui::BeginMenu("MIDI knob mode")) {
            const MidiEncoder choices[] = {MidiEncoder::Absolute, MidiEncoder::RelativeSignedBit,
                MidiEncoder::RelativeTwosComplement, MidiEncoder::RelativeOffset};
            for (MidiEncoder choice : choices) {
                if (ImGui::MenuItem(MidiEncoderName(choice), nullptr, midiBinding->encoder == choice)) {
                    m_midi.SetEncoder(id, control.name, choice);
                    if (s_midiLearn != nullptr)
                        s_midiLearn->StopVerifying();
                    if (s_midiStatus != nullptr)
                        *s_midiStatus = FormatMidiEncoderStatus(label, choice);
                }
            }
            ImGui::EndMenu();
        }
    }
    // One note per action, each learned on its own. A press (velocity above 0) fires it.
    if (ImGui::BeginMenu("Button bind")) {
        for (int index = 0; index < kMidiButtonActionCount; ++index) {
            const MidiButtonAction action = static_cast<MidiButtonAction>(index);
            const MidiButtonBind bound = midiBinding.has_value() ? midiBinding->buttons[static_cast<size_t>(index)] : MidiButtonBind{};
            std::string caption = ButtonActionLabel(control, action);
            if (bound.has)
                caption += "   " + FormatNoteBadge(bound.channel, bound.note);
            if (ImGui::MenuItem((caption + "###btn" + std::to_string(index)).c_str())) {
                if (s_midiLearn != nullptr && s_midiStatus != nullptr)
                    *s_midiStatus = s_midiLearn->BeginButton(id, control.name, label, action);
            }
        }
        bool anyBound = false;
        if (midiBinding.has_value()) {
            for (const MidiButtonBind& button : midiBinding->buttons)
                anyBound = anyBound || button.has;
        }
        if (anyBound && ImGui::BeginMenu("Clear button bind")) {
            for (int index = 0; index < kMidiButtonActionCount; ++index) {
                if (!midiBinding->buttons[static_cast<size_t>(index)].has)
                    continue;
                const MidiButtonAction action = static_cast<MidiButtonAction>(index);
                if (ImGui::MenuItem(ButtonActionLabel(control, action).c_str())) {
                    m_midi.ClearButton(id, control.name, action);
                    if (s_midiStatus != nullptr)
                        *s_midiStatus = label + ": " + ButtonActionLabel(control, action) + " button cleared";
                }
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (midiBinding.has_value() || (colourControl && m_midi.Find(id, MidiColourDialUniform(control.name, MidiColourDial::Brightness)).has_value())) {
        if (ImGui::MenuItem("Clear MIDI bind")) {
            if (s_midiStatus != nullptr)
                *s_midiStatus = ClearMidiBinding(control, label);
            else
                ClearMidiBinding(control, label);
        }
    }
    ImGui::EndPopup();
}

void ShaderEffect::DrawSliderAccessories(ShaderToyUniformControl& control, bool sameLine) {
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    if (ShowPerformSliderControls()) {
        if (sameLine)
            ImGui::SameLine(0.0f, gap);
        DrawLockButton(control.name);
        ImGui::SameLine(0.0f, gap);
        DrawResetButton(control);
        ImGui::SameLine(0.0f, gap);
        DrawBindButton(control);
        ImGui::SameLine(0.0f, gap);
        DrawMidiLearnButton(control);
    } else {
        const SliderControlMarks marks = MarksFor(control);
        const std::string text = SliderControlIndicatorText(marks);
        if (!text.empty()) {
            if (sameLine)
                ImGui::SameLine(0.0f, gap);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", SliderControlIndicatorTooltip(marks).c_str());
        }
    }
    DrawSliderContextMenu(control);
}

void ShaderEffect::SyncKeybindsToControls() {
    std::vector<std::string> names;
    names.reserve(m_shadertoyUniformControls.size());
    for (const ShaderToyUniformControl& control : m_shadertoyUniformControls)
        names.push_back(control.name);
    if (!m_pendingKeybinds.is_null()) {
        LoadKeybindsFromJson(m_keybinds, id, m_pendingKeybinds, names);
        m_pendingKeybinds = nullptr;
    }
    m_keybinds.Retain(id, names);

    const auto dropMissing = [&](auto& memory) {
        for (auto it = memory.begin(); it != memory.end();) {
            bool live = false;
            for (const std::string& name : names) {
                if (name == it->first) {
                    live = true;
                    break;
                }
            }
            if (!live)
                it = memory.erase(it);
            else
                ++it;
        }
    };
    dropMissing(m_intRampAccum);
    dropMissing(m_vecRampComponent);
    dropMissing(m_boolHold);
    dropMissing(m_intGlide);
    dropMissing(m_vecGlide);
}

std::vector<std::string> ShaderEffect::MidiBindNames() const {
    std::vector<std::string> names;
    names.reserve(m_shadertoyUniformControls.size());
    for (const ShaderToyUniformControl& control : m_shadertoyUniformControls) {
        names.push_back(control.name);
        if (IsColourControl(control)) {
            names.push_back(MidiColourDialUniform(control.name, MidiColourDial::Brightness));
            names.push_back(MidiColourDialUniform(control.name, MidiColourDial::Saturation));
        }
    }
    return names;
}

void ShaderEffect::SyncMidiBindingsToControls() {
    const std::vector<std::string> names = MidiBindNames();
    if (!m_pendingMidi.is_null()) {
        LoadMidiBindingsFromJson(m_midi, id, m_pendingMidi, names);
        m_pendingMidi = nullptr;
    }
    m_midi.Retain(id, names);
}

void ShaderEffect::RampHeldKeys(float deltaTime, bool shift, bool ctrl, bool textInput,
    bool (*keyDown)(int key, void* user), void* user, std::string& status) {
    if (keyDown == nullptr)
        return;
    const NudgeModifier modifier = NudgeModifierFromKeys(shift, ctrl);
    for (ShaderToyUniformControl& control : m_shadertoyUniformControls) {
        const std::optional<SliderKeyPair> pair = m_keybinds.Find(id, control.name);
        if (!pair.has_value())
            continue;
        const std::string label = control.metadata.value("label", control.name);
        m_keybinds.SetDisplayName(id, control.name, label);
        const bool downHeld = keyDown(pair->down, user);
        const bool upHeld = keyDown(pair->up, user);
        const bool locked = m_sliderLocks.IsLocked(id, control.name);

        if (control.glslType == "bool") {
            // A press sets the checkbox. Down is off, up is on. Holding does not repeat.
            BoolKeyHold& hold = m_boolHold[control.name];
            const bool downEdge = downHeld && !hold.down;
            const bool upEdge = upHeld && !hold.up;
            hold.down = downHeld;
            hold.up = upHeld;
            if (locked || textInput)
                continue;
            BoolKeyPress press = BoolKeyPress::None;
            if (downEdge && upEdge)
                press = BoolKeyPress::Both;
            else if (upEdge)
                press = BoolKeyPress::Up;
            else if (downEdge)
                press = BoolKeyPress::Down;
            if (press == BoolKeyPress::None)
                continue;
            control.bValue = ApplyBoolPress(control.bValue, press);
            const int key = (press == BoolKeyPress::Down) ? pair->down : pair->up;
            status = FormatMovedStatus(label, control.bValue ? "on" : "off", key);
            continue;
        }

        if (locked || textInput || downHeld == upHeld)
            continue;
        const int direction = upHeld ? 1 : -1;
        const int key = upHeld ? pair->up : pair->down;
        // Ramp the target only. ApplyControlGlide eases the uploaded value on
        // the same frame, so the ramp rate itself is not smoothed.

        if (control.glslType == "float") {
            const float minValue = control.metadata.value("min", 0.0f);
            const float maxValue = control.metadata.value("max", 1.0f);
            const FloatRamp ramp = RampFloat(control.fValue, minValue, maxValue, modifier, direction, deltaTime, false, false);
            SetTarget(control.fValue, ramp.value, locked);
            status = FormatMovedStatus(label, FormatRampNumber(control.fValue), key);
        } else if (control.glslType == "int") {
            const int minValue = control.metadata.value("min", 0);
            const int maxValue = control.metadata.value("max", 100);
            float& accumulated = m_intRampAccum[control.name];
            const IntRamp ramp = RampInt(control.iValue, minValue, maxValue, modifier, direction, deltaTime, accumulated, false, false);
            SetTarget(control.iValue, ramp.value, locked);
            accumulated = ramp.accumulated;
            status = FormatMovedStatus(label, std::to_string(control.iValue), key);
        } else if (control.glslType == "vec2" || control.glslType == "vec3" || control.glslType == "vec4") {
            const bool color = control.isColor;
            const float minValue = color ? 0.0f : control.metadata.value("min", 0.0f);
            const float maxValue = color ? 1.0f : control.metadata.value("max", 1.0f);
            const int count = control.glslType == "vec2" ? 2 : control.glslType == "vec4" ? 4 : 3;
            float* values = control.glslType == "vec2" ? control.v2Value : control.glslType == "vec4" ? control.v4Value : control.v3Value;
            const auto remembered = m_vecRampComponent.find(control.name);
            int component = RampComponentToUse(remembered != m_vecRampComponent.end(), remembered == m_vecRampComponent.end() ? 0 : remembered->second);
            if (component >= count)
                component = 0;
            float next[4];
            for (int index = 0; index < count; ++index)
                next[index] = values[index];
            const ComponentRamp ramp = RampFloatComponents(next, count, component, minValue, maxValue, modifier, direction, deltaTime, false, false);
            const bool wrote = SetTargetComponents(values, next, count, locked);
            if (ramp.changed && wrote && control.isPalette && control.paletteMode == 1)
                RebuildPaletteFromBase(control);
            status = FormatMovedStatus(label, JoinRampNumbers(values, count), key);
        }
    }
}

void ShaderEffect::ApplyMidiEvent(const MidiEvent& event, std::string& status) {
    const bool cc = event.kind == MidiEventKind::Cc;
    const bool bend = event.kind == MidiEventKind::PitchBend;
    const bool note = event.kind == MidiEventKind::NoteOn || event.kind == MidiEventKind::NoteOff;
    if (!cc && !bend && !note)
        return;
    // A button bind fires on a press only. The release, and velocity 0, do nothing.
    if (MidiButtonFires(event)) {
        for (ShaderToyUniformControl& control : m_shadertoyUniformControls) {
            const std::optional<MidiBinding> binding = m_midi.Find(id, control.name);
            if (!binding.has_value())
                continue;
            const std::optional<MidiButtonAction> action = MidiButtonFor(*binding, event);
            if (!action.has_value())
                continue;
            RunMidiButton(control, *action, status);
            return;
        }
    }
    // A colour's brightness and saturation binds are kept apart from its hue bind.
    if (cc || bend) {
        for (ShaderToyUniformControl& control : m_shadertoyUniformControls) {
            if (!IsColourControl(control))
                continue;
            for (MidiColourDial dial : {MidiColourDial::Brightness, MidiColourDial::Saturation}) {
                const std::string dialName = MidiColourDialUniform(control.name, dial);
                const std::optional<MidiBinding> dialBinding = m_midi.Find(id, dialName);
                if (!dialBinding.has_value())
                    continue;
                if (cc && !(dialBinding->hasCc && dialBinding->channel == event.channel && dialBinding->cc == event.number))
                    continue;
                if (bend && !(dialBinding->hasBend && dialBinding->bendChannel == event.channel))
                    continue;
                const bool relative = cc && MidiEncoderIsRelative(dialBinding->encoder);
                const int steps = relative ? DecodeRelativeSteps(dialBinding->encoder, event.value) : 0;
                if (relative && steps == 0)
                    return;
                const std::string badge = bend ? FormatBendBadge(event.channel) : FormatCcBadge(event.channel, event.number);
                ApplyColourDial(control, dial, relative, steps, bend ? BendToNorm(event.value) : CcToNorm(event.value), badge, status);
                return;
            }
        }
    }
    for (ShaderToyUniformControl& control : m_shadertoyUniformControls) {
        const std::optional<MidiBinding> binding = m_midi.Find(id, control.name);
        if (!binding.has_value())
            continue;
        if (cc) {
            if (!binding->hasCc || binding->channel != event.channel || binding->cc != event.number)
                continue;
        } else if (bend) {
            if (!binding->hasBend || binding->bendChannel != event.channel)
                continue;
        } else {
            if (!binding->hasNote || binding->noteChannel != event.channel || binding->note != event.number)
                continue;
            // A note drives a checkbox. Numbers stay CC and pitch bend only.
            if (control.glslType != "bool") {
                if (event.kind == MidiEventKind::NoteOn)
                    status = control.metadata.value("label", control.name) + " is a number slider. Use right-click > Button bind for a note.";
                return;
            }
        }

        const std::string label = control.metadata.value("label", control.name);
        m_midi.SetDisplayName(id, control.name, label);
        const bool locked = m_sliderLocks.IsLocked(id, control.name);
        if (note) {
            if (!ApplyNoteBool(control.bValue, event.kind == MidiEventKind::NoteOn, locked))
                return;
            status = label + "  " + std::string(control.bValue ? "on" : "off") + "  MIDI " + FormatNoteBadge(event.channel, event.number);
            return;
        }

        // The target moves. ApplyControlGlide eases the uploaded value, including u_speed's picture.
        // AdvanceClock still reads the u_speed target.
        const std::string badge = bend ? FormatBendBadge(event.channel) : FormatCcBadge(event.channel, event.number);
        // A relative knob sends steps. Every other message is a position.
        const bool relative = cc && MidiEncoderIsRelative(binding->encoder);
        const int steps = relative ? DecodeRelativeSteps(binding->encoder, event.value) : 0;
        if (relative && steps == 0)
            return;
        const float norm = bend ? BendToNorm(event.value) : CcToNorm(event.value);
        const float sensitivity = MidiSensitivity();

        if (control.glslType == "bool") {
            const bool next = relative ? steps > 0 : (bend ? MapBendToBool(event.value) : MapCcToBool(event.value));
            if (locked || next == control.bValue)
                return;
            control.bValue = next;
            status = label + "  " + std::string(control.bValue ? "on" : "off") + "  MIDI " + badge;
            return;
        }
        if (control.glslType == "float") {
            const float before = control.fValue;
            const float minValue = control.metadata.value("min", 0.0f);
            const float maxValue = control.metadata.value("max", 1.0f);
            if (relative)
                ApplyRelativeFloat(control.fValue, steps, minValue, maxValue, sensitivity, locked);
            else
                SetTarget(control.fValue, MapNormToFloat(norm, minValue, maxValue), locked);
            if (control.fValue != before)
                status = label + "  " + FormatRampNumber(control.fValue) + "  MIDI " + badge;
            return;
        }
        if (control.glslType == "int") {
            const int before = control.iValue;
            const int minValue = control.metadata.value("min", 0);
            const int maxValue = control.metadata.value("max", 100);
            if (relative)
                ApplyRelativeInt(control.iValue, steps, minValue, maxValue, sensitivity, locked);
            else
                SetTarget(control.iValue, MapNormToInt(norm, minValue, maxValue), locked);
            if (control.iValue != before)
                status = label + "  " + std::to_string(control.iValue) + "  MIDI " + badge;
            return;
        }
        if (IsColourControl(control)) {
            // A colour's own bind is its hue. A relative knob wraps round the wheel, an absolute one maps to it.
            ApplyColourDial(control, MidiColourDial::Hue, relative, steps, norm, badge, status);
            return;
        }
        if (control.glslType == "vec2" || control.glslType == "vec3" || control.glslType == "vec4") {
            const bool color = control.isColor;
            const float minValue = color ? 0.0f : control.metadata.value("min", 0.0f);
            const float maxValue = color ? 1.0f : control.metadata.value("max", 1.0f);
            const int count = control.glslType == "vec2" ? 2 : control.glslType == "vec4" ? 4 : 3;
            float* values = control.glslType == "vec2" ? control.v2Value : control.glslType == "vec4" ? control.v4Value : control.v3Value;
            float next[4];
            if (relative) {
                const float delta = MidiRelativeDelta(steps, minValue, maxValue, sensitivity);
                float low = minValue;
                float high = maxValue;
                if (!std::isfinite(low) || !std::isfinite(high) || low > high) {
                    low = 0.0f;
                    high = 1.0f;
                }
                for (int index = 0; index < count; ++index)
                    next[index] = std::min(high, std::max(low, values[index] + delta));
            } else {
                const float mapped = MapNormToFloat(norm, minValue, maxValue);
                for (int index = 0; index < count; ++index)
                    next[index] = mapped;
            }
            if (!SetTargetComponents(values, next, count, locked))
                return;
            if (control.isPalette && control.paletteMode == 1)
                RebuildPaletteFromBase(control);
            status = label + "  " + JoinRampNumbers(values, count) + "  MIDI " + badge;
            return;
        }
        return;
    }
}

void ShaderEffect::RunMidiButton(ShaderToyUniformControl& control, MidiButtonAction action, std::string& status) {
    const std::string label = control.metadata.value("label", control.name);
    const std::string badge = [&]() {
        const std::optional<MidiBinding> binding = m_midi.Find(id, control.name);
        const MidiButtonBind button = binding.has_value() ? binding->buttons[static_cast<size_t>(action)] : MidiButtonBind{};
        return FormatNoteBadge(button.channel, button.note);
    }();
    if (action == MidiButtonAction::ToggleLock) {
        m_sliderLocks.Toggle(id, control.name);
        status = label + (m_sliderLocks.IsLocked(id, control.name) ? "  locked" : "  unlocked") + "  MIDI " + badge;
        return;
    }
    if (action == MidiButtonAction::Reset) {
        // The target returns to the declared default, locked or not. Glide eases the picture.
        ResetUniformToDeclared(control);
        status = label + "  reset  MIDI " + badge;
        return;
    }
    if (IsColourControl(control)) {
        // On a colour the max and min buttons step the palette's harmony instead.
        StepHarmonyByMidi(control, action == MidiButtonAction::SetMax ? 1 : -1, badge, status);
        return;
    }
    // Max and min write the target, so Glide still applies, and a locked slider stays put.
    const bool locked = m_sliderLocks.IsLocked(id, control.name);
    const float t = action == MidiButtonAction::SetMax ? 1.0f : 0.0f;
    const char* word = action == MidiButtonAction::SetMax ? "max" : "min";
    if (control.glslType == "bool") {
        if (!locked)
            control.bValue = action == MidiButtonAction::SetMax;
    } else if (control.glslType == "int") {
        SetTarget(control.iValue, MapNormToInt(t, control.metadata.value("min", 0), control.metadata.value("max", 100)), locked);
    } else if (control.glslType == "float") {
        SetTarget(control.fValue, MapNormToFloat(t, control.metadata.value("min", 0.0f), control.metadata.value("max", 1.0f)), locked);
    } else if (control.glslType == "vec2" || control.glslType == "vec3" || control.glslType == "vec4") {
        const bool color = control.isColor;
        const float mapped = MapNormToFloat(t, color ? 0.0f : control.metadata.value("min", 0.0f), color ? 1.0f : control.metadata.value("max", 1.0f));
        const int count = control.glslType == "vec2" ? 2 : control.glslType == "vec4" ? 4 : 3;
        float* values = control.glslType == "vec2" ? control.v2Value : control.glslType == "vec4" ? control.v4Value : control.v3Value;
        const float next[4] = {mapped, mapped, mapped, mapped};
        if (SetTargetComponents(values, next, count, locked) && control.isPalette && control.paletteMode == 1)
            RebuildPaletteFromBase(control);
    } else {
        return;
    }
    status = label + "  " + word + (locked ? " (locked)" : "") + "  MIDI " + badge;
}

void ShaderEffect::ApplyColourDial(ShaderToyUniformControl& control, MidiColourDial dial, bool relative, int steps, float norm,
    const std::string& badge, std::string& status) {
    if (m_sliderLocks.IsLocked(id, control.name))
        return;
    const int count = control.glslType == "vec4" ? 4 : 3;
    float* live = count == 4 ? control.v4Value : control.v3Value;
    ColourDialState& state = m_colourDials[control.name];
    // Anything else may have changed the colour since the last dial move (the picker, Reset, sync).
    SyncColourDial(state, ColourRgb{live[0], live[1], live[2]});
    const float sensitivity = MidiSensitivity();
    ColourRgb rgb;
    std::string what;
    if (dial == MidiColourDial::Hue) {
        // One click is a hundredth of the wheel at sensitivity 1, wrapping past 360.
        rgb = relative ? ColourDialAddHue(state, MidiRelativeDelta(steps, 0.0f, 360.0f, sensitivity)) : ColourDialSetHueNorm(state, norm);
        what = "hue " + std::to_string(static_cast<int>(std::lround(state.hue))) + "\xC2\xB0";
    } else if (dial == MidiColourDial::Brightness) {
        rgb = relative ? ColourDialAddBrightness(state, MidiRelativeDelta(steps, 0.0f, 1.0f, sensitivity)) : ColourDialSetBrightness(state, norm);
        what = "brightness " + FormatRampNumber(state.brightness);
    } else {
        rgb = relative ? ColourDialAddSaturation(state, MidiRelativeDelta(steps, 0.0f, 1.0f, sensitivity)) : ColourDialSetSaturation(state, norm);
        what = "saturation " + FormatRampNumber(state.saturation);
    }
    const float next[4] = {rgb[0], rgb[1], rgb[2], count == 4 ? live[3] : 0.0f};
    // The target moves, so Glide eases the picture. Palettes and sync regenerate from the base as they do now.
    if (SetTargetComponents(live, next, count, false) && control.isPalette && control.paletteMode == 1)
        RebuildPaletteFromBase(control);
    status = control.metadata.value("label", control.name) + "  " + what + "  MIDI " + badge;
}

void ShaderEffect::StepHarmonyByMidi(ShaderToyUniformControl& control, int direction, const std::string& badge, std::string& status) {
    const std::string label = control.metadata.value("label", control.name);
    if (!control.isPalette) {
        status = label + " has no harmony (not a palette colour)";
        return;
    }
    if (m_sliderLocks.IsLocked(id, control.name)) {
        status = label + "  harmony (locked)  MIDI " + badge;
        return;
    }
    const int count = static_cast<int>(ColorPaletteGenerator::HarmonyType::Square) + 1;
    control.selectedHarmonyType = CycleIndex(ClampedHarmony(control.selectedHarmonyType), direction, count);
    if (control.paletteMode == 1)
        RebuildPaletteFromBase(control);
    else
        ++control.paletteRevision;
    status = label + "  harmony " + ColorPaletteGenerator::HarmonyTypeToString(
        static_cast<ColorPaletteGenerator::HarmonyType>(control.selectedHarmonyType)) + "  MIDI " + badge;
}

std::string ShaderEffect::AutoBindMidiStrip(const std::string& uniformName, const std::string& displayName, bool enabled,
    const std::function<bool(int channel, int note)>& noteUsedElsewhere,
    const std::function<bool(int channel, int cc)>& ccUsedElsewhere) {
    // A brightness or saturation learned by hand is not a strip bind.
    std::string base;
    MidiColourDial dial = MidiColourDial::Hue;
    if (MidiSplitColourDialUniform(uniformName, base, dial))
        return {};
    const ShaderToyUniformControl* found = nullptr;
    for (const ShaderToyUniformControl& control : m_shadertoyUniformControls) {
        if (control.name == uniformName)
            found = &control;
    }
    if (found == nullptr)
        return {};
    if (!enabled) {
        m_midi.ClearAutoButtons(id, uniformName);
        m_midi.ClearAutoDials(id, uniformName);
        return {};
    }
    if (IsColourControl(*found))
        return FormatMidiColourStripStatus(m_midi.AutoBindColourStrip(id, uniformName, displayName, found->isPalette, noteUsedElsewhere, ccUsedElsewhere));
    return FormatMidiStripStatus(m_midi.AutoBindStrip(id, uniformName, displayName, noteUsedElsewhere));
}

void ShaderEffect::CollectMidiLeds(std::map<MidiLedKey, int>& wanted, std::vector<MidiLedKey>& flashOnPress, int knobLedCandidate) const {
    const auto raise = [&wanted](const MidiLedKey& key, int value) {
        const auto found = wanted.find(key);
        if (found == wanted.end() || found->second < value)
            wanted[key] = value;
    };
    for (const ShaderToyUniformControl& control : m_shadertoyUniformControls) {
        const std::optional<MidiBinding> binding = m_midi.Find(id, control.name);
        if (!binding.has_value())
            continue;
        // The LED under a strip's knob is lit while its knob or fader is bound, and goes dark when
        // it is not. Which message does that is the knob LED setting.
        if (knobLedCandidate >= 0) {
            const std::optional<int> strip = MidiStripFromBinding(*binding);
            if (strip.has_value()) {
                const MidiLedMessage lit = MidiLedCandidateMessage(knobLedCandidate, *strip, true);
                raise(lit.key, lit.value);
            }
        }
        for (int index = 0; index < kMidiButtonActionCount; ++index) {
            const MidiButtonBind& button = binding->buttons[static_cast<size_t>(index)];
            if (!button.has)
                continue;
            MidiLedKey key;
            key.channel = button.channel;
            key.number = button.note;
            const MidiButtonAction action = static_cast<MidiButtonAction>(index);
            if (action == MidiButtonAction::ToggleLock) {
                raise(key, m_sliderLocks.IsLocked(id, control.name) ? kMidiLedNoteLit : 0);
            } else {
                raise(key, 0);
                flashOnPress.push_back(key);
            }
        }
    }
}

bool ShaderEffect::EditColorValue(ShaderToyUniformControl& control, const std::string& imguiLabel, int components, float itemWidth) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float used = itemWidth > 0.0f ? itemWidth : ImGui::CalcItemWidth();
    if (itemWidth > 0.0f)
        ImGui::SetNextItemWidth(itemWidth);
    const ImGuiColorEditFlags flags = ImGuiColorEditFlags_NoOptions;
    float* live = components == 4 ? control.v4Value : control.v3Value;
    float target[4] = {live[0], live[1], live[2], components == 4 ? live[3] : 0.0f};
    bool changed = false;
    if (components == 3)
        changed = ImGui::ColorEdit3(imguiLabel.c_str(), target, flags);
    else
        changed = ImGui::ColorEdit4(imguiLabel.c_str(), target, flags);
    if (changed)
        SetTargetComponents(live, target, components, m_sliderLocks.IsLocked(id, control.name));
    const ImVec2 corner(origin.x + used, ImGui::GetItemRectMax().y);
    const bool hovered = ImGui::IsMouseHoveringRect(origin, corner, true) && ImGui::IsWindowHovered();
    HandleUniformHover(control, hovered, -1);
    return changed;
}

void ShaderEffect::RenderScalarRow(ShaderToyUniformControl& control) {
    const bool locked = m_sliderLocks.IsLocked(id, control.name);
    const bool showButtons = ShowPerformSliderControls();
    const std::string indicator = showButtons ? std::string() : SliderControlIndicatorText(MarksFor(control));
    const float indicatorWidth = indicator.empty() ? 0.0f : ImGui::CalcTextSize(indicator.c_str()).x;
    const float width = ValueRowWidth(showButtons, BindControlWidth(BindCaption(control)), MidiControlsWidth(MidiLearnCaption(control), MidiBadgeText(control)), indicatorWidth);
    const std::string valueLabel = WidgetLabel("", "value");
    const float step = control.metadata.value("step", 0.01f);

    if (locked)
        ImGui::BeginDisabled();

    if (control.glslType == "bool") {
        ImGui::Checkbox(valueLabel.c_str(), &control.bValue);
    } else if (control.glslType == "float") {
        float target = control.fValue;
        ImGui::SetNextItemWidth(width);
        if (ImGui::SliderFloat(valueLabel.c_str(), &target, control.metadata.value("min", 0.0f), control.metadata.value("max", 1.0f)))
            SetTarget(control.fValue, target, locked);
    } else if (control.glslType == "int") {
        int target = control.iValue;
        ImGui::SetNextItemWidth(width);
        if (ImGui::SliderInt(valueLabel.c_str(), &target, control.metadata.value("min", 0), control.metadata.value("max", 100)))
            SetTarget(control.iValue, target, locked);
    } else if (control.glslType == "vec2") {
        float target[2] = {control.v2Value[0], control.v2Value[1]};
        ImGui::SetNextItemWidth(width);
        if (ImGui::DragFloat2(valueLabel.c_str(), target, step))
            SetTargetComponents(control.v2Value, target, 2, locked);
    } else if (control.glslType == "vec3") {
        float target[3] = {control.v3Value[0], control.v3Value[1], control.v3Value[2]};
        ImGui::SetNextItemWidth(width);
        if (ImGui::DragFloat3(valueLabel.c_str(), target, step))
            SetTargetComponents(control.v3Value, target, 3, locked);
    } else if (control.glslType == "vec4") {
        float target[4] = {control.v4Value[0], control.v4Value[1], control.v4Value[2], control.v4Value[3]};
        ImGui::SetNextItemWidth(width);
        if (ImGui::DragFloat4(valueLabel.c_str(), target, step))
            SetTargetComponents(control.v4Value, target, 4, locked);
    }

    if (locked)
        ImGui::EndDisabled();

    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    int component = -1;
    if (control.glslType == "vec2" || control.glslType == "vec3" || control.glslType == "vec4") {
        const int count = control.glslType == "vec2" ? 2 : control.glslType == "vec4" ? 4 : 3;
        component = ComponentUnderItem(count);
    }
    HandleUniformHover(control, hovered, component);

    DrawSliderAccessories(control, true);
}

void ShaderEffect::RenderOneParsedUniform(ShaderToyUniformControl& control) {
    const std::string label = control.metadata.value("label", control.name);
    m_keybinds.SetDisplayName(id, control.name, label);
    m_midi.SetDisplayName(id, control.name, label);
    ImGui::PushID(control.name.c_str());
    if (control.isColor && (control.glslType == "vec3" || control.glslType == "vec4")) {
        const int components = control.glslType == "vec4" ? 4 : 3;
        RenderEnhancedColorControl(control, label, components);
    } else if (control.glslType == "bool" || control.glslType == "float" || control.glslType == "int"
        || control.glslType == "vec2" || control.glslType == "vec3" || control.glslType == "vec4") {
        ImGui::TextWrapped("%s", label.c_str());
        RenderScalarRow(control);
    }
    ImGui::PopID();
}

void ShaderEffect::RenderParsedUniformsUI() {
    m_performWheelClaimed = false;
    for (const std::string& warning : m_uniformWarnings)
        ImGui::TextWrapped("%s", warning.c_str());

    if (m_shadertoyUniformControls.empty()) {
        ImGui::TextDisabled(" (No parsed uniforms detected)");
    } else {
        std::vector<SliderGroup> resolved;
        resolved.reserve(m_shadertoyUniformControls.size());
        for (const ShaderToyUniformControl& control : m_shadertoyUniformControls) {
            const std::string label = control.metadata.value("label", control.name);
            resolved.push_back(ResolveSliderGroup(control.name, label, control.glslType, control.isColor, control.isPalette, ExplicitGroupText(control)));
        }

        for (SliderGroup group : GroupsWithMembers(resolved)) {
            const std::string header = std::string(SliderGroupLabel(group)) + "###PerformGroup" + std::to_string(static_cast<int>(group));
            if (!ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
                continue;
            for (size_t index : MemberIndices(resolved, group))
                RenderOneParsedUniform(m_shadertoyUniformControls[index]);
        }
    }

    // A notch over an unlocked slider is claimed above. Anything else, including a locked slider, keeps normal panel scrolling.
    if (!m_performWheelClaimed)
        ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, ImGuiKeyOwner_NoOwner);
}

void ShaderEffect::RenderColorCycleUI() {
    ImGui::Separator();
    if (ImGui::CollapsingHeader("Color Cycling##EffectNativeColorCycle")) {
        ImGui::Checkbox("Enable Color Cycling", &m_colorCycleState.isEnabled);
        if (m_colorCycleState.isEnabled) {
            ImGui::SliderFloat("Speed", &m_colorCycleState.speed, 0.1f, 10.0f);
            const char* gradients[] = { "Rainbow", "Fire", "Ice" };
            ImGui::Combo("Gradient", &m_colorCycleState.currentGradient, gradients, IM_ARRAYSIZE(gradients));
        }
    }
}

void ShaderEffect::GetGradientColor(float t, float* outColor) {
    t = fmod(t, 1.0f); // Wrap time to 0-1 range
    switch (m_colorCycleState.currentGradient) {
        case 0: // Rainbow
            outColor[0] = 0.5f * (1.0f + sin(t * 2.0f * 3.14159f));
            outColor[1] = 0.5f * (1.0f + sin((t + 0.333f) * 2.0f * 3.14159f));
            outColor[2] = 0.5f * (1.0f + sin((t + 0.667f) * 2.0f * 3.14159f));
            break;
        case 1: // Fire
            outColor[0] = pow(t, 0.5f);
            outColor[1] = pow(t, 2.0f);
            outColor[2] = pow(t, 8.0f);
            break;
        case 2: // Ice
            outColor[0] = pow(t, 8.0f);
            outColor[1] = pow(t, 2.0f);
            outColor[2] = pow(t, 0.5f);
            break;
    }
}

void ShaderEffect::RenderEnhancedColorControl(ShaderToyUniformControl& control, const std::string& label, int components) {
    if (g_palettePopup.IsOpen() && g_palettePopup.NodeId() != id)
        g_palettePopup.Close();
    if (control.paletteMode != 1 && g_palettePopup.IsOpen() && g_palettePopup.NodeId() == id && g_palettePopup.Parameter() == control.name)
        g_palettePopup.Close();

    if (!control.isPalette) {
        ImGui::TextWrapped("%s", label.c_str());
        const bool locked = m_sliderLocks.IsLocked(id, control.name);
        const bool showButtons = ShowPerformSliderControls();
        const std::string indicator = showButtons ? std::string() : SliderControlIndicatorText(MarksFor(control));
        const float indicatorWidth = indicator.empty() ? 0.0f : ImGui::CalcTextSize(indicator.c_str()).x;
        const float rowWidth = ValueRowWidth(showButtons, BindControlWidth(BindCaption(control)), MidiControlsWidth(MidiLearnCaption(control), MidiBadgeText(control)), indicatorWidth);
        if (locked)
            ImGui::BeginDisabled();
        EditColorValue(control, WidgetLabel("", "color"), components, rowWidth);
        if (locked)
            ImGui::EndDisabled();
        DrawSliderAccessories(control, true);
        return;
    }

    // Enhanced palette-based color picker
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.5f, 0.25f, 0.5f, 0.7f));
    const std::string paletteHeader = WidgetLabel(label + " [Palette]", "palette");
    bool expanded = ImGui::CollapsingHeader(paletteHeader.c_str());
    ImGui::PopStyleColor();
    DrawHeaderSwatches(HeaderSwatchColors(control));
    HandleUniformHover(control, ImGui::IsItemHovered(), -1);
    DrawSliderAccessories(control, false);

    if (expanded) {
        const bool lockBody = m_sliderLocks.IsLocked(id, control.name);
        if (lockBody)
            ImGui::BeginDisabled();
        // Determine if this is a secondary color control (should have Sync option)
        // Use the same detection logic as the parser - check paletteControlIndex
        bool isSecondaryControl = false;
        std::string detectionMethod = "INDEX_FALLBACK";
        std::string baseName = control.name;

        // Phase 1: Semantic name detection (matches parser logic)
        if (baseName.find("Secondary") != std::string::npos ||
            baseName.find("Tertiary") != std::string::npos ||
            baseName.find("Accent") != std::string::npos ||
            baseName.find("Highlight") != std::string::npos ||
            baseName.find("_secondary") != std::string::npos ||
            baseName.find("_tertiary") != std::string::npos ||
            baseName.find("_accent") != std::string::npos ||
            baseName.find("_highlight") != std::string::npos) {
            isSecondaryControl = true;
            detectionMethod = "SEMANTIC_NAME";
        }

        // Phase 2: Index-based fallback (matches parser logic)
        int paletteIndex = control.metadata.value("paletteControlIndex", 0);
        if (!isSecondaryControl && paletteIndex > 0) {
            isSecondaryControl = true;  // 2nd and subsequent palette controls are secondary
            detectionMethod = "INDEX_FALLBACK";
        }

        // Determine if this is a secondary color control (should have Sync option)
        // Use the same detection logic as the parser - check paletteControlIndex
        if (baseName.find("Secondary") != std::string::npos ||
            baseName.find("Tertiary") != std::string::npos ||
            baseName.find("Accent") != std::string::npos ||
            baseName.find("Highlight") != std::string::npos ||
            baseName.find("_secondary") != std::string::npos ||
            baseName.find("_tertiary") != std::string::npos ||
            baseName.find("_accent") != std::string::npos ||
            baseName.find("_highlight") != std::string::npos) {
            isSecondaryControl = true;
        }

        // Phase 2: Index-based fallback (matches parser logic)
        if (!isSecondaryControl && paletteIndex > 0) {
            isSecondaryControl = true;  // 2nd and subsequent palette controls are secondary
        }

        // Mode selector - different options for primary vs secondary controls
        if (isSecondaryControl) {
            // Secondary controls: ALWAYS all 3 options (Individual | Palette | Sync)
            const char* currentPreview = nullptr;
            if (control.paletteMode == 0) currentPreview = "Individual";
            else if (control.paletteMode == 1) currentPreview = "Palette";
            else if (control.paletteMode == 2) currentPreview = "Sync";
            else currentPreview = "Invalid"; // Fallback should not happen

            const std::string modeLabel = WidgetLabel("Mode", "mode");
            if (ImGui::BeginCombo(modeLabel.c_str(), currentPreview)) {
                if (ImGui::Selectable("Individual", control.paletteMode == 0)) control.paletteMode = 0;
                if (ImGui::Selectable("Palette", control.paletteMode == 1)) control.paletteMode = 1;
                if (ImGui::Selectable("Sync", control.paletteMode == 2)) control.paletteMode = 2;
                ImGui::EndCombo();
            }
        } else {
            // Primary controls: Individual | Palette only (no Sync option)
            // Clamp to valid range for primary controls
            if (control.paletteMode >= 2) control.paletteMode = 1;
            const std::string modeLabel = WidgetLabel("Mode", "mode");
            if (ImGui::BeginCombo(modeLabel.c_str(), control.paletteMode == 0 ? "Individual" : "Palette")) {
                if (ImGui::Selectable("Individual", control.paletteMode == 0)) control.paletteMode = 0;
                if (ImGui::Selectable("Palette", control.paletteMode == 1)) control.paletteMode = 1;
                ImGui::EndCombo();
            }
        }

        if (control.paletteMode == 0) {
            // Individual color picking mode
            const std::string colorLabel = WidgetLabel("Color", "color");
            EditColorValue(control, colorLabel, components, 0.0f);
        } else if (control.paletteMode == 1) {
            // Palette generation mode

            // --- Palette Preview (drawn first to solve layering issue) ---
            // This preview uses the data generated in the *previous* frame.
            ImGui::Text("Palette Preview (click to edit):");
            const std::vector<glm::vec3>& displayPalette = control.gradientMode ? control.gradientColors : control.generatedPalette;

            if (!displayPalette.empty()) {
                float colorBoxSize = ImGui::GetContentRegionAvail().x / displayPalette.size();
                ImDrawList* drawList = ImGui::GetWindowDrawList();
                ImVec2 cursorPos = ImGui::GetCursorScreenPos();
                float boxHeight = 30.0f;
                ImVec2 mousePos = ImGui::GetMousePos();

                int hoveredIndex = -1;
                bool segmentClicked = false;
                size_t clickedSegment = 0;

                for (size_t j = 0; j < displayPalette.size(); ++j) {
                    ImVec2 boxMin(cursorPos.x + j * colorBoxSize, cursorPos.y);
                    ImVec2 boxMax(boxMin.x + colorBoxSize, boxMin.y + boxHeight);

                    if (mousePos.x >= boxMin.x && mousePos.x <= boxMax.x &&
                        mousePos.y >= boxMin.y && mousePos.y <= boxMax.y) {
                        hoveredIndex = static_cast<int>(j);
                        if (ImGui::IsMouseClicked(0) && !ImGui::IsPopupOpen("ColorPicker")) {
                            clickedSegment = j;
                            segmentClicked = true;
                        }
                    }
                }

                for (size_t j = 0; j < displayPalette.size(); ++j) {
                    ImVec2 boxMin(cursorPos.x + j * colorBoxSize, cursorPos.y);
                    ImVec2 boxMax(boxMin.x + colorBoxSize, boxMin.y + boxHeight);
                    ImU32 color = ImGui::GetColorU32(ImVec4(displayPalette[j].x, displayPalette[j].y, displayPalette[j].z, 1.0f));

                    if (static_cast<int>(j) == hoveredIndex) {
                        float h, s, v;
                        ImGui::ColorConvertRGBtoHSV(displayPalette[j].x, displayPalette[j].y, displayPalette[j].z, h, s, v);
                        v = std::min(v + 0.2f, 1.0f);
                        float r, g, b;
                        ImGui::ColorConvertHSVtoRGB(h, s, v, r, g, b);
                        color = ImGui::GetColorU32(ImVec4(r, g, b, 1.0f));
                    }

                    drawList->AddRectFilled(boxMin, boxMax, color);
                    ImU32 borderColor = ImGui::GetColorU32(ImVec4(0.5f, 0.5f, 0.5f, 1.0f));
                    if (static_cast<int>(j) == hoveredIndex) {
                        drawList->AddRect(boxMin, boxMax, borderColor, 0.0f, 0, 2.0f);
                    } else {
                        drawList->AddRect(boxMin, boxMax, borderColor);
                    }
                }

                ImGui::Dummy(ImVec2(0, boxHeight + 5.0f));

                if (segmentClicked) {
                    g_palettePopup.Open(PaletteOwnerFor(id, control, displayPalette.size(), m_interfaceEpoch), clickedSegment);
                    ImGui::OpenPopup("ColorPicker");
                }

                if (ImGui::BeginPopup("ColorPicker")) {
                    std::vector<glm::vec3>& editablePalette = control.gradientMode ? control.gradientColors : control.generatedPalette;
                    const PopupOwner owner = PaletteOwnerFor(id, control, editablePalette.size(), m_interfaceEpoch);
                    const std::optional<size_t> segment = g_palettePopup.SegmentIfValid(owner);
                    if (!segment.has_value() || *segment >= editablePalette.size()) {
                        g_palettePopup.Close();
                        ImGui::CloseCurrentPopup();
                    } else {
                        float tempColor[3] = {editablePalette[*segment].x, editablePalette[*segment].y, editablePalette[*segment].z};

                        ImGui::Text("Edit Segment %zu", *segment + 1);
                        if (ImGui::ColorPicker3("##palettecolor", tempColor)) {
                            editablePalette[*segment] = glm::vec3(tempColor[0], tempColor[1], tempColor[2]);
                        }
                        ImGui::Separator();
                        if (ImGui::Button("Close")) {
                            g_palettePopup.Close();
                            ImGui::CloseCurrentPopup();
                        }
                    }
                    ImGui::EndPopup();
                }
            }
            
            // --- Controls drawn after preview ---
            // These controls will update the data that is used in the *next* frame's preview.
            const std::string baseLabel = WidgetLabel("Base Color", "base");
            const bool baseColorChanged = EditColorValue(control, baseLabel, components, 0.0f);

            const char* harmonies[] = { "Monochromatic", "Complementary", "Triadic", "Analogous", "Split-Complementary", "Square" };
            const std::string harmonyLabel = WidgetLabel("Harmony", "harmony");
            bool harmonyChanged = ImGui::Combo(harmonyLabel.c_str(), &control.selectedHarmonyType, harmonies, IM_ARRAYSIZE(harmonies));

            const std::string gradientLabel = WidgetLabel("Gradient Mode", "gradient");
            bool gradientModeChanged = ImGui::Checkbox(gradientLabel.c_str(), &control.gradientMode);

            // --- Data Update Logic (for next frame) ---
            bool regenerated = false;
            if (harmonyChanged || baseColorChanged || control.generatedPalette.empty()) {
                glm::vec3 baseRgb(control.v3Value[0], control.v3Value[1], control.v3Value[2]);
                ColorPaletteGenerator::HarmonyType harmonyType = static_cast<ColorPaletteGenerator::HarmonyType>(control.selectedHarmonyType);
                control.generatedPalette = ColorPaletteGenerator::GeneratePalette(baseRgb, harmonyType, 5);
                regenerated = true;
            }

            if (gradientModeChanged)
                regenerated = true;

            if (control.gradientMode && (harmonyChanged || baseColorChanged || gradientModeChanged || control.gradientColors.empty())) {
                control.gradientColors = ColorPaletteGenerator::GenerateGradient(control.generatedPalette, 10);
                regenerated = true;
            }
            if (regenerated)
                ++control.paletteRevision;

        } else if (control.paletteMode == 2) {
            // Sync mode - automatically sync from primary gradient
            ImGui::Text("Synced to primary gradient");

            // Find the primary control that generates gradients
            const ShaderToyUniformControl* primaryControl = nullptr;
            for (const auto& otherControl : m_shadertoyUniformControls) {
                if (&otherControl != &control && otherControl.isColor && otherControl.paletteMode == 1 && otherControl.gradientMode && !otherControl.gradientColors.empty()) {
                    primaryControl = &otherControl;
                    break;
                }
            }

            if (primaryControl && !primaryControl->gradientColors.empty()) {
                const auto& gradient = primaryControl->gradientColors;
                size_t gradientSize = gradient.size();

                // Determine sampling position based on control name
                float samplePos = 0.0f;
                std::string baseName = control.name;

                // Find "Primary", "Secondary", etc. patterns
                if (baseName.find("Primary") != std::string::npos || baseName.find("_main") != std::string::npos) {
                    samplePos = 0.0f;
                } else if (baseName.find("Secondary") != std::string::npos || baseName.find("_secondary") != std::string::npos) {
                    samplePos = 0.25f;
                } else if (baseName.find("Tertiary") != std::string::npos || baseName.find("_tertiary") != std::string::npos) {
                    samplePos = 0.5f;
                } else if (baseName.find("Accent") != std::string::npos || baseName.find("_accent") != std::string::npos) {
                    samplePos = 0.75f;
                } else if (baseName.find("Highlight") != std::string::npos || baseName.find("_highlight") != std::string::npos) {
                    samplePos = 1.0f;
                } else {
                    // Default to evenly spaced based on control index among sync controls
                    int syncCount = 0;
                    int syncIndex = 0;
                    for (size_t i = 0; i < m_shadertoyUniformControls.size(); ++i) {
                        const auto& other = m_shadertoyUniformControls[i];
                        if (other.isColor && other.paletteMode == 2) {
                            syncCount++;
                            if (&other == &control) {
                                syncIndex = syncCount - 1;
                            }
                        }
                    }
                    samplePos = syncCount > 1 ? static_cast<float>(syncIndex) / (syncCount - 1) : 0.0f;
                }

                // Sample from the gradient
                size_t sampleIndex = static_cast<size_t>(samplePos * (gradientSize - 1));
                sampleIndex = std::min(sampleIndex, gradientSize - 1);

                const glm::vec3& sampledColor = gradient[sampleIndex];

                // Update control value
                control.v3Value[0] = sampledColor.x;
                control.v3Value[1] = sampledColor.y;
                control.v3Value[2] = sampledColor.z;
                if (control.glslType == "vec4") {
                    control.v4Value[3] = 1.0f;
                }

                // Display read-only color swatch
                ImGui::ColorButton(("Synced Color##" + control.name).c_str(),
                    ImVec4(sampledColor.x, sampledColor.y, sampledColor.z, 1.0f),
                    ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop);

                ImGui::SameLine();
                ImGui::Text("(%.2f position)", samplePos);

            } else {
                // No primary gradient found
                ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.0f, 1.0f),
                    "No primary gradient available for sync");
                ImGui::Text("Set a primary color control to Palette mode with Gradient enabled");
            }
        }
        if (lockBody)
            ImGui::EndDisabled();
    }
}


static std::string InjectStandardUniforms(const std::string& source, bool isShadertoy) {
    std::string uniforms = "";
    if (source.find("uniform vec2 iResolution") == std::string::npos && source.find("uniform vec3 iResolution") == std::string::npos) {
        if (isShadertoy) {
            uniforms += "uniform vec3 iResolution;\n";
        } else {
            uniforms += "uniform vec2 iResolution;\n";
        }
    }
    if (source.find("uniform float iTime") == std::string::npos) {
        uniforms += "uniform float iTime;\n";
    }
    if (uniforms.empty()) {
        return source;
    }

    std::string versionLine;
    std::string sourceWithoutVersion;
    size_t versionPos = source.find("#version");
    if (versionPos != std::string::npos) {
        size_t lineEnd = source.find("\n", versionPos);
        versionLine = source.substr(0, lineEnd + 1);
        sourceWithoutVersion = source.substr(lineEnd + 1);
    } else {
        versionLine = "#version 330 core\n";
        sourceWithoutVersion = source;
    }

    return versionLine + uniforms + sourceWithoutVersion;
}

static std::string PrepareFragmentSource(const std::string& source, bool shadertoyMode) {
    if (shadertoyMode && source.find("void main()") == std::string::npos) {
        const std::string shadertoy_helpers =
            "#ifndef GEMINI_SHADER_HELPERS\n"
            "#define GEMINI_SHADER_HELPERS\n"
            "// Compatibility shim for texture2D function\n"
            "vec4 texture2D(sampler2D s, vec2 uv) { return texture(s, uv); }\n"
            "vec4 texture2D(sampler2D s, vec3 uvw) { return texture(s, uvw.xy); }\n"
            "vec4 texture2D(sampler2D s, vec4 uvw) { return texture(s, uvw.xy / uvw.w); }\n"
            "#endif\n\n";

        const std::string processedSource = std::regex_replace(source, std::regex("\\btexture\\("), "texture2D(");
        return "#version 330 core\n"
            "out vec4 FragColor;\n"
            "uniform vec3 iResolution;\n"
            "uniform float iTime;\n"
            "uniform float iTimeDelta;\n"
            "uniform int iFrame;\n"
            "uniform vec4 iMouse;\n"
            "uniform sampler2D iChannel0;\n"
            "uniform sampler2D iChannel1;\n"
            "uniform sampler2D iChannel2;\n"
            "uniform sampler2D iChannel3;\n"
            "uniform float iUserFloat1;\n"
            "uniform vec3 iUserColor1;\n" + shadertoy_helpers + processedSource +
            "\nvoid main() {\n"
            "    mainImage(FragColor, gl_FragCoord.xy);\n"
            "}\n";
    }
    return InjectStandardUniforms(source, shadertoyMode);
}

// Builds a program and does not touch the one that is already running.
static CompileOutput CompileCandidateProgram(const std::string& source, bool shadertoyMode) {
    CompileOutput output;
    std::string vsError;
    const std::string vsSource = LoadPassthroughVertexShaderSource(vsError);
    if (vsSource.empty()) {
        output.log = "Vertex Shader Load Error: " + vsError;
        return output;
    }

    const std::string finalFragmentCode = PrepareFragmentSource(source, shadertoyMode);
    std::string fsError;
    const GLuint vertexShader = CompileShader(vsSource.c_str(), GL_VERTEX_SHADER, vsError);
    if (vertexShader == 0) {
        output.log = "Vertex Shader Compile Error:\n" + vsError;
        return output;
    }

    const GLuint fragmentShader = CompileShader(finalFragmentCode.c_str(), GL_FRAGMENT_SHADER, fsError);
    if (fragmentShader == 0) {
        output.log = "Fragment Shader Compile Error:\n" + fsError;
        glDeleteShader(vertexShader);
        return output;
    }

    std::string linkError;
    const GLuint program = CreateShaderProgram(vertexShader, fragmentShader, linkError);
    if (program == 0) {
        output.log = (fsError.empty() ? std::string() : ("Fragment Shader Log:\n" + fsError + "\n")) +
                     "Shader Link Error:\n" + linkError;
        return output;
    }
    output.ok = true;
    output.programHandle = static_cast<int>(program);
    return output;
}

std::vector<ShaderControlState> ShaderEffect::ExportControls() const {
    std::vector<ShaderControlState> exported;
    exported.reserve(m_shadertoyUniformControls.size());
    for (const ShaderToyUniformControl& control : m_shadertoyUniformControls) {
        ShaderControlState state;
        state.name = control.name;
        state.type = control.glslType;
        state.fValue = control.fValue;
        state.iValue = control.iValue;
        state.bValue = control.bValue;
        state.v2[0] = control.v2Value[0];
        state.v2[1] = control.v2Value[1];
        state.v3[0] = control.v3Value[0];
        state.v3[1] = control.v3Value[1];
        state.v3[2] = control.v3Value[2];
        state.v4[0] = control.v4Value[0];
        state.v4[1] = control.v4Value[1];
        state.v4[2] = control.v4Value[2];
        state.v4[3] = control.v4Value[3];
        state.location = -1;
        state.isPalette = control.isPalette;
        state.paletteMode = control.paletteMode;
        state.harmony = control.selectedHarmonyType;
        state.gradientMode = control.gradientMode;
        state.generated = ColorsFromGlm(control.generatedPalette);
        state.gradient = ColorsFromGlm(control.gradientColors);
        exported.push_back(std::move(state));
    }
    return exported;
}

void ShaderEffect::OverlayCarriedControls(const std::vector<ShaderControlState>& carried) {
    for (ShaderToyUniformControl& control : m_shadertoyUniformControls) {
        for (const ShaderControlState& saved : carried) {
            if (saved.name != control.name || saved.type != control.glslType)
                continue;
            control.fValue = saved.fValue;
            control.fCurrentValue = saved.fValue;
            control.iValue = saved.iValue;
            control.bValue = saved.bValue;
            control.v2Value[0] = saved.v2[0];
            control.v2Value[1] = saved.v2[1];
            control.v3Value[0] = saved.v3[0];
            control.v3Value[1] = saved.v3[1];
            control.v3Value[2] = saved.v3[2];
            control.v4Value[0] = saved.v4[0];
            control.v4Value[1] = saved.v4[1];
            control.v4Value[2] = saved.v4[2];
            control.v4Value[3] = saved.v4[3];
            control.paletteMode = saved.paletteMode;
            control.selectedHarmonyType = saved.harmony;
            control.gradientMode = saved.gradientMode;
            control.generatedPalette = ColorsToGlm(saved.generated);
            control.gradientColors = ColorsToGlm(saved.gradient);
            break;
        }
    }
}

void ShaderEffect::ApplyTransactional(const std::string& newShaderCode, const std::vector<ShaderControlState>* carry) {
    ShaderBundle live;
    live.source = m_shaderSourceCode;
    live.shadertoyMode = m_isShadertoyMode;
    live.pinCount = static_cast<int>(m_inputs.size());
    live.programHandle = static_cast<int>(m_shaderProgram);
    live.controls = ExportControls();
    live.inputIds.reserve(m_inputs.size());
    for (const Effect* input : m_inputs)
        live.inputIds.push_back(input != nullptr ? input->id : -1);

    const ShaderCompileFn compile = [](const std::string& source, bool shadertoyMode) {
        return CompileCandidateProgram(source, shadertoyMode);
    };
    const ShaderReleaseFn release = [](int programHandle) {
        if (programHandle != 0)
            glDeleteProgram(static_cast<GLuint>(programHandle));
    };
    const ShaderLocateFn locate = [](int programHandle, const std::string& uniformName) {
        if (programHandle == 0)
            return -1;
        return static_cast<int>(glGetUniformLocation(static_cast<GLuint>(programHandle), uniformName.c_str()));
    };

    // Source defaults here. Saved and duplicated values are overlaid after ShaderParser runs,
    // because that parser owns palette defaults, metadata, and define controls.
    CandidateResult result = ApplyCandidate(live, newShaderCode, compile, ControlValuePolicy::SourceDefaults, release, locate);
    if (!result.committed) {
        m_compileErrorLog = result.errorLog;
        m_unappliedDraft = result.draftText;
        m_lastApplyCommitted = false;
        m_shaderLoaded = m_shaderProgram != 0;
        return;
    }

    const std::string previousSource = m_shaderSourceCode;
    const bool previousMode = m_isShadertoyMode;
    const std::vector<ShaderToyUniformControl> previousControls = m_shadertoyUniformControls;
    const std::vector<std::string> previousWarnings = m_uniformWarnings;
    const std::vector<PhaseSlot> previousPhaseSlots = m_phaseSlots;
    const std::vector<DefineControl> previousDefines = m_defineControls;
    const uint64_t previousGeneration = m_programGeneration;
    const std::vector<ConstVariableControl> previousConsts = m_constControls;
    const std::vector<Effect*> previousInputs = m_inputs;
    const GLuint previousProgram = m_shaderProgram;
    const GLuint newProgram = static_cast<GLuint>(result.live.programHandle);
    const nlohmann::json previousLegacy = m_deserialized_controls;
    const SliderKeybindTable previousKeybinds = m_keybinds;
    const nlohmann::json previousPendingKeybinds = m_pendingKeybinds;
    const MidiBindingTable previousMidi = m_midi;
    const nlohmann::json previousPendingMidi = m_pendingMidi;
    const auto previousIntGlide = m_intGlide;
    const auto previousVecGlide = m_vecGlide;

    m_shaderSourceCode = result.live.source;
    m_isShadertoyMode = result.live.shadertoyMode;
    if (carry != nullptr)
        m_deserialized_controls = nlohmann::json();

    try {
        m_deferTextureSync = true;
        for (int pin : result.pinsToDisconnect) {
            if (s_pinUnlink != nullptr)
                s_pinUnlink(id, pin);
            if (pin >= 0 && static_cast<size_t>(pin) < m_inputs.size())
                m_inputs[static_cast<size_t>(pin)] = nullptr;
        }
        m_inputs.resize(static_cast<size_t>(result.live.pinCount), nullptr);

        ParseShaderControls();
        if (carry != nullptr)
            OverlayCarriedControls(*carry);

        m_shaderProgram = newProgram;
        ++m_programGeneration;
        FetchUniformLocations();
        m_shaderLoaded = true;
        m_unappliedDraft.clear();
        m_hasAppliedSource = true;
        m_lastApplyCommitted = true;
        m_compileErrorLog = "Shader applied successfully.";
        if (previousProgram != 0 && previousProgram != newProgram)
            glDeleteProgram(previousProgram);
        SyncChannelTextures();
        m_deferTextureSync = false;
    } catch (...) {
        m_shaderSourceCode = previousSource;
        m_isShadertoyMode = previousMode;
        m_shadertoyUniformControls = previousControls;
        m_uniformWarnings = previousWarnings;
        m_phaseSlots = previousPhaseSlots;
        m_defineControls = previousDefines;
        m_programGeneration = previousGeneration;
        m_constControls = previousConsts;
        m_inputs = previousInputs;
        m_shaderProgram = previousProgram;
        m_deserialized_controls = previousLegacy;
        m_keybinds = previousKeybinds;
        m_pendingKeybinds = previousPendingKeybinds;
        m_midi = previousMidi;
        m_pendingMidi = previousPendingMidi;
        m_intGlide = previousIntGlide;
        m_vecGlide = previousVecGlide;
        if (newProgram != 0 && newProgram != previousProgram)
            glDeleteProgram(newProgram);
        m_compileErrorLog = "Shader apply failed while reading controls.";
        m_unappliedDraft = result.draftText;
        m_lastApplyCommitted = false;
        m_shaderLoaded = m_shaderProgram != 0;
        m_deferTextureSync = false;
        SyncChannelTextures();
        throw;
    }
}


void ShaderEffect::FetchUniformLocations() {
    if (m_shaderProgram == 0) return;
    m_iChannel0SamplerLoc = glGetUniformLocation(m_shaderProgram, "iChannel0");
    m_iChannel1SamplerLoc = glGetUniformLocation(m_shaderProgram, "iChannel1");
    m_iChannel2SamplerLoc = glGetUniformLocation(m_shaderProgram, "iChannel2");
    m_iChannel3SamplerLoc = glGetUniformLocation(m_shaderProgram, "iChannel3");

    m_iChannel0ActiveLoc = glGetUniformLocation(m_shaderProgram, "iChannel0_active");
    m_iChannel1ActiveLoc = glGetUniformLocation(m_shaderProgram, "iChannel1_active");
    m_iChannel2ActiveLoc = glGetUniformLocation(m_shaderProgram, "iChannel2_active");
    m_iChannel3ActiveLoc = glGetUniformLocation(m_shaderProgram, "iChannel3_active");
    m_iChannelResolutionLoc = glGetUniformLocation(m_shaderProgram, "iChannelResolution");

    m_iResolutionLocation = glGetUniformLocation(m_shaderProgram, "iResolution");
    m_iTimeLocation = glGetUniformLocation(m_shaderProgram, "iTime");
    m_iTimeDeltaLocation = glGetUniformLocation(m_shaderProgram, "iTimeDelta");
    m_iFrameLocation = glGetUniformLocation(m_shaderProgram, "iFrame");
    m_iMouseLocation = glGetUniformLocation(m_shaderProgram, "iMouse");
    m_iAudioAmpLoc = glGetUniformLocation(m_shaderProgram, "iAudioAmp");
    // Both audio band uniforms: this runs on every successful (re)compile, so a shader that
    // is hot-reloaded or swapped by the C1 keep-last-good path picks the locations up again.
    m_iAudioBandsLoc = glGetUniformLocation(m_shaderProgram, "iAudioBands");
    m_iAudioBandsAttLoc = glGetUniformLocation(m_shaderProgram, "iAudioBandsAtt");
    m_iCameraPositionLocation = glGetUniformLocation(m_shaderProgram, "iCameraPosition");
    m_iCameraMatrixLocation = glGetUniformLocation(m_shaderProgram, "iCameraMatrix");
    m_iLightPositionLocation = glGetUniformLocation(m_shaderProgram, "iLightPos");

    // This now runs for ALL effects. The stamp is the program these locations belong to.
    for (auto& control : m_shadertoyUniformControls) {
        control.location = glGetUniformLocation(m_shaderProgram, control.name.c_str());
        control.programGeneration = m_programGeneration;
    }

    for (PhaseSlot& slot : m_phaseSlots) {
        slot.location = glGetUniformLocation(m_shaderProgram, slot.decl.target.c_str());
        slot.programGeneration = m_programGeneration;
        if (slot.location == -1) {
            const std::string note = slot.decl.driver + ": drivesPhase target " + slot.decl.target
                + " is not declared or not used in the shader, so no phase is uploaded.";
            std::cerr << "[PHASE] " << note << std::endl;
            m_uniformWarnings.push_back(note);
        }
    }
}

void ShaderEffect::ParseShaderControls() {
    if (m_shaderSourceCode.empty()) return;

    // A reparse replaces the controls with new targets. Drop in-flight glide so
    // the next frame starts on those targets instead of the previous shader's values.
    m_intGlide.clear();
    m_vecGlide.clear();

    // Let the parser scan the source
    m_shaderParser.ScanAndPrepareDefineControls(m_shaderSourceCode);
    m_shaderParser.ScanAndPrepareConstControls(m_shaderSourceCode);
    m_shaderParser.ScanAndPrepareUniformControls(m_shaderSourceCode);

    // Now, copy the results into the effect's own storage.
    // This is the single source of truth for the UI and renderer.
    m_defineControls = m_shaderParser.GetDefineControls();
    m_constControls = m_shaderParser.GetConstControls();
    m_shadertoyUniformControls = m_shaderParser.GetUniformControls();
    m_uniformWarnings = m_shaderParser.GetUniformWarnings();
    RebuildPhaseDrivers();
    RememberDeclaredDefaults();
    RetainSliderLocks();
    SyncKeybindsToControls();
    SyncMidiBindingsToControls();

    // ===================== PALETTE CONTROL SUMMARY =====================
    // Log palette control summary once per shader load (not on every UI render)
    if (!m_debugLogged && !m_shadertoyUniformControls.empty()) {
        int primaryCount = 0, secondaryBySemantic = 0, secondaryByIndex = 0;

        for (const auto& control : m_shadertoyUniformControls) {
            if (control.isPalette) {
                std::string baseName = control.name;
                int paletteIndex = control.metadata.value("paletteControlIndex", 0);

                // Check semantic detection
                bool isSecondarySemantic = (
                    baseName.find("Secondary") != std::string::npos ||
                    baseName.find("Tertiary") != std::string::npos ||
                    baseName.find("Accent") != std::string::npos ||
                    baseName.find("Highlight") != std::string::npos ||
                    baseName.find("_secondary") != std::string::npos ||
                    baseName.find("_tertiary") != std::string::npos ||
                    baseName.find("_accent") != std::string::npos ||
                    baseName.find("_highlight") != std::string::npos
                );

                if (paletteIndex == 0) {
                    primaryCount++;
                } else if (isSecondarySemantic) {
                    secondaryBySemantic++;
                } else if (paletteIndex > 0) {
                    secondaryByIndex++;
                }
            }
        }

        // Clean, once-per-load summary
        std::cout << "[PALETTE] Shader loaded: '" << m_shaderFilePath << "'"
                  << " → Primary:" << primaryCount
                  << ", Secondary:" << (secondaryBySemantic + secondaryByIndex)
                  << " (Semantic:" << secondaryBySemantic << ", Index:" << secondaryByIndex << ")"
                  << std::endl;

        // Mark debug as logged for this shader load
        m_debugLogged = true;
    }
    // =================================================================

    // INITIALIZE PALETTE SYNC - ensure secondary controls are synced on shader load
    updatePaletteSync();

    // Old control_values objects. Same accept rules as ApplyLegacyControlValues:
    // a float takes a number, an int or bool takes an integer, a vec3 takes an
    // array of 3 or more. Anything else keeps the source default and does not throw.
    if (!m_deserialized_controls.is_null()) {
        std::vector<ShaderControlState> states = ExportControls();
        ApplyLegacyControlValues(states, m_deserialized_controls);
        for (size_t index = 0; index < m_shadertoyUniformControls.size() && index < states.size(); ++index) {
            ShaderToyUniformControl& control = m_shadertoyUniformControls[index];
            const ShaderControlState& saved = states[index];
            control.fValue = saved.fValue;
            control.fCurrentValue = saved.fValue;
            control.iValue = saved.iValue;
            control.bValue = saved.bValue;
            control.v2Value[0] = saved.v2[0];
            control.v2Value[1] = saved.v2[1];
            control.v3Value[0] = saved.v3[0];
            control.v3Value[1] = saved.v3[1];
            control.v3Value[2] = saved.v3[2];
            control.v4Value[0] = saved.v4[0];
            control.v4Value[1] = saved.v4[1];
            control.v4Value[2] = saved.v4[2];
            control.v4Value[3] = saved.v4[3];
        }
        m_deserialized_controls.clear(); // Clear after applying
    }
}

void ShaderEffect::SetSourceFilePath(const std::string& path) {
    const std::string previousRemote = m_origin.remoteId;
    const std::string previousPass = m_origin.passName;
    m_shaderFilePath = path;
    m_origin = OriginFromLocator(path);
    if (m_origin.kind == ShaderOriginKind::Remote && m_origin.remoteId == previousRemote)
        m_origin.passName = previousPass;
}

void ShaderEffect::SetRemoteOrigin(const std::string& shadertoyId, const std::string& passName) {
    m_origin = MakeRemoteOrigin(shadertoyId, passName);
    m_shaderFilePath = m_origin.locator;
}

const std::string& ShaderEffect::GetSourceFilePath() const {
    return m_shaderFilePath;
}

nlohmann::json ShaderEffect::Serialize() const {
    nlohmann::json j;
    j["type"] = "ShaderEffect";
    j["id"] = id;
    j["name"] = name;
    j["startTime"] = startTime;
    j["endTime"] = endTime;
    WriteStoredTrack(j, track);
    j["sourceFilePath"] = m_shaderFilePath;
    j["shaderOrigin"] = OriginToJson(m_origin);
    // The running source, including file-backed shaders. An unapplied editor draft is not this field.
    if (m_hasAppliedSource)
        j["appliedSource"] = m_shaderSourceCode;
    if (m_shaderFilePath.empty() || m_shaderFilePath == "dynamic_source" || m_shaderFilePath.rfind("shadertoy://", 0) == 0) {
        j["sourceCode"] = m_shaderSourceCode;
    }
    j["isShadertoyMode"] = m_isShadertoyMode;

    // Older readers still understand float, int, vec3, and bool stored as iValue.
    nlohmann::json uniform_values;
    for (const auto& control : m_shadertoyUniformControls) {
        if (control.glslType == "float") {
            uniform_values[control.name] = control.fValue;
        } else if (control.glslType == "int" || control.glslType == "bool") {
            uniform_values[control.name] = control.iValue;
        } else if (control.glslType == "vec3") {
            uniform_values[control.name] = {control.v3Value[0], control.v3Value[1], control.v3Value[2]};
        }
    }
    j["control_values"] = uniform_values;
    j["control_state"] = ControlsToJson(ExportControls());
    const nlohmann::json keybinds = KeybindsToJson(m_keybinds, id);
    if (!keybinds.empty())
        j["keybinds"] = keybinds;
    const nlohmann::json midiBindings = MidiBindingsToJson(m_midi, id);
    if (!midiBindings.empty())
        j["midiBindings"] = midiBindings;

    // Serialize input connections
    nlohmann::json input_ids = nlohmann::json::array();
    for (const auto& input_effect : m_inputs) {
        if (input_effect) {
            input_ids.push_back(input_effect->id);
        } else {
            input_ids.push_back(nullptr); // Use null for empty input slots
        }
    }
    j["input_ids"] = input_ids;
    nlohmann::json textureOverrides = nlohmann::json::array();
    for (int channel = 0; channel < 4; ++channel) {
        const TextureOverrideSpec& spec = m_overrides[static_cast<size_t>(channel)];
        if (!spec.set || spec.texture.empty())
            continue;
        nlohmann::json item;
        item["pin"] = channel;
        item["texture"] = spec.texture;
        item["wrap"] = TextureWrapName(spec.wrap);
        item["filter"] = TextureFilterName(spec.filter);
        textureOverrides.push_back(std::move(item));
    }
    if (!textureOverrides.empty())
        j["texture_overrides"] = std::move(textureOverrides);
    WriteTransitionIn(j, transitionIn);

    return j;
}

void ShaderEffect::Deserialize(const nlohmann::json& data) {
    name = data.value("name", "Untitled");
    startTime = data.value("startTime", 0.0f);
    endTime = data.value("endTime", 10.0f);
    track = ReadStoredTrack(data);

    const LoadedShaderFields fields = ReadShaderFields(data);
    if (!fields.ok)
        throw std::runtime_error(fields.error.empty() ? "Shader fields were not valid." : fields.error);

    m_shaderFilePath = fields.locator;
    m_origin = fields.origin;
    if (m_origin.locator.empty())
        m_origin.locator = m_shaderFilePath;
    // Mode is decided when the source compiles. Setting it here resized pins before the program existed.
    m_hasSnapshot = fields.hasSnapshot;
    m_snapshotSource = fields.appliedSource;
    m_inlineSource = fields.inlineSource;
    m_shaderSourceCode.clear();
    m_hasAppliedSource = false;

    m_carryAfterParse.clear();
    m_deserialized_controls = nlohmann::json();
    m_keybinds = SliderKeybindTable{};
    m_pendingKeybinds = nullptr;
    if (data.contains("keybinds"))
        m_pendingKeybinds = data["keybinds"];
    m_midi = MidiBindingTable{};
    m_pendingMidi = nullptr;
    if (data.contains("midiBindings"))
        m_pendingMidi = data["midiBindings"];
    if (fields.hasControlState) {
        m_carryAfterParse = fields.controls;
    } else if (fields.hasLegacyControls) {
        m_deserialized_controls = fields.legacyControls;
    }
    if (data.contains("input_ids")) {
        std::string inputError;
        if (!ReadInputIdList(data["input_ids"], m_deserialized_input_ids, inputError))
            throw std::runtime_error(inputError);
    }
    m_overrides = {};
    if (data.contains("texture_overrides")) {
        for (const TextureOverrideSpec& spec : ParseTextureOverrideList(data["texture_overrides"].dump())) {
            if (spec.pin >= 0 && spec.pin < 4)
                m_overrides[static_cast<size_t>(spec.pin)] = spec;
        }
    }
    ReadTransitionIn(data, transitionIn);
}

void ShaderEffect::ResetParameters() {
    m_deserialized_controls = nlohmann::json();
    m_carryAfterParse.clear();
    if (!m_shaderSourceCode.empty()) {
        ApplyShaderCode(m_shaderSourceCode);
    }
}

bool ShaderEffect::TryGetSourceWriteTime(std::filesystem::file_time_type& out) const {
    if (!HotReloadEligible(m_origin))
        return false;
    std::error_code ec;
    const auto stamp = std::filesystem::last_write_time(m_origin.locator, ec);
    if (ec)
        return false;
    out = stamp;
    return true;
}

bool ShaderEffect::SourceFileIsNewer() const {
    std::filesystem::file_time_type stamp;
    if (!TryGetSourceWriteTime(stamp))
        return false;
    return stamp > m_lastWriteTime;
}

bool ShaderEffect::CheckForUpdatesAndReload() {
    if (!HotReloadEligible(m_origin))
        return false;

    std::error_code ec;
    const auto current_write_time = std::filesystem::last_write_time(m_origin.locator, ec);
    if (ec) {
        static std::string last_error;
        if (last_error != ec.message()) {
            std::cerr << "[Hot-Reload] Filesystem error for " << m_origin.locator << ": " << ec.message() << std::endl;
            last_error = ec.message();
        }
        return false;
    }
    if (!(current_write_time > m_lastWriteTime))
        return false;

    // Advance the stamp even when the new text fails, so a broken save is not retried every second.
    m_lastWriteTime = current_write_time;
    std::string loadError;
    const std::string text = LoadShaderSourceFile(m_origin.locator, loadError);
    if (!loadError.empty()) {
        m_compileErrorLog = "File load error: " + loadError;
        m_unappliedDraft.clear();
        m_lastApplyCommitted = false;
        return true;
    }
    ApplyShaderCode(text);
    return true;
}

std::unique_ptr<Effect> ShaderEffect::Clone() const {
    ShaderBundle live;
    live.source = m_shaderSourceCode;
    live.shadertoyMode = m_isShadertoyMode;
    live.pinCount = static_cast<int>(m_inputs.size());
    live.controls = ExportControls();

    const ShaderClonePlan plan = PlanShaderClone(live, m_origin);
    // Fresh id. Inputs, uniform locations, and shader time are not copied; Load compiles the applied source.
    auto newEffect = std::make_unique<ShaderEffect>("", m_fboWidth, m_fboHeight, false);
    newEffect->name = this->name + " (Copy)";
    newEffect->m_origin = plan.origin;
    newEffect->m_shaderFilePath = plan.origin.locator;
    newEffect->m_snapshotSource = plan.appliedSource;
    newEffect->m_hasSnapshot = !plan.appliedSource.empty();
    newEffect->m_carryAfterParse = plan.values;
    const nlohmann::json copiedBinds = KeybindsToJson(m_keybinds, id);
    if (!copiedBinds.empty())
        newEffect->m_pendingKeybinds = copiedBinds;
    else if (!m_pendingKeybinds.is_null())
        newEffect->m_pendingKeybinds = m_pendingKeybinds;
    const nlohmann::json copiedMidi = MidiBindingsToJson(m_midi, id);
    if (!copiedMidi.empty())
        newEffect->m_pendingMidi = copiedMidi;
    else if (!m_pendingMidi.is_null())
        newEffect->m_pendingMidi = m_pendingMidi;
    newEffect->m_colorCycleState = this->m_colorCycleState;
    newEffect->m_overrides = this->m_overrides;
    newEffect->transitionIn = this->transitionIn;
    return newEffect;
}

// REAL-TIME PALETTE SYNCHRONIZATION METHOD
// Continuously syncs secondary palette controls to primary gradients
void ShaderEffect::updatePaletteSync() {
    // Find the primary control that generates gradients
    const ShaderToyUniformControl* primaryControl = nullptr;
    for (const auto& control : m_shadertoyUniformControls) {
        if (control.isColor && control.paletteMode == 1 && control.gradientMode && !control.gradientColors.empty()) {
            primaryControl = &control;
            break; // Use the first primary gradient we find
        }
    }

    if (!primaryControl || primaryControl->gradientColors.empty()) {
        return; // No primary gradient available
    }

    const auto& gradient = primaryControl->gradientColors;
    size_t gradientSize = gradient.size();

    // Update all secondary controls in sync mode
    for (auto& control : m_shadertoyUniformControls) {
        if (control.isColor && control.paletteMode == 2) {
            // This control is in sync mode - determine sampling position
            float samplePos = 0.0f;
            std::string baseName = control.name;

            // Determine sampling position based on control name (semantic keywords)
            if (baseName.find("Primary") != std::string::npos || baseName.find("_main") != std::string::npos || baseName.find("_primary") != std::string::npos) {
                samplePos = 0.0f; // Start of gradient
            } else if (baseName.find("Secondary") != std::string::npos || baseName.find("_secondary") != std::string::npos) {
                samplePos = 0.25f; // Quarter way through gradient
            } else if (baseName.find("Tertiary") != std::string::npos || baseName.find("_tertiary") != std::string::npos) {
                samplePos = 0.5f; // Middle of gradient
            } else if (baseName.find("Accent") != std::string::npos || baseName.find("_accent") != std::string::npos) {
                samplePos = 0.75f; // Three-quarters through gradient
            } else if (baseName.find("Highlight") != std::string::npos || baseName.find("_highlight") != std::string::npos) {
                samplePos = 1.0f; // End of gradient
            } else {
                // Default: evenly space sync controls across gradient
                int syncCount = 0;
                int syncIndex = 0;
                for (size_t i = 0; i < m_shadertoyUniformControls.size(); ++i) {
                    const auto& other = m_shadertoyUniformControls[i];
                    if (other.isColor && other.paletteMode == 2) {
                        syncCount++;
                        if (&other == &control) {
                            syncIndex = syncCount - 1;
                        }
                    }
                }
                samplePos = syncCount > 1 ? static_cast<float>(syncIndex) / (syncCount - 1) : 0.0f;
            }

            // Sample from the gradient
            size_t sampleIndex = static_cast<size_t>(samplePos * (gradientSize - 1));
            sampleIndex = std::min(sampleIndex, gradientSize - 1);

            const glm::vec3& sampledColor = gradient[sampleIndex];

            // Update control values - this is the real-time sync!
            control.v3Value[0] = sampledColor.x;
            control.v3Value[1] = sampledColor.y;
            control.v3Value[2] = sampledColor.z;
            if (control.glslType == "vec4") {
                control.v4Value[3] = 1.0f;
            }
        }
    }
}

void ShaderEffect::InitializeDummyTexture() {
    if (s_dummyTexture == 0) {
        glGenTextures(1, &s_dummyTexture);
        glBindTexture(GL_TEXTURE_2D, s_dummyTexture);
        unsigned char blackPixel[] = {0, 0, 0, 255};
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, blackPixel);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        std::cout << "Initialized Dummy Texture for unbound shader inputs." << std::endl;
    }
}
