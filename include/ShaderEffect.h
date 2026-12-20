#pragma once

#include "Effect.h"
#include "FramebufferAlloc.h"
#include "ShaderClock.h"
#include "ShaderParser.h"
#include "ShaderStateIO.h"
#include "MidiMap.h"
#include "SliderGroups.h"
#include "SliderKeybinds.h"
#include "PerformSliderControls.h"
#include "ColorPaletteGenerator.h"
#include "ColourDial.h"
#include "TextureSpec.h"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <glm/glm.hpp>

class ShaderEffect : public Effect {
public:
    ShaderEffect(const std::string& initialShaderPath = "", int initialWidth = 800, int initialHeight = 600, bool isShadertoy = false);
    ~ShaderEffect() override;

    void Load() override;
    void Update(float currentTime) override;
    // One frame of the shared shader clock, at this node's u_speed. Not a render.
    void AdvanceClock(const ShaderClockStep& step);
    void Render() override;
    void RenderUI() override;
    GLuint GetOutputTexture() const override;
    bool GetOutputSize(int& width, int& height) const override;
    void ResizeFrameBuffer(int width, int height);

    int GetInputPinCount() const override;
    void SetInputEffect(int pinIndex, Effect* inputEffect) override;
    Effect* GetInputEffect(int pinIndex) const override;
    void EnsureInputPinCount(size_t count);
    const std::vector<Effect*>& GetInputs() const { return m_inputs; }

    bool LoadShaderFromFile(const std::string& filePath);
    bool LoadShaderFromSource(const std::string& sourceCode);
    void ApplyShaderCode(const std::string& newShaderCode);
    void SetShadertoyMode(bool mode);
    bool IsShadertoyMode() const; // Added getter

    void SetMouseState(float x, float y, float click_x, float click_y);
    void SetDisplayResolution(int width, int height);
    void SetDeltaTime(float dt) { m_deltaTime = dt; }
    void IncrementFrameCount() { m_frameCount++; }
    void SetAudioAmplitude(float amp);
    // iAudioBands: normalised 0..1, per frame, no smoothing.
    void SetAudioBands(const std::array<float, 4>& bands);
    // iAudioBandsAtt: the same components through the snap-attack / decay envelope.
    void SetAudioBandsAtt(const std::array<float, 4>& bandsAtt);
    void SetCameraState(const glm::vec3& pos, const glm::mat4& viewMatrix);
    void SetLightPosition(const glm::vec3& pos);

    const std::string& GetShaderSource() const { return m_shaderSourceCode; }
    const std::string& GetCompileErrorLog() const { return m_compileErrorLog; }
    void SetSourceFilePath(const std::string& path);
    const std::string& GetSourceFilePath() const;
    void SetRemoteOrigin(const std::string& shadertoyId, const std::string& passName);
    const ShaderOrigin& GetOrigin() const { return m_origin; }
    // Text that failed to compile. Empty after a successful apply.
    const std::string& UnappliedDraft() const { return m_unappliedDraft; }
    bool LastApplyCommitted() const { return m_lastApplyCommitted; }
    const std::string& LoadNotice() const override;

    // Successful shrinks ask this to unlink pins 1..n through the graph. Pin, not whole-node.
    using ShaderPinUnlinkFn = void (*)(int nodeId, int pin);
    static void SetShaderPinUnlink(ShaderPinUnlinkFn unlink);

    nlohmann::json Serialize() const override;
    void Deserialize(const nlohmann::json& data) override;
    void ResetParameters() override;

    std::unique_ptr<Effect> Clone() const override;

    bool CheckForUpdatesAndReload();
    bool SourceFileIsNewer() const;
    bool TryGetSourceWriteTime(std::filesystem::file_time_type& out) const;

    const std::vector<int>& GetDeserializedInputIds() const { return m_deserialized_input_ids; }

    // For UI-driven texture loading
    void SetChannelPendingTextureLoad(int channelIndex) { m_channelPendingTextureLoad = channelIndex; }
    int GetChannelPendingTextureLoad() const { return m_channelPendingTextureLoad; }
    void ClearChannelPendingTextureLoad() { m_channelPendingTextureLoad = -1; }

    // Scene generation seen by the palette popup. A reload passes a new epoch.
    void SetInterfaceEpoch(uint64_t epoch) { m_interfaceEpoch = epoch; }

    // The Perform panel and the main loop share one bind session and one status line.
    static void SetPerformBindUi(BindSession* session, std::string* status);
    // 0–100. 0 is instant. Shared by every shader node.
    static void SetGlidePercent(float percent);
    static float GlidePercent();
    void RampHeldKeys(float deltaTime, bool shift, bool ctrl, bool textInput,
        bool (*keyDown)(int key, void* user), void* user, std::string& status);
    const SliderKeybindTable& Keybinds() const { return m_keybinds; }
    SliderKeybindTable& Keybinds() { return m_keybinds; }

    // Separate from the keyboard bind session so the two listens do not fight.
    static void SetPerformMidiUi(MidiLearnSession* session, std::string* status);
    // Writes the target through SetTarget. A locked slider is left alone.
    // A text field does not block this. Notes drive checkboxes only.
    void ApplyMidiEvent(const MidiEvent& event, std::string& status);
    // After a value bind from a strip's knob or fader: binds the strip's other controls to this uniform.
    // A number slider gets its four buttons. A colour gets hue on the knob, brightness on the fader, and
    // harmony next and previous (palettes), reset and lock on the buttons. `enabled` false only drops what
    // an earlier auto-bind made. Returns the status line, or empty when the bind is not on a strip.
    std::string AutoBindMidiStrip(const std::string& uniformName, const std::string& displayName, bool enabled,
        const std::function<bool(int channel, int note)>& noteUsedElsewhere,
        const std::function<bool(int channel, int cc)>& ccUsedElsewhere);
    // LED state for this node's MIDI binds. `wanted` is keyed by LED and holds the value to show
    // (a lit note is 127, a lit knob ring is kMidiKnobLedLit). A lock button is lit while its
    // slider is locked. `flashOnPress` collects the buttons that blink when pressed.
    // `knobLedCandidate` picks the message that lights the LED under a bound strip's knob or fader (-1: none).
    void CollectMidiLeds(std::map<MidiLedKey, int>& wanted, std::vector<MidiLedKey>& flashOnPress, int knobLedCandidate) const;
    const MidiBindingTable& MidiBinds() const { return m_midi; }
    MidiBindingTable& MidiBinds() { return m_midi; }

    static void InitializeDummyTexture();

private:
    void RememberSourceStamp();
    void FetchUniformLocations();
    void ParseShaderControls();
    // `carry` is applied after the source is parsed. Null keeps source defaults (Apply, F5, Reset).
    void ApplyTransactional(const std::string& newShaderCode, const std::vector<ShaderControlState>* carry);
    void OverlayCarriedControls(const std::vector<ShaderControlState>& carried);
    std::vector<ShaderControlState> ExportControls() const;
    std::string LoadShaderSourceFile(const std::string& filePath, std::string& errorMsg);
    void RenderNativeParamsUI();
    void RenderShadertoyParamsUI();
    void RenderParsedUniformsUI();
    void RememberDeclaredDefaults();
    void RetainSliderLocks();
    void ResetUniformToDeclared(ShaderToyUniformControl& control);
    void RenderOneParsedUniform(ShaderToyUniformControl& control);
    void ApplyControlGlide();
    static bool GlideActive();
    void RenderScalarRow(ShaderToyUniformControl& control);
    void HandleUniformHover(ShaderToyUniformControl& control, bool hovered, int componentIndex);
    void ClaimPerformWheel();
    bool EditColorValue(ShaderToyUniformControl& control, const std::string& imguiLabel, int components, float itemWidth);
    void DrawLockButton(const std::string& uniformName);
    void DrawResetButton(ShaderToyUniformControl& control);
    void DrawBindButton(const ShaderToyUniformControl& control);
    void DrawMidiLearnButton(const ShaderToyUniformControl& control);
    void DrawSliderAccessories(ShaderToyUniformControl& control, bool sameLine);
    void DrawSliderContextMenu(ShaderToyUniformControl& control);
    SliderControlMarks MarksFor(const ShaderToyUniformControl& control) const;
    std::string BindCaption(const ShaderToyUniformControl& control) const;
    std::string MidiLearnCaption(const ShaderToyUniformControl& control) const;
    std::string MidiBadgeText(const ShaderToyUniformControl& control) const;
    std::string ClearMidiBinding(const ShaderToyUniformControl& control, const std::string& label);
    void RunMidiButton(ShaderToyUniformControl& control, MidiButtonAction action, std::string& status);
    // Moves a colour's hue, brightness or saturation. Writes the RGB target, so Glide and palettes follow.
    void ApplyColourDial(ShaderToyUniformControl& control, MidiColourDial dial, bool relative, int steps, float norm,
        const std::string& badge, std::string& status);
    void StepHarmonyByMidi(ShaderToyUniformControl& control, int direction, const std::string& badge, std::string& status);
    // Control names plus the brightness and saturation bind names of each colour control.
    std::vector<std::string> MidiBindNames() const;
    void SyncKeybindsToControls();
    void SyncMidiBindingsToControls();
    void RebuildPaletteFromBase(ShaderToyUniformControl& control);
    void RenderColorCycleUI();
    void GetGradientColor(float t, float* outColor);
    void RenderEnhancedColorControl(ShaderToyUniformControl& control, const std::string& label, int components);
    void updatePaletteSync(); // REAL-TIME PALETTE SYNCHRONIZATION
    void SyncChannelTextures();
    void ReleaseChannelTextures();
    const SamplerDeclaration* DeclarationFor(int channel) const;
    std::string ChannelSourceLabel(int channel) const;
    void SetTexturePick(int channel, const ManifestTexture& entry);
    void ClearTexturePick(int channel);

    GLuint m_shaderProgram;
    // Bumped on every committed program swap. Uniform uploads must match it.
    uint64_t m_programGeneration = 0;
    bool m_isShadertoyMode;
    bool m_shaderLoaded;
    bool m_debugLogged;
    float m_time;
    float m_deltaTime;
    int m_frameCount;
    float m_audioAmp;
    GLint m_iAudioAmpLoc;
    GLint m_iAudioBandsLoc;
    GLint m_iAudioBandsAttLoc;
    ShaderParser m_shaderParser;
    GLint m_iChannel0SamplerLoc;
    GLint m_iChannel1SamplerLoc;
    GLint m_iChannel2SamplerLoc;
    GLint m_iChannel3SamplerLoc;
    GLuint m_fboID;
    GLuint m_fboTextureID;
    GLuint m_rboID;
    int m_fboWidth;
    int m_fboHeight;
    // Suppresses a repeat of the same failed resize until a success or a different failure.
    FramebufferFailureNote m_fboFailure;
    std::filesystem::file_time_type m_lastWriteTime;

    std::string m_shaderFilePath;
    std::string m_shaderSourceCode;
    std::string m_compileErrorLog;

    std::vector<Effect*> m_inputs;

    ShaderClock m_clock;

    // drivesPhase: one slot per slider that drives a phase uniform. The phase
    // values live in m_phases, keyed by target name, next to m_clock. They are
    // not part of the program, so a shader reload keeps them the way it keeps iTime.
    struct PhaseSlot {
        PhaseDriver decl;
        GLint location = -1;
        uint64_t programGeneration = 0;
    };
    ShaderPhases m_phases;
    std::vector<PhaseSlot> m_phaseSlots;
    std::vector<ShaderPhaseRate> PhaseRates() const;
    void RebuildPhaseDrivers();
    float m_mouseState[4];
    int m_currentDisplayWidth, m_currentDisplayHeight;

    // Shadertoy user uniforms
    std::array<float, 4> m_audioBands;     // raw band contract vector (normalised 0..1)
    std::array<float, 4> m_audioBandsAtt;  // same, through the envelope

    std::vector<ShaderToyUniformControl> m_shadertoyUniformControls;
    std::vector<std::string> m_uniformWarnings;
    std::vector<DefineControl> m_defineControls;
    std::vector<ConstVariableControl> m_constControls;

    // Uniform locations
    GLint m_iResolutionLocation = -1;
    GLint m_iTimeLocation = -1;
    GLint m_iTimeDeltaLocation = -1;
    GLint m_iFrameLocation = -1;
    GLint m_iMouseLocation = -1;
    GLint m_iChannel0ActiveLoc = -1;
    GLint m_iChannel1ActiveLoc = -1;
    GLint m_iChannel2ActiveLoc = -1;
    GLint m_iChannel3ActiveLoc = -1;
    GLint m_iChannelResolutionLoc = -1;
    GLint m_iCameraPositionLocation = -1;
    GLint m_iCameraMatrixLocation = -1;
    GLint m_iLightPositionLocation = -1;

    glm::vec3 m_cameraPosition;
    glm::mat4 m_cameraMatrix;
    glm::vec3 m_lightPosition;

    struct ColorCycleState {
        bool isEnabled = false;
        float speed = 1.0f;
        float cycleTime = 0.0f;
        int currentGradient = 0;
        NLOHMANN_DEFINE_TYPE_INTRUSIVE(ColorCycleState, isEnabled, speed, cycleTime, currentGradient);
    } m_colorCycleState;

    nlohmann::json m_deserialized_controls;
    std::vector<int> m_deserialized_input_ids;

    ShaderOrigin m_origin;
    std::string m_snapshotSource;
    std::string m_inlineSource;
    std::string m_pendingText;
    std::string m_unappliedDraft;
    std::string m_loadNotice;
    std::vector<ShaderControlState> m_carryAfterParse;
    bool m_hasSnapshot = false;
    bool m_hasPendingText = false;
    bool m_hasAppliedSource = false;
    bool m_lastApplyCommitted = false;

    int m_channelPendingTextureLoad = -1;
    uint64_t m_interfaceEpoch = 0;
    // In memory only. Not written to the scene, and not stored in imgui.ini.
    SliderLockSet m_sliderLocks;
    std::map<std::string, SliderValueState> m_declaredDefaults;
    bool m_performWheelClaimed = false;
    // Saved on the effect as a sibling "keybinds" object. Not part of control_state.
    SliderKeybindTable m_keybinds;
    nlohmann::json m_pendingKeybinds;
    // Saved on the effect as a sibling "midiBindings" object. Not part of control_state.
    MidiBindingTable m_midi;
    nlohmann::json m_pendingMidi;
    struct IntGlideDisplayed {
        float displayed = 0.0f;
        int uploaded = 0;
    };
    // Internal float while an int target glides. Not saved.
    std::map<std::string, IntGlideDisplayed> m_intGlide;
    std::map<std::string, std::array<float, 4>> m_vecGlide;
    // Hue, saturation and brightness behind each colour's RGB, so a dial keeps its hue through black and white.
    std::map<std::string, ColourDialState> m_colourDials;
    std::map<std::string, float> m_intRampAccum;
    // Last wheel component. Missing means the keyboard ramps the first component. -1 means every component.
    std::map<std::string, int> m_vecRampComponent;
    struct BoolKeyHold {
        bool down = false;
        bool up = false;
    };
    std::map<std::string, BoolKeyHold> m_boolHold;

    std::vector<SamplerDeclaration> m_samplerDecls;
    std::array<TextureOverrideSpec, 4> m_overrides{};
    std::array<TextureLease, 4> m_channelLease{};
    std::array<std::string, 4> m_pinWarning{};
    std::array<bool, 4> m_parseErrorLogged{};
    std::string m_textureNotice;
    // Joined when the console reads the notice, so a link applied after Load() can drop a stale line.
    mutable std::string m_shownNotice;
    // Set while a compile commits, so pin unlinks do not acquire textures that a rollback would drop.
    bool m_deferTextureSync = false;

    static GLuint s_dummyTexture;
    static ShaderPinUnlinkFn s_pinUnlink;
    static BindSession* s_bindSession;
    static std::string* s_bindStatus;
    static MidiLearnSession* s_midiLearn;
    static std::string* s_midiStatus;
    static float s_glidePercent;
};
