// RaymarchVibe - Real-time Shader Exploration
// main.cpp - FINAL BUILD VERSION
#define IMGUI_DEFINE_MATH_OPERATORS // Ensure this is defined before any ImGui header is included

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <iostream>
#include <string>
#include <fstream>
#include <sstream>
#include <vector>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include <cmath>
#include <map>
#include <set>
#include <algorithm>
#include <cctype>
#include <iomanip>
#include <regex>
#include <memory>
#include <optional>
#include <queue>
#include <mutex>
#include <nlohmann/json.hpp> // For scene save/load
#include <filesystem> // For std::filesystem::path
#include <chrono> // For recording timer
#include <cstdlib> // For exit
#include <cstdint>
#include <cstring>

// --- Core App Headers ---
#include "Effect.h"
#include "ShaderEffect.h"
#include "MidiMap.h"
#include "SliderGlide.h"
#include "ShaderClock.h"
#ifdef RAYMARCHVIBE_HAS_MIDI
#include "MidiInput.h"
#include "MidiOutput.h"
#endif
#include "Renderer.h"
#include "ShadertoyIntegration.h"

// --- ImGui and Widget Headers ---
// #define IMGUI_DEFINE_MATH_OPERATORS // Moved to top of file
#include "imgui.h"
#include "imgui_internal.h"      // For DockBuilder API
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "TextEditor.h"
#include "ImGuiSimpleTimeline.h"
#include "imnodes.h"
#include "ImGuiFileDialog.h"
#include "AudioSystem.h" // Added the actual AudioSystem header
#include "AnalysisFreshness.h"
#include "LoadedMediaView.h"
#include "NodeTemplates.h" // For node template factory functions
#include "OutputNode.h" // For the Scene Output node
#include "Bess/Config/Themes.h" // Added Themes header
#include "VideoRecorder.h"
#include "RecordingSession.h"
#include "RecordingTarget.h"
#include "OfflineClock.h"
#include "TransitionRenderer.h"
#include "EffectGraph.h"
#include "EditorSession.h"
#include "SceneDocument.h"
#include "SceneMaterialize.h"
#include "TextureCache.h"
#include "InputOwnership.h"
#include "PerformLayout.h"
#include "OutputWindow.h"
#include "PerformSliderControls.h"
#include "Playlist.h"
#include "TimelineModel.h"
#include "Utils.h"
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/rotate_vector.hpp>

// Placeholder Audio System has been removed.

// --- Window dimensions ---
const unsigned int SCR_WIDTH = 1280;
const unsigned int SCR_HEIGHT = 720;

// --- Global Constants ---
static const std::string PASSTHROUGH_EFFECT_NAME = "Passthrough (Final Output)";

// --- Forward Declarations ---
void framebuffer_size_callback(GLFWwindow* window, int width, int height);
void processInput(GLFWwindow *window, float deltaTime);
void mouse_cursor_position_callback(GLFWwindow* window, double xpos, double ypos);
void mouse_button_callback(GLFWwindow* window, int button, int action, int mods);
void scroll_callback(GLFWwindow* window, double xoffset, double yoffset);
void drop_callback(GLFWwindow* window, int count, const char** paths);
void window_focus_callback(GLFWwindow* window, int focused);

// New: GLFW error callback function
void glfw_error_callback(int error, const char* description) {
    std::cerr << "GLFW Error (" << error << "): " << description << std::endl;
}

void RenderMenuBar();
void RenderPerformPanel();
void RenderShaderEditorWindow();
void RenderEffectPropertiesWindow();
void RenderTimelineWindow();
void RenderGraphWindow();
void RenderHelpWindow();
void RenderKeyboardMap();
void RenderConsoleWindow();
void RenderAudioReactivityWindow();
void RenderMidiWindow();
void RenderShadertoyWindow();
void RenderFpsMeter();
void RenderCameraHelpText();
static void RenderHotReloadPrompt();
static void EndCameraGestures(GestureEvent event);
static void SeedSceneTracks();

std::vector<Effect*> GetRenderOrder(const std::vector<Effect*>& activeEffects, std::string& error);

TextEditor::ErrorMarkers ParseGlslErrorLog(const std::string& log);
void ClearErrorMarkers();
static void SwitchPresentedEffect(Effect* target, bool withTransition, bool forceCut);
static std::string LoadFileContent(const std::string& path, std::string& errorMsg); // Forward declaration

// --- Shader File I/O Helpers (New) ---
bool LoadShaderFromFileToEditor(const std::string& filePath, ShaderEffect* targetEffect, TextEditor& editor, std::string& consoleLog) {
    if (!targetEffect) {
        consoleLog = "Error: No shader effect selected to load into.";
        return false;
    }
    std::string errorMsg;
    std::string fileContent = LoadFileContent(filePath, errorMsg); // Existing helper to read file
    if (!errorMsg.empty()) {
        consoleLog = errorMsg;
        return false;
    }

    targetEffect->SetSourceFilePath(filePath);
    // Loading the text keeps the file locator. Load compiles once.
    targetEffect->LoadShaderFromSource(fileContent);
    targetEffect->Load();

    editor.SetText(fileContent);
    ClearErrorMarkers(); // Clear previous error markers

    const std::string& compileLog = targetEffect->GetCompileErrorLog();
    if (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos) {
        // It's a compile error/warning if "Successfully" or "applied successfully" is not found
        consoleLog = "Loaded shader: " + filePath + ", but with issues:\n" + compileLog;
        editor.SetErrorMarkers(ParseGlslErrorLog(compileLog)); // Parse and set new error markers
    } else {
        consoleLog = "Loaded shader: " + filePath + " successfully.";
    }
    return true;
}

bool SaveEditorContentToFile(const std::string& filePath, TextEditor& editor, ShaderEffect* targetEffectToUpdatePath, std::string& consoleLog) {
    if (filePath.empty()) {
        consoleLog = "Error: File path for saving cannot be empty.";
        return false;
    }
    std::string shaderCode = editor.GetText();
    std::string writeError;
    if (!Utils::WriteFileAtomically(filePath, shaderCode, writeError)) {
        consoleLog = "Error: " + writeError;
        return false;
    }

    consoleLog = "Shader saved to: " + filePath;
    if (targetEffectToUpdatePath) {
        targetEffectToUpdatePath->SetSourceFilePath(filePath);
    }
    return true;
}


void SaveScene(const std::string& filePath);
void LoadScene(const std::string& filePath);


// --- Global State ---
static std::vector<std::unique_ptr<Effect>> g_scene;
static Effect* g_selectedEffect = nullptr;
static EditorSession g_editorSession;
static SceneEpoch g_sceneEpoch;
static int g_hotReloadAskNode = -1;
static std::filesystem::file_time_type g_hotReloadAskStamp{};
static int g_hotReloadDeclinedNode = -1;
static std::filesystem::file_time_type g_hotReloadDeclinedStamp{};
static int g_selectedTimelineKey = -1;
static TimelineDrag g_timelineDrag;
static Renderer g_renderer;
static TransitionRenderer g_transitions;
// The picture last put on screen. A node click blends from this, even if ImNodes had cleared g_selectedEffect.
static Effect* g_lastShownEffect = nullptr;
static TextEditor g_editor;
static AudioSystem g_audioSystem;
VideoRecorder g_videoRecorder;
static Bess::Config::Themes g_themes; // Global Themes object
static bool g_showGui = true;
static bool g_verboseLogging = false; // Verbose terminal logging flag (set via CLI -verbose=ON)
static std::string g_initialShaderPath = "shaders/raymarch_v2.frag"; // Initial shader to load (overridable via CLI -load=PATH)

// Camera state
static bool g_cameraControlsEnabled = false;
static float g_cameraRadius = 5.0f;
static float g_cameraAzimuth = 0.0f;
static float g_cameraPolar = glm::pi<float>() / 2.0f;
static glm::vec3 g_cameraTarget = glm::vec3(0.0f, 0.0f, 0.0f);
static CameraGestureState g_cameraGestures;
static float g_lightRadius = 5.0f;
static float g_lightAzimuth = 0.0f;
static float g_lightPolar = glm::pi<float>() / 2.0f;
static double g_lastMouseX = 0.0, g_lastMouseY = 0.0;

// Recording state
static std::chrono::steady_clock::time_point g_recordingStartTime;
static bool g_offlineRendering = false;
static float g_offlineTime = 0.0f;
static int g_videoQuality = 2; // Default to High
static int g_audioBitrate = 1; // Default to 192k
static RecordingTarget::OverwritePrompt g_recordingName{"output.mp4"};
static int g_recordingFormat = 0;
static const char* g_recordingFormats[] = { "mp4", "mov" };
static bool g_recordAudio = true;
static RecordingSession g_recordingSession;
static std::string g_recordingError;
static OfflineClock g_offlineClock;
static bool g_offlineCapturePending = false;
static bool g_recordingStopRequested = false;
static int64_t g_offlineAudioRemainder = 0;
static std::vector<float> g_recordPullScratch;
// Realtime recordings capture one picture per 1/60. Shader time is each node's
// clock. The display may be faster.
static bool g_recordingClockLive = false;
static double g_recordingTimeOrigin = 0.0;
static double g_recordingTimeAccum = 0.0;
static int g_recordingTicks = -1;

// Window visibility flags. Perform is the right-hand panel. Graph, Help, and the
// keyboard map live on PerformLayout (F2, F6, and F7). Shader Editor and Console
// start closed so the picture fills the window; both stay in the View menu.
static PerformLayout g_performLayout;

// Playlist tab, F8, and the global Next/Prev MIDI binds. The model is scene state.
// The two flags and the learn slot are UI scratch for this frame's sidebar.
// Prev and Next are the playlist's own binds, saved with the scene. Play, Pause and Record
// are app-wide and saved in perform.json.
enum class PlaylistMidiListen { None, Prev, Next, Play, Pause, Record };
static PlaylistMidiListen g_playlistMidiLearn = PlaylistMidiListen::None;
static bool g_forcePlaylistTab = false;
static bool g_sidebarOnPlaylistTab = false;
static PlaylistModel g_playlist;
static PlaylistMidiBind g_midiPlayBind;
static PlaylistMidiBind g_midiPauseBind;
static PlaylistMidiBind g_midiRecordBind;
static bool g_midiAppBindsLoaded = false;

static void EnsureMidiAppBinds() {
    if (g_midiAppBindsLoaded)
        return;
    g_midiAppBindsLoaded = true;
    g_midiPlayBind = GetMidiAppBind(MidiAppAction::Play);
    g_midiPauseBind = GetMidiAppBind(MidiAppAction::Pause);
    g_midiRecordBind = GetMidiAppBind(MidiAppAction::Record);
}

static PlaylistMidiBind* MidiActionBindFor(PlaylistMidiListen slot) {
    EnsureMidiAppBinds();
    switch (slot) {
    case PlaylistMidiListen::Next: return &g_playlist.midiNext;
    case PlaylistMidiListen::Prev: return &g_playlist.midiPrev;
    case PlaylistMidiListen::Play: return &g_midiPlayBind;
    case PlaylistMidiListen::Pause: return &g_midiPauseBind;
    case PlaylistMidiListen::Record: return &g_midiRecordBind;
    case PlaylistMidiListen::None: break;
    }
    return nullptr;
}

// After a slider's value bind: bind the rest of the strip too when the control is on an MCU-style
// strip and the setting is on. A number slider gets its four buttons. A colour gets hue on the knob,
// brightness on the fader, harmony next and previous, reset and lock. A note or CC an app action
// (Play, Next, ...) uses is never taken. Returns the status line, which is `baseStatus` when there is no strip.
static std::string AutoBindStripFor(ShaderEffect& effect, const std::string& uniform, const std::string& display,
    const std::string& baseStatus) {
    const auto appBindUses = [](int channel, int number, bool note) {
        for (PlaylistMidiListen slot : {PlaylistMidiListen::Next, PlaylistMidiListen::Prev, PlaylistMidiListen::Play,
                 PlaylistMidiListen::Pause, PlaylistMidiListen::Record}) {
            const PlaylistMidiBind& bind = *MidiActionBindFor(slot);
            if (bind.bound && bind.note == note && bind.channel == channel && bind.number == number)
                return true;
        }
        return false;
    };
    const std::string status = effect.AutoBindMidiStrip(uniform, display, AutoBindStripButtons(),
        [&](int channel, int note) { return appBindUses(channel, note, true); },
        [&](int channel, int cc) { return appBindUses(channel, cc, false); });
    return status.empty() ? baseStatus : status;
}

static const char* MidiActionName(PlaylistMidiListen slot) {
    switch (slot) {
    case PlaylistMidiListen::Next: return "Next";
    case PlaylistMidiListen::Prev: return "Prev";
    case PlaylistMidiListen::Play: return "Play";
    case PlaylistMidiListen::Pause: return "Pause";
    case PlaylistMidiListen::Record: return "Record";
    case PlaylistMidiListen::None: break;
    }
    return "";
}

static void SaveMidiAppBind(PlaylistMidiListen slot);

// On-screen picture after aspect-fitting, used to letterbox beside Perform and to map iMouse.
// framebuffer is OpenGL bottom-left, in framebuffer pixels. window* is the same rect in GLFW
// window coordinates, also OpenGL bottom-left, for the cursor callback.
static ViewportFit g_displayFitFb;
static float g_displayFitWinX = 0.0f;
static float g_displayFitWinY = 0.0f;
static float g_displayFitWinW = 0.0f;
static float g_displayFitWinH = 0.0f;
static BindSession g_bindSession;
static MidiLearnSession g_midiLearn;
static std::string g_performKeyStatus;

// The three app-wide binds persist. Next and Prev ride on the scene.
static void SaveMidiAppBind(PlaylistMidiListen slot) {
    const PlaylistMidiBind* bind = MidiActionBindFor(slot);
    if (bind == nullptr)
        return;
    std::string error;
    if (slot == PlaylistMidiListen::Play)
        error = SetMidiAppBind(MidiAppAction::Play, *bind);
    else if (slot == PlaylistMidiListen::Pause)
        error = SetMidiAppBind(MidiAppAction::Pause, *bind);
    else if (slot == PlaylistMidiListen::Record)
        error = SetMidiAppBind(MidiAppAction::Record, *bind);
    if (!error.empty())
        g_performKeyStatus = error;
}
// 0–100. 0 is instant. Saved on the scene as "glide". Not per node.
static float g_glidePercent = 0.0f;
// Empty means no MIDI input is open. Saved on the scene as "midiDevice".
static std::string g_midiDeviceName;
#ifdef RAYMARCHVIBE_HAS_MIDI
static std::optional<MidiEvent> g_lastMidiEvent;
// The last few messages, newest last, so a mixer's fader and button traffic can be read.
static std::vector<std::string> g_recentMidiMessages;
// LED feedback goes to the output port of the same device as the input.
static MidiOutput g_midiOutput;
static MidiLedMirror g_ledMirror;
// Buttons that blink when pressed (max, min, reset, next, prev), and when each blink ends (glfw seconds).
static std::set<MidiLedKey> g_ledFlashable;
static std::map<MidiLedKey, double> g_ledFlashUntil;
// The LED probe in View > MIDI: which strip, and which candidate is lit (-1 when off).
static int g_probeStrip = 0;
static int g_probeIndex = -1;
static double g_probeLastSend = 0.0;
static double g_meterLastResend = 0.0;
// Button LEDs to send again once more at this time (glfw seconds). The controller's firmware can
// turn a button's LED off itself on release, sometimes a little after the release message.
static std::vector<std::pair<MidiLedKey, double>> g_ledResendAgain;
constexpr double kLedResendAgainSeconds = 0.05;
static int g_ledLastActiveNode = -1;
constexpr double kLedFlashSeconds = 0.15;
static int g_lastRecentBend = -1;
#endif
#ifdef RAYMARCHVIBE_HAS_MIDI
static MidiInput g_midiInput;
static std::vector<std::string> g_midiPortNames;
static bool g_midiPortsListed = false;
#endif
static bool g_escapeConsumedByBind = false;

static_assert(kBindKeySpace == GLFW_KEY_SPACE, "bind key codes must match GLFW");
static_assert(kBindKeyEscape == GLFW_KEY_ESCAPE, "bind key codes must match GLFW");
static_assert(kBindKeyEnter == GLFW_KEY_ENTER, "bind key codes must match GLFW");
static_assert(kBindKeyTab == GLFW_KEY_TAB, "bind key codes must match GLFW");
static_assert(kBindKeyBackspace == GLFW_KEY_BACKSPACE, "bind key codes must match GLFW");
static_assert(kBindKeyDelete == GLFW_KEY_DELETE, "bind key codes must match GLFW");
static_assert(kBindKeyF1 == GLFW_KEY_F1, "bind key codes must match GLFW");
static_assert(kBindKeyF2 == GLFW_KEY_F2, "bind key codes must match GLFW");
static_assert(kBindKeyF7 == GLFW_KEY_F7, "bind key codes must match GLFW");
static_assert(kBindKeyF11 == GLFW_KEY_F11, "bind key codes must match GLFW");
static_assert(kBindKeyF12 == GLFW_KEY_F12, "bind key codes must match GLFW");
static_assert(kBindKeyLeftShift == GLFW_KEY_LEFT_SHIFT, "bind key codes must match GLFW");
static_assert(kBindKeyLeftControl == GLFW_KEY_LEFT_CONTROL, "bind key codes must match GLFW");
static_assert(kBindKeyLeftAlt == GLFW_KEY_LEFT_ALT, "bind key codes must match GLFW");
static_assert(kBindKeyLeftSuper == GLFW_KEY_LEFT_SUPER, "bind key codes must match GLFW");
static_assert(kBindKeyRightShift == GLFW_KEY_RIGHT_SHIFT, "bind key codes must match GLFW");
static_assert(kBindKeyRightControl == GLFW_KEY_RIGHT_CONTROL, "bind key codes must match GLFW");
static_assert(kBindKeyRightAlt == GLFW_KEY_RIGHT_ALT, "bind key codes must match GLFW");
static_assert(kBindKeyRightSuper == GLFW_KEY_RIGHT_SUPER, "bind key codes must match GLFW");
static_assert(kBindKeyA == GLFW_KEY_A, "bind key codes must match GLFW");
static_assert(kBindKeyZ == GLFW_KEY_Z, "bind key codes must match GLFW");
static_assert(static_cast<int>('Q') == GLFW_KEY_Q, "letter binds must match GLFW");
static_assert(static_cast<int>('E') == GLFW_KEY_E, "letter binds must match GLFW");
static bool g_showShaderEditorWindow = false;
static bool g_showConsoleWindow = false;
// static bool g_showRenderViewWindow = true; // Render View is not a typical window, handled by main loop's final render pass.
static bool g_showTimelineWindow = false;
static bool g_showAudioWindow = false;
static bool g_showMidiWindow = false;
static bool g_showShadertoyWindow = false;
static bool g_showFpsMeter = false;

static char g_shadertoyApiKeyBuffer[256] = ""; // For user's API key

static bool g_enableAudioLink = false; // Changed to false
static ImFont* g_audioTitleFont = nullptr;
static ImFont* g_audioSmallFont = nullptr;
static std::string g_consoleLog = "Welcome to RaymarchVibe Demoscene Tool!";

// Second window that shows the composited frame. One struct, so the rest of the file
// does not grow another set of globals. The blit program is compiled on the main
// context (programs are shared). The VAO is created in the output context.
constexpr int kOutputWindowedDefaultW = 1280;
constexpr int kOutputWindowedDefaultH = 720;
// 5px glyphs plus a 1px gap, scaled so the menu is readable on a projector.
constexpr int kOutputMenuScale = 3;
constexpr int kOutputMenuAdvance = 6 * kOutputMenuScale;
constexpr int kOutputMenuItemHeight = 12 * kOutputMenuScale;
constexpr int kOutputMenuGutter = 9 * kOutputMenuScale;
constexpr int kOutputMenuPad = 4 * kOutputMenuScale;
constexpr int kOutputMenuLabelChars = 21; // "Fullscreen Borderless"
constexpr int kOutputMenuWidth =
    kOutputMenuGutter + kOutputMenuLabelChars * kOutputMenuAdvance + kOutputMenuPad;

struct OutputWindowGL {
    GLFWwindow* mainWindow = nullptr;
    GLFWwindow* window = nullptr;
    // Non-null only while fullscreen on a monitor that is still connected.
    GLFWmonitor* monitor = nullptr;
    OutputWindowSettings settings;
    std::vector<MonitorInfo> monitors;
    std::vector<GLFWmonitor*> monitorPtrs;
    GLuint program = 0;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLint textureUniform = -1;
    int windowedX = 80;
    int windowedY = 80;
    int windowedW = kOutputWindowedDefaultW;
    int windowedH = kOutputWindowedDefaultH;
    bool closeRequested = false;
    bool ignoreF9UntilRelease = false;
    bool ignoreEscapeUntilRelease = false;
    bool contextErrorLogged = false;
    // Right-click menu. Drawn in this window only, so it never enters a recording.
    OutputMenuState menu;
    int menuAnchorX = 0;
    int menuAnchorY = 0;
    GLuint menuProgram = 0;
    GLuint menuVao = 0;
    GLuint menuVbo = 0;
};

static OutputWindowGL g_output;

static void LogOutputSettings(const std::string& error);
static void RefreshOutputMonitors();
static void RememberWindowedRect();
static void MoveOutputToWindowed();
static void MoveOutputToMonitor(int index);
static void DestroyOutputWindow();
static void EnsureOutputWindow();
static void SetOutputOpen(bool open);
static void SelectOutputWindowed();
static void SelectOutputMonitor(int index);
static void NoteMissingOutputMonitor();
static void PollOutputWindowClose();
static void PresentOutputWindow(GLuint texture, int sourceW, int sourceH);
static void LoadAndApplyOutputWindow();
static void OutputMonitorCallback(GLFWmonitor* monitor, int event);
static void OutputKeyCallback(GLFWwindow* window, int key, int scancode, int action, int mods);
static void OutputMouseButtonCallback(GLFWwindow* window, int button, int action, int mods);
static void FullscreenOutputOnCurrentMonitor();
static void ApplyOutputCursor();

static float g_mouseState[4] = {0.0f, 0.0f, 0.0f, 0.0f};
static bool g_timeline_paused = false; // Reverted to false for default playback
// static float g_timeline_time = 0.0f; // This will be g_timelineState.currentTime_seconds // Unused variable
static bool g_timelineControlActive = false; // Added for explicit timeline UI control
static bool g_no_output_logged = false;

// --- Node Editor State for Delayed Positioning ---
#include <set> // Required for std::set
// static std::map<int, ImVec2> g_new_node_initial_positions; // Already included by ImGui
static std::set<int> g_nodes_requiring_initial_position;
static std::map<int, ImVec2> g_new_node_initial_positions;
static std::vector<int> g_nodes_to_delete;


// --- Drag and Drop Queue ---
struct DroppedFile {
    std::string path;
    ImVec2 drop_pos;
};
static std::vector<DroppedFile> g_dropped_files_queue;
static std::mutex g_dropped_files_mutex;

// --- Rate Limiting for Drag and Drop ---
static std::chrono::steady_clock::time_point g_last_drop_time;
static const std::chrono::milliseconds g_drop_cooldown(100); // Minimum 100ms between drops to prevent spam


// --- Timeline State (New) ---
#include "Timeline.h" // For TimelineState struct
static TimelineState g_timelineState;
// Shared shader-time step. The Reset button arms the flag; the stepper consumes it.
static ShaderClockStepper g_shaderClockStepper;
static bool g_shaderClockResetPending = false;

// Shader Templates
static const std::string nativeShaderTemplate = R"(#version 330 core
out vec4 FragColor;

uniform vec2 iResolution; // viewport resolution (in pixels)
uniform float iTime;       // shader playback time (in seconds)
uniform vec4 iMouse;      // mouse pixel coords. xy: current (if MLB down), zw: click

void main() {
    vec2 uv = gl_FragCoord.xy / iResolution.xy;
    FragColor = vec4(uv.x, uv.y, 0.5 + 0.5 * sin(iTime), 1.0);
}
)";

static const std::string shadertoyShaderTemplate = R"(// Common uniforms provided by Shadertoy
// uniform vec3 iResolution; // viewport resolution (in pixels)
// uniform float iTime;       // shader playback time (in seconds)
// uniform float iTimeDelta;  // render time (in seconds)
// uniform int iFrame;        // shader playback frame
// uniform vec4 iMouse;      // mouse pixel coords. xy: current (if MLB down), zw: click
// uniform sampler2D iChannel0; // input channel. XX = 2D/Cube
// uniform sampler2D iChannel1; // input channel. XX = 2D/Cube
// uniform sampler2D iChannel2; // input channel. XX = 2D/Cube
// uniform sampler2D iChannel3; // input channel. XX = 2D/Cube
// uniform vec3 iChannelResolution[4]; // channel resolution (in pixels)
// uniform float iChannelTime[4];       // channel playback time (in seconds)

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    // Normalized pixel coordinates (from 0 to 1)
    vec2 uv = fragCoord/iResolution.xy;

    // Time varying pixel color
    vec3 col = 0.5 + 0.5*cos(iTime+uv.xyx+vec3(0,2,4));

    // Output to screen
    fragColor = vec4(col,1.0);
}
)";


// --- Helper Functions ---

// Helper to display a little (?) mark which shows a tooltip when hovered.
// In your own code you may want to display an actual icon if you are using a merged icon font.
static void HelpMarker(const char* desc) {
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
        ImGui::TextUnformatted(desc);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

static Effect* FindEffectById(int effect_id) {
    for (const auto& effect_ptr : g_scene) {
        if (effect_ptr && effect_ptr->id == effect_id) {
            return effect_ptr.get();
        }
    }
    return nullptr;
}

// A connected Scene Output wins over the selection. outputNodeDrives is that case:
// clicking a node must not replace the chain, and must not start a blend.
static Effect* PresentedEffect(bool* outputNodeDrives) {
    for (const auto& effect : g_scene) {
        if (auto* outputNode = dynamic_cast<OutputNode*>(effect.get())) {
            if (outputNode->GetInputEffect()) {
                if (outputNodeDrives) *outputNodeDrives = true;
                return outputNode->GetInputEffect();
            }
        }
    }
    if (outputNodeDrives) *outputNodeDrives = false;
    return g_selectedEffect;
}

void MarkNodeForDeletion(int node_id) {
    // Add node to the deletion queue if it's not already there
    if (std::find(g_nodes_to_delete.begin(), g_nodes_to_delete.end(), node_id) == g_nodes_to_delete.end())
    {
        g_nodes_to_delete.push_back(node_id);
    }
}

// Helper function to add a new effect to the scene and set its initial position
void CreateAndPlaceNode(std::unique_ptr<Effect> newEffect, ImVec2 position) {
    if (newEffect) {
        Effect* rawPtr = newEffect.get();

        // Add to scene first, but keep ownership here until we're sure it loads successfully
        // Note: We need to move it to the scene and handle failures carefully

        try {
            g_scene.push_back(std::move(newEffect));
            rawPtr->Load();
            g_nodes_requiring_initial_position.insert(rawPtr->id);
            g_new_node_initial_positions[rawPtr->id] = position;
        }
        catch (const std::exception& e) {
            // Load failed - remove from scene and log error
            g_consoleLog += "ERROR: Failed to load effect '" + rawPtr->name + "', removing from scene. Exception: " + std::string(e.what()) + "\n";
            // Remove the failed effect from g_scene
            auto it = std::find_if(g_scene.begin(), g_scene.end(),
                [rawPtr](const std::unique_ptr<Effect>& eff) { return eff.get() == rawPtr; });
            if (it != g_scene.end()) {
                g_scene.erase(it);
            }
            // The unique_ptr went out of scope, so rawPtr is gone - no need to delete manually
        }
        catch (...) {
            // Catch any other exceptions (rare but possible)
            g_consoleLog += "ERROR: Fatal exception loading effect '" + rawPtr->name + "', removing from scene.\n";
            // Remove the failed effect from g_scene
            auto it = std::find_if(g_scene.begin(), g_scene.end(),
                [rawPtr](const std::unique_ptr<Effect>& eff) { return eff.get() == rawPtr; });
            if (it != g_scene.end()) {
                g_scene.erase(it);
            }
        }
    }
}

// Helper to load file content
static std::string LoadFileContent(const std::string& path, std::string& errorMsg) {
    std::ifstream file(path);
    if (!file.is_open()) {
        errorMsg = "Error: Could not open file: " + path;
        return "";
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    if (file.bad()) { // Check stream state after reading
        errorMsg = "Error: Failed to read file content from: " + path;
        return "";
    }
    errorMsg = ""; // Clear error message on success
    return buffer.str();
}

// Helper function to check for GL errors
void checkGLError(const std::string& label, bool logToGlobalConsole = true) {
    GLenum err;
    while((err = glGetError()) != GL_NO_ERROR) {
        std::string errorStr;
        switch(err) {
            case GL_INVALID_ENUM: errorStr = "INVALID_ENUM"; break;
            case GL_INVALID_VALUE: errorStr = "INVALID_VALUE"; break;
            case GL_INVALID_OPERATION: errorStr = "INVALID_OPERATION"; break;
            // GL_STACK_OVERFLOW and GL_STACK_UNDERFLOW are deprecated and may not be defined
            // case GL_STACK_OVERFLOW: errorStr = "STACK_OVERFLOW"; break;
            // case GL_STACK_UNDERFLOW: errorStr = "STACK_UNDERFLOW"; break;
            case GL_OUT_OF_MEMORY: errorStr = "OUT_OF_MEMORY"; break;
            case GL_INVALID_FRAMEBUFFER_OPERATION: errorStr = "INVALID_FRAMEBUFFER_OPERATION"; break;
            default: errorStr = "UNKNOWN_ERROR (" + std::to_string(err) + ")"; break;
        }
        std::string logMsg = "GL_ERROR (" + label + "): " + errorStr;
        std::cerr << logMsg << std::endl;
        if (logToGlobalConsole && g_consoleLog.size() < 4096) { // Prevent g_consoleLog from getting too huge
             g_consoleLog += logMsg + "\n";
        }
    }
}

// Verbose logging helper
static void VLog(const std::string& msg) {
    if (g_verboseLogging) {
        std::cout << "[VERBOSE] " << msg << std::endl;
    }
}

// CLI `-load=/shaders/...` resolves in the project shaders folder. A missing absolute path stays missing.
static bool ResolveShaderPath(const std::string& input, std::string& resolved, std::string& error, std::string& warning) {
    resolved.clear();
    error.clear();
    warning.clear();
    LocateRequest request;
    request.locator = input;
    std::error_code ec;
    request.currentFolder = std::filesystem::current_path(ec).string();
    if (!request.currentFolder.empty())
        request.projectShadersFolder = (std::filesystem::path(request.currentFolder) / "shaders").string();
    const LocateResult located = ResolveShaderLocator(request, [](const std::string& path) {
        std::error_code existsError;
        return std::filesystem::is_regular_file(path, existsError);
    });
    warning = located.warning;
    if (!located.ok) {
        error = located.error.empty() ? "Missing shader file '" + input + "'." : located.error;
        return false;
    }
    resolved = located.path;
    return true;
}

// Parse CLI flags like -verbose=ON and -load=PATH
static void ParseCommandLineArgs(int argc, char** argv) {
    if (argc <= 1) return;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i] ? std::string(argv[i]) : std::string();
        if (arg.empty()) continue;

        if (arg.rfind("-verbose", 0) == 0 || arg == "-v" || arg == "--verbose") {
            bool value = true; // default to ON if flag present
            size_t eq = arg.find('=');
            if (eq != std::string::npos) {
                std::string val = arg.substr(eq + 1);
                std::string up = val;
                std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c){ return (char)std::toupper(c); });
                if (up == "ON" || up == "1" || up == "TRUE" || up == "YES") value = true;
                else if (up == "OFF" || up == "0" || up == "FALSE" || up == "NO") value = false;
            }
            g_verboseLogging = value;
            if (g_verboseLogging) {
                std::cout << "[VERBOSE] Verbose logging enabled" << std::endl;
            }
            continue;
        }

        if (arg.rfind("-load", 0) == 0 || arg == "--load") {
            std::string val;
            size_t eq = arg.find('=');
            if (eq != std::string::npos) {
                val = arg.substr(eq + 1);
            } else if (arg == "--load" || arg == "-load") {
                if (i + 1 < argc) { val = argv[++i]; }
            }
            if (!val.empty()) {
                std::string resolved;
                std::string resolveError;
                std::string resolveWarning;
                if (ResolveShaderPath(val, resolved, resolveError, resolveWarning)) {
                    g_initialShaderPath = resolved;
                    if (!resolveWarning.empty())
                        std::cerr << resolveWarning << std::endl;
                    VLog(std::string("CLI requested shader load: ") + g_initialShaderPath);
                } else {
                    std::cerr << resolveError << std::endl;
                    std::cerr << "Continuing with default shader: " << g_initialShaderPath << std::endl;
                }
            }
            continue;
        }

        if (arg == "-h" || arg == "--help") {
            std::cout << "Usage: RaymarchVibe [-verbose=ON|OFF] [-load=PATH_TO_SHADER]\n";
            std::cout << "Examples:\n";
            std::cout << "  ./RaymarchVibe -verbose=ON -load=shaders/new_shader_test.frag\n";
            std::cout << "  ./RaymarchVibe -v -load=/shaders/new_shader_test.frag\n";
            continue; // don't exit, still launch the app
        }
    }
}


// --- UI Window Implementations ---

static int RecordingFilenameResize(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        std::string* text = static_cast<std::string*>(data->UserData);
        text->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = text->data();
    }
    return 0;
}

static bool RecordingFilenameInput(const char* label, std::string& text) {
    return ImGui::InputText(label, text.data(), text.capacity() + 1,
                            ImGuiInputTextFlags_CallbackResize, RecordingFilenameResize, &text);
}

static std::filesystem::path recordingBaseDirectory() {
    try {
        return std::filesystem::current_path();
    } catch (const std::exception&) {
        return {};
    }
}

static void reportRecordingRefusal(const char* reason) {
    g_recordingError = (reason != nullptr && reason[0] != '\0') ? reason : "Could not start recording.";
    g_consoleLog += "Recording: " + g_recordingError + "\n";
}

static void noteRecordingFailure() {
    g_recordingError = g_videoRecorder.get_last_error();
    if (g_recordingError.empty())
        g_recordingError = "Could not start recording.";
    g_consoleLog += "Recording: " + g_recordingError + "\n";
}

static void finishRecordingTake() {
    if (!g_videoRecorder.is_recording() && !g_recordingSession.active()) {
        g_recordingStopRequested = false;
        g_offlineCapturePending = false;
        return;
    }
    const std::string prior = g_recordingError;
    const VideoRecorder::StopReport report = g_videoRecorder.stop_recording();
    g_audioSystem.EndRecordPull();
    g_recordingSession.Stop();
    g_offlineCapturePending = false;
    g_recordingStopRequested = false;
    g_recordingClockLive = false;

    std::string message = report.message;
    if (!report.ok && message.empty())
        message = g_videoRecorder.get_last_error();
    if (!prior.empty()) {
        if (message.empty())
            message = prior;
        else if (prior != message)
            message = prior + " " + message;
    }
    if (message.empty())
        return;
    g_recordingError = message;
    if (prior.empty())
        g_consoleLog += "Recording: " + message + "\n";
    else if (!report.message.empty() && prior.find(report.message) == std::string::npos)
        g_consoleLog += "Recording: " + report.message + "\n";
}

static void failRecordingTake(const char* reason) {
    reportRecordingRefusal(reason != nullptr ? reason : "Recording stopped.");
    finishRecordingTake();
}

static bool refuseRecordingChange(RecordingSession::ChangeKind kind) {
    const RecordingSession::Decision decision = g_recordingSession.EvaluateChange(kind);
    if (decision.allowed)
        return false;
    reportRecordingRefusal(decision.reason);
    return true;
}

static void noteNextTakeSettings() {
    RecordingSession::NextTake next;
    next.filename = g_recordingName.text();
    next.quality = g_videoQuality;
    next.bitrate = g_audioBitrate;
    g_recordingSession.SetNextTake(next);
}

static RecordingSession::Request currentRecordingRequest() {
    RecordingSession::Request request;
    const auto source = g_audioSystem.GetCurrentAudioSource();
    request.source = (source == AudioSystem::AudioSource::Microphone)
        ? RecordingSession::SourceKind::Microphone
        : RecordingSession::SourceKind::AudioFile;
    request.recordAudio = g_recordAudio;
    request.offline = g_offlineRendering;
    request.fileLoaded = g_audioSystem.IsAudioFileLoaded();
    request.captureReady = g_audioSystem.IsCaptureDeviceInitialized();
    request.fileGeneration = g_audioSystem.FileGeneration();
    request.deviceGeneration = g_audioSystem.DeviceGeneration();
    int rate = 0;
    int channels = 0;
    g_audioSystem.ReadConcreteInputFormat(rate, channels);
    request.sampleRate = rate;
    request.channels = channels;
    return request;
}

struct RecordingStartContext {
    int width = 0;
    int height = 0;
    const char* failureReason = nullptr;
};

static bool recordingPrepareMicrophone(void* context, RecordingSession::Request* request) {
    auto* start = static_cast<RecordingStartContext*>(context);
    if (!g_audioSystem.InitializeAndStartSelectedCaptureDevice() && !g_audioSystem.IsCaptureDeviceInitialized()) {
        start->failureReason = RecordingSession::kDeviceFailed;
        return false;
    }
    int rate = 0;
    int channels = 0;
    g_audioSystem.ReadConcreteInputFormat(rate, channels);
    request->sampleRate = rate;
    request->channels = channels;
    request->captureReady = g_audioSystem.IsCaptureDeviceInitialized();
    request->deviceGeneration = g_audioSystem.DeviceGeneration();
    if (!request->captureReady) {
        start->failureReason = RecordingSession::kDeviceFailed;
        return false;
    }
    return true;
}

static bool recordingOpenFilePull(void* context, RecordingSession::Request*) {
    auto* start = static_cast<RecordingStartContext*>(context);
    if (!g_audioSystem.BeginRecordPull()) {
        start->failureReason = RecordingSession::kFileOpenFailed;
        return false;
    }
    return true;
}

static bool recordingOpenEncoder(void* context, const RecordingSession::Request* request) {
    auto* start = static_cast<RecordingStartContext*>(context);
    // Any file take is pulled on the main thread. The callback must not be a second producer.
    const bool pullAudio = request->recordAudio && request->source == RecordingSession::SourceKind::AudioFile;
    const bool started = g_videoRecorder.start_recording(
        request->outputPath, start->width, start->height, 60, g_recordingFormats[g_recordingFormat],
        request->recordAudio,
        request->sampleRate,
        request->channels,
        request->offline,
        static_cast<VideoRecorder::VideoQuality>(g_videoQuality),
        static_cast<VideoRecorder::AudioBitrate>(g_audioBitrate),
        pullAudio,
        request->source,
        g_recordingSession.generation() + 1,
        request->replaceApproved,
        request->approvedPath,
        true);
    if (!started) {
        start->failureReason = nullptr;
        return false;
    }
    return true;
}

static void recordingPauseAndSeek(void*) {
    // One seek, to the clock's sample. Repeating a float progress seek each tick
    // walks the decoder off the samples that belong to the picture.
    g_audioSystem.Pause();
    if (g_audioSystem.IsAudioFileLoaded() && g_offlineClock.armed() && g_offlineClock.cursorSamples() >= 0)
        g_audioSystem.SeekToPcmFrame(static_cast<ma_uint64>(g_offlineClock.cursorSamples()));
    if (g_offlineClock.armed())
        g_offlineTime = static_cast<float>(g_offlineClock.cursorSeconds());
}

static void recordingAbandonFilePull(void*) {
    g_audioSystem.EndRecordPull();
}

static bool submitFrozenAudio(const float* samples, int frames, const RecordingSession::Frozen& frozen) {
    if (samples == nullptr || frames <= 0 || frozen.channels <= 0)
        return false;
    const size_t extent = static_cast<size_t>(frames) * static_cast<size_t>(frozen.channels);
    if (!RecordingSession::BlockAccepted(frozen.sampleRate, frozen.channels, frozen.recordAudio,
                                         frames, frozen.channels, frozen.sampleRate, extent, extent))
        return false;
    g_videoRecorder.add_audio_frame(samples, frames, frozen.channels, frozen.sampleRate, extent);
    return true;
}

// One step of the frozen file, sized from the take rather than the live source selector.
// A short read is padded by the audio system. Returns false when the decoder shape drifted.
static bool pullFrozenFileBlock(const RecordingSession::Frozen& frozen, bool recordPull) {
    const RecordingSession::PullSpan span = RecordingSession::FramesForTake(
        frozen.sampleRate, frozen.channels, g_offlineAudioRemainder);
    if (!span.ok)
        return false;
    if (span.frames <= 0)
        return true;
    if (g_recordPullScratch.size() < span.sampleCount)
        g_recordPullScratch.resize(span.sampleCount);
    const ma_uint64 framesRead = recordPull
        ? g_audioSystem.ReadRecordPull(g_recordPullScratch.data(), static_cast<ma_uint32>(span.frames),
                                       static_cast<ma_uint32>(frozen.sampleRate), static_cast<ma_uint32>(frozen.channels))
        : g_audioSystem.ReadOfflineAudio(g_recordPullScratch.data(), static_cast<ma_uint32>(span.frames),
                                         static_cast<ma_uint32>(frozen.sampleRate), static_cast<ma_uint32>(frozen.channels));
    if (framesRead != static_cast<ma_uint64>(span.frames))
        return false;
    return submitFrozenAudio(g_recordPullScratch.data(), span.frames, frozen);
}

// Offline ticks already sized the block on the clock. Do not ask FramesForTake again.
static bool pullExactFileBlock(const RecordingSession::Frozen& frozen, int frames, size_t sampleCount, bool recordPull) {
    if (frames < 0 || frozen.channels <= 0)
        return false;
    if (frames == 0)
        return true;
    if (sampleCount != static_cast<size_t>(frames) * static_cast<size_t>(frozen.channels))
        return false;
    if (g_recordPullScratch.size() < sampleCount)
        g_recordPullScratch.resize(sampleCount);
    const ma_uint64 framesRead = recordPull
        ? g_audioSystem.ReadRecordPull(g_recordPullScratch.data(), static_cast<ma_uint32>(frames),
                                       static_cast<ma_uint32>(frozen.sampleRate), static_cast<ma_uint32>(frozen.channels))
        : g_audioSystem.ReadOfflineAudio(g_recordPullScratch.data(), static_cast<ma_uint32>(frames),
                                         static_cast<ma_uint32>(frozen.sampleRate), static_cast<ma_uint32>(frozen.channels));
    if (framesRead != static_cast<ma_uint64>(frames))
        return false;
    return submitFrozenAudio(g_recordPullScratch.data(), frames, frozen);
}

// The block is what this saved frame hears and what the shader reacts to.
// If the pull decoder is gone, the take stops. The microphone is not a substitute.
static void pullRealtimeFileAudio() {
    if (!g_videoRecorder.is_recording() || !g_recordingSession.active())
        return;
    const RecordingSession::Frozen frozen = g_recordingSession.frozen();
    if (frozen.producer != RecordingSession::ProducerKind::RealtimeFilePull)
        return;
    if (!g_audioSystem.IsRecordPullActive()) {
        failRecordingTake("The recording audio file is no longer available. The take was stopped.");
        return;
    }
    if (!pullFrozenFileBlock(frozen, true))
        failRecordingTake("The recording audio file no longer matches this take. The take was stopped.");
}

// Starts a take from the menu settings. The policy runs before any device, file, encoder, or transport work.
static bool beginRecording(const std::string& absolutePath, bool replaceApproved) {
    if (g_videoRecorder.is_recording() || g_recordingSession.active() || absolutePath.empty())
        return false;

    RecordingSession::Request request = currentRecordingRequest();
    const RecordingSession::Decision preview = RecordingSession::EvaluateStart(request);
    if (!preview.allowed) {
        reportRecordingRefusal(preview.reason);
        return false;
    }

    GLFWwindow* window = glfwGetCurrentContext();
    if (!window) {
        reportRecordingRefusal("Cannot start recording: no OpenGL window.");
        return false;
    }
    int fb_width = 0;
    int fb_height = 0;
    glfwGetFramebufferSize(window, &fb_width, &fb_height);
    fb_width &= ~1;
    fb_height &= ~1;
    g_offlineAudioRemainder = 0;
    g_offlineCapturePending = false;
    if (request.offline) {
        std::string clockError;
        const int rate = request.recordAudio ? request.sampleRate : 0;
        const int channels = request.recordAudio ? request.channels : 0;
        const double cursor = static_cast<double>(g_timelineState.currentTime_seconds);
        if (!g_offlineClock.reset(cursor, rate, channels, OfflineClock::kStepHz, clockError)) {
            g_recordingError = clockError;
            g_consoleLog += "Recording: " + g_recordingError + "\n";
            return false;
        }
        g_offlineTime = static_cast<float>(g_offlineClock.cursorSeconds());
    }
    request.outputPath = absolutePath;
    request.replaceApproved = replaceApproved;
    request.approvedPath = replaceApproved ? absolutePath : std::string();
    request.fps = OfflineClock::kStepHz;

    RecordingStartContext start;
    start.width = fb_width;
    start.height = fb_height;
    RecordingSession::StartHooks hooks;
    hooks.context = &start;
    hooks.failureReason = &start.failureReason;
    hooks.prepareMicrophone = recordingPrepareMicrophone;
    hooks.openFilePull = recordingOpenFilePull;
    hooks.openEncoder = recordingOpenEncoder;
    hooks.pauseAndSeek = recordingPauseAndSeek;
    hooks.abandonFilePull = recordingAbandonFilePull;

    const RecordingSession::Decision decision = g_recordingSession.TryStart(request, hooks, nullptr);
    if (!decision.allowed) {
        if (start.failureReason != nullptr && start.failureReason[0] != '\0')
            reportRecordingRefusal(start.failureReason);
        else if (decision.reason != nullptr && decision.reason[0] != '\0'
                 && std::string(decision.reason) != RecordingSession::kEncoderFailed)
            reportRecordingRefusal(decision.reason);
        else
            noteRecordingFailure();
        return false;
    }

    g_recordingError.clear();
    g_recordingStartTime = std::chrono::steady_clock::now();
    return true;
}

static void requestStartRecording() {
    if (g_videoRecorder.is_recording() || g_recordingSession.active() || g_recordingStopRequested)
        return;
    const RecordingSession::Request request = currentRecordingRequest();
    const RecordingSession::Decision preview = RecordingSession::EvaluateStart(request);
    if (!preview.allowed) {
        reportRecordingRefusal(preview.reason);
        return;
    }
    const RecordingTarget::RealFs files;
    const RecordingTarget::StartDecision decision = g_recordingName.request(files, recordingBaseDirectory());
    if (decision.kind == RecordingTarget::StartKind::Refuse) {
        g_recordingError = decision.message;
        g_consoleLog += "Recording: " + g_recordingError + "\n";
        return;
    }
    if (decision.kind == RecordingTarget::StartKind::Ask)
        return;
    beginRecording(decision.absolute, false);
}

// Folder last used by File > Load Shader. Empty until the dialog closes on a real directory.
static std::string g_lastShaderLoadDirectory;

static void rememberShaderLoadDirectory(const std::filesystem::path& candidate) {
    std::error_code ec;
    std::filesystem::path directory = candidate;
    if (directory.empty())
        return;
    if (!std::filesystem::is_directory(directory, ec))
        directory = directory.parent_path();
    if (!directory.empty() && std::filesystem::is_directory(directory, ec))
        g_lastShaderLoadDirectory = directory.string();
}

static std::string shaderLoadDialogStartPath() {
    std::error_code ec;
    if (!g_lastShaderLoadDirectory.empty() && std::filesystem::is_directory(g_lastShaderLoadDirectory, ec))
        return g_lastShaderLoadDirectory;
    return ".";
}

static void OpenShaderFileDialog(const char* dialogKey, const char* title) {
    IGFD::FileDialogConfig config;
    config.path = shaderLoadDialogStartPath();
    config.countSelectionMax = 1;
    ImGuiFileDialog::Instance()->OpenDialog(dialogKey, title, ".frag,.fs,.glsl,.*", config);
}

static bool ShaderCompileFailed(const ShaderEffect& effect) {
    const std::string& log = effect.GetCompileErrorLog();
    return !log.empty()
        && log.find("Successfully") == std::string::npos
        && log.find("applied successfully") == std::string::npos;
}

// Adds a compiled shader node and leaves the current selection alone.
// On failure the node is not added and the console explains why.
static ShaderEffect* AddShaderNodeFromFile(const std::string& filePathName) {
    const std::string justFileName = std::filesystem::path(filePathName).filename().string();
    auto newEffect = std::make_unique<ShaderEffect>(filePathName, SCR_WIDTH, SCR_HEIGHT);
    newEffect->name = justFileName.empty() ? "Untitled Shader" : justFileName;
    newEffect->Load();
    if (ShaderCompileFailed(*newEffect)) {
        g_consoleLog = "Error loading shader " + justFileName + " into new effect. Log: " + newEffect->GetCompileErrorLog();
        return nullptr;
    }
    ShaderEffect* added = newEffect.get();
    const int addedId = added->id;
    g_scene.push_back(std::move(newEffect));
    g_editorSession.NoteAddedNode(addedId);
    return added;
}

// F8 and Playlist (F8). Hidden sidebar opens on the Playlist tab. Already there, it hides.
// Visible on Perform, it switches to Playlist. View → Perform still restores the last tab.
static void TogglePlaylistSidebar() {
    if (!g_performLayout.PerformVisible()) {
        g_performLayout.SetPerformVisible(true);
        g_forcePlaylistTab = true;
        g_sidebarOnPlaylistTab = true;
        return;
    }
    if (g_sidebarOnPlaylistTab) {
        g_performLayout.SetPerformVisible(false);
        return;
    }
    g_forcePlaylistTab = true;
    g_sidebarOnPlaylistTab = true;
}

void RenderMenuBar() {
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Load Shader..."))
                OpenShaderFileDialog("LoadShaderDlgKey", "Choose Shader File");
            {
                // Shadertoy Mode for the shader shown in the Perform panel (moved out of the panel).
                auto* stNode = dynamic_cast<ShaderEffect*>(FindEffectById(g_performLayout.ActiveNodeId()));
                bool stMode = stNode && stNode->IsShadertoyMode();
                if (ImGui::MenuItem("Shadertoy Mode", nullptr, &stMode, stNode != nullptr)) {
                    stNode->SetShadertoyMode(stMode);
                    stNode->ApplyShaderCode(stNode->GetShaderSource());
                    g_consoleLog = stNode->GetCompileErrorLog();
                }
                ImGui::Separator();
            }
            bool canSave = (g_selectedEffect && dynamic_cast<ShaderEffect*>(g_selectedEffect));
            if (ImGui::MenuItem("Save Shader", nullptr, false, canSave)) {
                if (g_editorSession.BoundNodeId() == (g_selectedEffect ? g_selectedEffect->id : -1))
                    g_editorSession.NoteEditorText(g_editor.GetText());
                const EditorSession::SaveDecision decision = g_editorSession.DecideDirectSave();
                if (decision.allow) {
                    if (auto* se = dynamic_cast<ShaderEffect*>(FindEffectById(g_editorSession.BoundNodeId()))) {
                        if (SaveEditorContentToFile(decision.path, g_editor, se, g_consoleLog))
                            g_editorSession.NoteSaved(decision.path, g_editor.GetText());
                    } else {
                        g_consoleLog = "Save refused: the editor is not bound to a shader file.";
                    }
                } else {
                    std::string openError;
                    if (g_editorSession.OpenSaveAs(g_sceneEpoch.current, openError))
                        ImGuiFileDialog::Instance()->OpenDialog("SaveShaderAsDlgKey", "Save Shader As...", ".frag,.fs,.glsl", IGFD::FileDialogConfig{".", "", "", 1, nullptr, ImGuiFileDialogFlags_None, {}, 250.0f, {}});
                    else
                        g_consoleLog = openError.empty() ? decision.error : openError;
                }
            }
            if (ImGui::MenuItem("Save Shader As...", nullptr, false, canSave)) {
                std::string openError;
                if (g_editorSession.OpenSaveAs(g_sceneEpoch.current, openError))
                    ImGuiFileDialog::Instance()->OpenDialog("SaveShaderAsDlgKey", "Save Shader As...", ".frag,.fs,.glsl", IGFD::FileDialogConfig{".", "", "", 1, nullptr, ImGuiFileDialogFlags_None, {}, 250.0f, {}});
                else
                    g_consoleLog = openError;
            }

            ImGui::Separator();
            if (ImGui::MenuItem("Save Scene...")) {
                ImGuiFileDialog::Instance()->OpenDialog("SaveSceneDlgKey", "Save Scene File", ".json");
            }
            if (ImGui::MenuItem("Load Scene...")) {
                ImGuiFileDialog::Instance()->OpenDialog("LoadSceneDlgKey", "Load Scene File", ".json");
            }
            ImGui::Separator();
            if (ImGui::BeginMenu("Themes")) {
                const auto& availableThemes = g_themes.getThemes();
                // TODO: Get current theme to show a checkmark next to it.
                for (const auto& pair : availableThemes) {
                    if (ImGui::MenuItem(pair.first.c_str())) {
                        g_themes.applyTheme(pair.first);
                    }
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            bool helpOpen = g_performLayout.HelpVisible();
            if (ImGui::MenuItem("Help", "F6", &helpOpen))
                g_performLayout.SetHelpVisible(helpOpen);
            bool keyMapOpen = g_performLayout.KeyMapVisible();
            if (ImGui::MenuItem("Keyboard Map", "F7", &keyMapOpen))
                g_performLayout.SetKeyMapVisible(keyMapOpen);
            ImGui::Separator();
            if (ImGui::MenuItem("Exit")) { glfwSetWindowShouldClose(glfwGetCurrentContext(), true); }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            bool performOpen = g_performLayout.PerformVisible();
            if (ImGui::MenuItem("Perform", nullptr, &performOpen))
                g_performLayout.SetPerformVisible(performOpen);
            bool playlistShowing = g_performLayout.PerformVisible() && g_sidebarOnPlaylistTab;
            if (ImGui::MenuItem("Playlist", "F8", &playlistShowing))
                TogglePlaylistSidebar();
            bool graphOpen = g_performLayout.GraphVisible();
            if (ImGui::MenuItem("Graph", "F2", &graphOpen))
                g_performLayout.SetGraphVisible(graphOpen);
            ImGui::Separator();
            bool outputOpen = g_output.settings.open;
            if (ImGui::MenuItem("Output Window", "F9", &outputOpen))
                SetOutputOpen(outputOpen);
            if (ImGui::BeginMenu("Output Display")) {
                RefreshOutputMonitors();
                NoteMissingOutputMonitor();
                bool marked = false;
                for (int index = 0; index < static_cast<int>(g_output.monitors.size()); ++index) {
                    const MonitorInfo& info = g_output.monitors[index];
                    const bool selected = !marked
                        && !g_output.settings.windowed
                        && !g_output.settings.displayName.empty()
                        && info.name == g_output.settings.displayName;
                    if (selected)
                        marked = true;
                    std::string label = MonitorLabel(info.name.empty() ? nullptr : info.name.c_str(),
                                                     info.width, info.height, index + 1);
                    // ImGui uses the label as the id. Two displays can share a name.
                    label += "##output-monitor-";
                    label += std::to_string(index);
                    if (ImGui::MenuItem(label.c_str(), nullptr, selected))
                        SelectOutputMonitor(index);
                }
                if (ImGui::MenuItem("Windowed", nullptr, g_output.settings.windowed))
                    SelectOutputWindowed();
                ImGui::EndMenu();
            }
            ImGui::Separator();
            ImGui::MenuItem("Shader Editor", nullptr, &g_showShaderEditorWindow);
            ImGui::MenuItem("Console", nullptr, &g_showConsoleWindow);
            ImGui::MenuItem("Timeline", nullptr, &g_showTimelineWindow);
            ImGui::MenuItem("Shadertoy", nullptr, &g_showShadertoyWindow);
            ImGui::MenuItem("MIDI", nullptr, &g_showMidiWindow);
            ImGui::Separator();
            ImGui::MenuItem("FPS Meter", "F4", &g_showFpsMeter);
            const bool cameraControlsBefore = g_cameraControlsEnabled;
            ImGui::MenuItem("Camera Controls", nullptr, &g_cameraControlsEnabled);
            if (cameraControlsBefore != g_cameraControlsEnabled)
                EndCameraGestures(GestureEvent::Disable);
            ImGui::Separator();
            ImGui::MenuItem("Toggle All GUI", "Spacebar", &g_showGui);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Recording")) {
            if (RecordingFilenameInput("Filename", g_recordingName.editBuffer()))
                noteNextTakeSettings();
            ImGui::SameLine();
            if (ImGui::Button("Browse")) {
                IGFD::FileDialogConfig config;
                config.path = ".";
                ImGuiFileDialog::Instance()->OpenDialog("SaveRecordingDlgKey", "Choose Output File", ".mp4,.mov", config);
            }

            ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
            if (ImGuiFileDialog::Instance()->Display("SaveRecordingDlgKey")) {
                if (ImGuiFileDialog::Instance()->IsOk()) {
                    const std::string filePath = ImGuiFileDialog::Instance()->GetFilePathName();
                    g_recordingName.setText(filePath);
                    noteNextTakeSettings();
                }
                ImGuiFileDialog::Instance()->Close();
            }

            if (ImGui::BeginCombo("Format", g_recordingFormats[g_recordingFormat])) {
                for (int i = 0; i < IM_ARRAYSIZE(g_recordingFormats); i++) {
                    const bool is_selected = (g_recordingFormat == i);
                    if (ImGui::Selectable(g_recordingFormats[i], is_selected)) {
                        const int previous = g_recordingFormat;
                        g_recordingFormat = i;
                        const RecordingTarget::ExtensionResult rewritten = RecordingTarget::WithExtension(
                            g_recordingName.text(), g_recordingFormats[i]);
                        if (!rewritten.ok) {
                            g_recordingFormat = previous;
                            g_recordingError = rewritten.message;
                            g_consoleLog += "Recording: " + g_recordingError + "\n";
                        } else {
                            g_recordingName.setText(rewritten.text);
                            noteNextTakeSettings();
                        }
                    }
                    if (is_selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }

            bool recordAudio = g_recordAudio;
            if (ImGui::Checkbox("Record Audio", &recordAudio) && recordAudio != g_recordAudio) {
                if (!refuseRecordingChange(RecordingSession::ChangeKind::RecordAudio))
                    g_recordAudio = recordAudio;
            }
            bool offlineRendering = g_offlineRendering;
            if (ImGui::Checkbox("Offline Rendering (Smooth Video)", &offlineRendering) && offlineRendering != g_offlineRendering) {
                if (!refuseRecordingChange(RecordingSession::ChangeKind::OfflineMode))
                    g_offlineRendering = offlineRendering;
            }
            ImGui::SameLine(); HelpMarker("Decouples rendering from real-time. Ensures smooth 60 FPS video even if the app runs slowly. Offline rendering cannot record the microphone: use an audio file, or turn Record Audio off. The source, file, device, and these two options stay fixed until Stop.");

            const char* quality_items[] = { "Low", "Medium", "High", "Ultra" };
            if (ImGui::Combo("Video Quality", &g_videoQuality, quality_items, IM_ARRAYSIZE(quality_items)))
                noteNextTakeSettings();

            const char* bitrate_items[] = { "128 kbps", "192 kbps", "320 kbps", "Lossless (ALAC)" };
            if (ImGui::Combo("Audio Bitrate", &g_audioBitrate, bitrate_items, IM_ARRAYSIZE(bitrate_items)))
                noteNextTakeSettings();

            if (g_videoRecorder.is_recording()) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.2f, 0.2f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.9f, 0.3f, 0.3f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.7f, 0.2f, 0.2f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                if (ImGui::Button("Stop Recording"))
                    g_recordingStopRequested = true;
                ImGui::PopStyleColor(4);
                ImGui::SameLine();

                auto duration = std::chrono::steady_clock::now() - g_recordingStartTime;
                auto hours = std::chrono::duration_cast<std::chrono::hours>(duration);
                duration -= hours;
                auto minutes = std::chrono::duration_cast<std::chrono::minutes>(duration);
                duration -= minutes;
                auto seconds = std::chrono::duration_cast<std::chrono::seconds>(duration);
                ImGui::Text("Status: Recording... %02d:%02d:%02d", (int)hours.count(), (int)minutes.count(), (int)seconds.count());
                if (g_recordingSession.active() && !g_recordingSession.frozen().outputPath.empty())
                    ImGui::TextWrapped("%s", g_recordingSession.frozen().outputPath.c_str());
                if (!g_recordingError.empty())
                    ImGui::TextWrapped("%s", g_recordingError.c_str());

            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.7f, 0.2f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.3f, 0.8f, 0.3f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.2f, 0.6f, 0.2f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 1.0f));
                if (ImGui::Button("Start Recording"))
                    requestStartRecording();
                ImGui::PopStyleColor(4);
                ImGui::Text("Status: Idle");
                if (!g_recordingError.empty())
                    ImGui::TextWrapped("%s", g_recordingError.c_str());
            }

            ImGui::EndMenu();
        }
        // F3 still toggles this window.
        ImGui::MenuItem("Audio", nullptr, &g_showAudioWindow);
        bool showBind = ShowPerformSliderControls();
        if (ImGui::MenuItem("Bind", nullptr, &showBind))
            LogOutputSettings(SetShowPerformSliderControls(showBind));

        ImGui::EndMainMenuBar();
    }

    // Outside the menu so F1 can open it while the menu is closed.
    static bool g_overwritePopupOpened = false;
    if (g_recordingName.asking()) {
        if (!g_overwritePopupOpened) {
            ImGui::OpenPopup("Overwrite File?");
            g_overwritePopupOpened = true;
        }
    } else {
        g_overwritePopupOpened = false;
    }
    if (ImGui::BeginPopupModal("Overwrite File?", NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("File '%s' already exists.\nDo you want to overwrite it?", g_recordingName.approvedAbsolute().c_str());
        ImGui::Separator();
        if (ImGui::Button("Overwrite", ImVec2(120, 0))) {
            const RecordingTarget::ConfirmDecision decision = g_recordingName.confirm(recordingBaseDirectory());
            g_overwritePopupOpened = false;
            if (decision.kind == RecordingTarget::ConfirmKind::Replace)
                beginRecording(decision.absolute, true);
            else {
                g_recordingError = decision.message;
                g_consoleLog += "Recording: " + g_recordingError + "\n";
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120, 0))) {
            g_recordingName.cancel();
            g_overwritePopupOpened = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // --- Handle File Dialogs for Shader Load/Save ---
    ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
    if (ImGuiFileDialog::Instance()->Display("LoadShaderDlgKey")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            rememberShaderLoadDirectory(filePathName);
            const std::string justFileName = std::filesystem::path(filePathName).filename().string();
            // File > Load Shader adds the node and switches to it straight away (Nic, 2026-11-30),
            // using the normal transition. Graph selection is cleared so it cannot pull the old node back.
            if (ShaderEffect* added = AddShaderNodeFromFile(filePathName)) {
                ImNodes::ClearNodeSelection();
                SwitchPresentedEffect(added, true, false);
                g_performLayout.AssignActiveNode(added->id);
                g_consoleLog = "Loaded shader '" + justFileName + "' and switched to it.";
            }
        } else {
            rememberShaderLoadDirectory(ImGuiFileDialog::Instance()->GetCurrentPath());
        }
        ImGuiFileDialog::Instance()->Close();
    }

    if (ImGuiFileDialog::Instance()->Display("PlaylistAddShaderDlgKey")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            rememberShaderLoadDirectory(filePathName);
            if (ShaderEffect* added = AddShaderNodeFromFile(filePathName)) {
                g_playlist.Append(added->id);
                g_consoleLog = "Added '" + added->name + "' to the playlist.";
            }
        } else {
            rememberShaderLoadDirectory(ImGuiFileDialog::Instance()->GetCurrentPath());
        }
        ImGuiFileDialog::Instance()->Close();
    }

    ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
    if (ImGuiFileDialog::Instance()->Display("SaveShaderAsDlgKey")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            const int ownerId = g_editorSession.RequestNodeId();
            const bool ownerAlive = dynamic_cast<ShaderEffect*>(FindEffectById(ownerId)) != nullptr;
            const EditorSession::Result result = g_editorSession.CompleteSaveAs(g_sceneEpoch.current, ownerAlive, filePathName);
            if (result.action == EditorSession::Result::Action::SaveAs) {
                if (auto* se = dynamic_cast<ShaderEffect*>(FindEffectById(result.nodeId))) {
                    if (SaveEditorContentToFile(filePathName, g_editor, se, g_consoleLog))
                        g_editorSession.NoteSaved(filePathName, g_editor.GetText());
                } else {
                    g_consoleLog = "Save As was cancelled because that shader is no longer in the scene.";
                }
            } else {
                g_consoleLog = result.explanation;
            }
        } else {
            g_editorSession.CancelActive("Save As was cancelled.");
        }
        ImGuiFileDialog::Instance()->Close();
    }

    ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
    if (ImGuiFileDialog::Instance()->Display("SaveSceneDlgKey")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            SaveScene(filePathName);
        }
        ImGuiFileDialog::Instance()->Close();
    }

    ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
    if (ImGuiFileDialog::Instance()->Display("LoadSceneDlgKey")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            LoadScene(filePathName);
        }
        ImGuiFileDialog::Instance()->Close();
    }

    // Handle dialog for loading texture into a shader iChannel
    if (ImGuiFileDialog::Instance()->Display("LoadTextureForIChannelDlgKey")) {
        const int ownerId = g_editorSession.RequestNodeId();
        auto* owner = dynamic_cast<ShaderEffect*>(FindEffectById(ownerId));
        if (ImGuiFileDialog::Instance()->IsOk()) {
            std::string filePath = ImGuiFileDialog::Instance()->GetFilePathName();
            const EditorSession::Result result = g_editorSession.CompleteTexture(g_sceneEpoch.current, owner != nullptr, filePath);
            if (result.action == EditorSession::Result::Action::AttachTexture) {
                auto* se = dynamic_cast<ShaderEffect*>(FindEffectById(result.nodeId));
                if (se != nullptr && result.pin >= 0 && result.pin < se->GetInputPinCount()) {
                    auto newImageEffect = RaymarchVibe::NodeTemplates::CreateImageLoaderEffect(filePath);
                    if (newImageEffect && newImageEffect->GetOutputTexture() != 0) {
                        const int imageId = newImageEffect->id;
                        ImVec2 pos = ImNodes::GetNodeScreenSpacePos(se->id);
                        CreateAndPlaceNode(std::move(newImageEffect), pos + ImVec2(0, 150));
                        if (Effect* rawImageEffect = FindEffectById(imageId)) {
                            std::string linkError;
                            if (!TrySetInput(g_scene, *se, result.pin, rawImageEffect, linkError))
                                g_consoleLog = linkError;
                        }
                    } else {
                        g_consoleLog = "Could not load texture: " + filePath;
                    }
                }
            } else {
                g_consoleLog = result.explanation;
            }
        } else {
            g_editorSession.CancelActive("Texture load was cancelled.");
        }
        if (owner != nullptr)
            owner->ClearChannelPendingTextureLoad();
        ImGuiFileDialog::Instance()->Close();
    }
}

void RenderShaderEditorWindow() {
    static char filePathBuffer_SaveAs[512] = ""; 
    static int lineToGo = 1;

    ImGui::SetNextWindowSize(ImVec2(600, 800), ImGuiCond_FirstUseEver);
    ImGui::Begin("Shader Editor");

    if (auto* se = dynamic_cast<ShaderEffect*>(g_selectedEffect)) {
        // Toolbar for Apply, Find, Go To Line
        if (ImGui::Button("Apply")) {
            se->ApplyShaderCode(g_editor.GetText());
            const std::string& log = se->GetCompileErrorLog();
            if (!log.empty() && log.find("Successfully") == std::string::npos && log.find("applied successfully") == std::string::npos) {
                g_consoleLog = "Apply failed:\n" + log;
                g_editor.SetErrorMarkers(ParseGlslErrorLog(log));
            } else {
                g_consoleLog = "Shader applied successfully!";
                ClearErrorMarkers();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Refresh (F5)") || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_F5, false))) {
            const std::string& currentPath = se->GetSourceFilePath();
            if (!currentPath.empty() && currentPath != "dynamic_source" && currentPath.rfind("shadertoy://", 0) != 0) {
                LoadShaderFromFileToEditor(currentPath, se, g_editor, g_consoleLog);
            } else {
                g_consoleLog = "Cannot refresh a shader that was not loaded from a file.";
            }
        }
        ImGui::SameLine();

        ImGui::PushItemWidth(80);
        ImGui::InputInt("##GoToLine", &lineToGo, 0, 0); // No step buttons
        ImGui::PopItemWidth();
        ImGui::SameLine();
        if (ImGui::Button("Go")) {
            if (lineToGo > 0) {
                g_editor.SetCursorPosition(TextEditor::Coordinates(lineToGo - 1, 0));
            }
        }
        ImGui::SameLine();
        ImGui::Text("Mouse: (%.1f, %.1f)", g_mouseState[0], g_mouseState[1]);

        ImGui::SameLine();
        ImGui::Dummy(ImVec2(20.0f, 0.0f));
        ImGui::SameLine();

        bool isShadertoy = se->IsShadertoyMode();
        if (ImGui::Checkbox("Shadertoy Mode", &isShadertoy)) {
            se->SetShadertoyMode(isShadertoy);
            se->ApplyShaderCode(g_editor.GetText());
            const std::string& log = se->GetCompileErrorLog();
            if (!log.empty() && log.find("Successfully") == std::string::npos && log.find("applied successfully") == std::string::npos) {
                g_editor.SetErrorMarkers(ParseGlslErrorLog(log));
                g_consoleLog = log;
            } else {
                ClearErrorMarkers();
                g_consoleLog = "Toggled Shadertoy mode and re-applied shader.";
            }
        }

        ImGui::Separator();
        g_editor.Render("TextEditor");

    } else {
        ImGui::TextWrapped("No shader selected. The active shader's sliders are in the Perform panel. Open the Graph (F2) and click a node to switch.");
    }

    if (ImGuiFileDialog::Instance()->Display("SaveShaderAsDlgKey_Editor")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            std::string shaderCode = g_editor.GetText();
            std::ofstream outFile(filePathName);
            if (outFile.is_open()) {
                outFile << shaderCode;
                outFile.close();
                if (outFile.good()) {
                    g_consoleLog = "Shader saved to: " + filePathName;
                    if (auto* se = dynamic_cast<ShaderEffect*>(g_selectedEffect)) {
                        se->SetSourceFilePath(filePathName);
                        strncpy(filePathBuffer_SaveAs, filePathName.c_str(), sizeof(filePathBuffer_SaveAs) - 1);
                    }
                } else { g_consoleLog = "Error: Failed to write shader to file: " + filePathName; }
            } else { g_consoleLog = "Error: Could not open file for saving: " + filePathName; }
        }
        ImGuiFileDialog::Instance()->Close();
    }

    ImGui::End();
}

// void RenderEffectPropertiesWindow() { // Function removed as properties are now in Node Editor
//     ImGui::Begin("Effect Properties");
//     if (g_selectedEffect) {
//         if (ImGui::Button("Reset Parameters")) {
//             g_selectedEffect->ResetParameters();
//             if (auto* se = dynamic_cast<ShaderEffect*>(g_selectedEffect)) {
//                 g_editor.SetText(se->GetShaderSource());
//                 ClearErrorMarkers();
//             }
//             g_consoleLog = "Parameters reset successfully.";
//         }
//         ImGui::Separator();
//         g_selectedEffect->RenderUI();
//     } else {
//         ImGui::Text("No effect selected.");
//     }
//     ImGui::End();
// }

static void SeedSceneTracks() {
    for (size_t i = 0; i < g_scene.size(); ++i) {
        if (g_scene[i])
            g_scene[i]->track = SeededTrack(g_scene[i]->track, i);
    }
}

static void ReleaseShaderMouse() {
    g_mouseState[2] = -std::fabs(g_mouseState[2]);
    g_mouseState[3] = -std::fabs(g_mouseState[3]);
}

static void EndCameraGestures(GestureEvent event) {
    const bool shaderBefore = g_cameraGestures.ShaderMouse();
    GestureInput input;
    input.event = event;
    g_cameraGestures.Apply(input);
    if (shaderBefore)
        ReleaseShaderMouse();
}

static std::string EditorTextForShader(const ShaderEffect& shader) {
    if (!shader.LastApplyCommitted() && !shader.UnappliedDraft().empty())
        return shader.UnappliedDraft();
    return shader.GetShaderSource();
}

// Make `target` the shown shader: optional blend from the current one, then bind the editor to it.
// Used by a Graph node click and by File > Load Shader.
static void SwitchPresentedEffect(Effect* target, bool withTransition, bool forceCut) {
    if (!target)
        return;
    bool playedTransition = false;
    if (withTransition) {
        bool outputBefore = false;
        PresentedEffect(&outputBefore);
        Effect* outgoing = g_transitions.IsActive() ? g_transitions.Target() : g_lastShownEffect;
        g_selectedEffect = target;
        bool outputAfter = false;
        PresentedEffect(&outputAfter);
        if (!outputBefore && !outputAfter) {
            g_transitions.OnPresentedChanged(outgoing, target, forceCut);
            playedTransition = true;
        }
    } else {
        g_selectedEffect = target;
    }
    // A playlist one-shot must not leak onto a later click when this switch
    // did not start a blend (output node, or withTransition false).
    if (!playedTransition)
        g_transitions.ClearNextOverride();
    if (auto* se = dynamic_cast<ShaderEffect*>(g_selectedEffect)) {
        const std::string shown = EditorTextForShader(*se);
        g_editor.SetText(shown);
        g_editorSession.BindShader(se->id, se->GetSourceFilePath(), shown);
        ClearErrorMarkers();
        const std::string& compileLog = se->GetCompileErrorLog();
        if (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos) {
            g_editor.SetErrorMarkers(ParseGlslErrorLog(compileLog));
        }
    }
}

static int PlaylistLiveIndex() {
    Effect* shown = PresentedEffect(nullptr);
    if (shown == nullptr)
        return -1;
    return g_playlist.IndexOf(shown->id);
}

static TransitionSettings PlaylistWrapSettings() {
    if (g_playlist.wrapTransition.has_value())
        return *g_playlist.wrapTransition;
    return g_playlist.defaultTransition;
}

// fromClick uses the pill above that row. A step uses the gap being crossed,
// and a looping step off either end uses the wrap pill (two entries share indices).
static void PlaylistGoTo(int targetIndex, bool fromClick, int direction) {
    if (targetIndex < 0 || targetIndex >= g_playlist.Size())
        return;
    Effect* target = FindEffectById(g_playlist.entries[static_cast<size_t>(targetIndex)].effectId);
    if (target == nullptr)
        return;
    const int live = PlaylistLiveIndex();
    TransitionSettings settings = g_playlist.defaultTransition;
    if (fromClick) {
        if (targetIndex > 0)
            settings = g_playlist.TransitionFor(targetIndex - 1, targetIndex);
        else
            settings = g_playlist.TransitionFor(-1, 0);
    } else if (PlaylistModel::StepIsWrap(live, targetIndex, g_playlist.Size(), g_playlist.loop, direction)) {
        settings = PlaylistWrapSettings();
    } else {
        settings = g_playlist.TransitionFor(live, targetIndex);
    }
    if (target == g_selectedEffect)
        return;
    g_transitions.SetNextOverride(settings);
    ImNodes::ClearNodeSelection();
    SwitchPresentedEffect(target, true, false);
    g_performLayout.AssignActiveNode(target->id);
}

static void PlaylistStep(int direction) {
    if (g_playlist.Empty() || direction == 0)
        return;
    const int live = PlaylistLiveIndex();
    const int target = direction > 0
        ? PlaylistModel::NextIndex(live, g_playlist.Size(), g_playlist.loop)
        : PlaylistModel::PrevIndex(live, g_playlist.Size(), g_playlist.loop);
    if (target < 0)
        return;
    PlaylistGoTo(target, false, direction);
}

// Playlist auto-advance. Running time is counted while an entry is shown, and a new
// entry (a step, a click, a manual Next) starts the count again. Not saved: a scene
// starts stopped. Transitions are not waited for, the chosen seconds include them.
static bool g_playlistAutoplay = false;
static int g_playlistAutoplayLive = -1;
static double g_playlistAutoplaySince = 0.0;

static void SetPlaylistAutoplay(bool on) {
    if (on && g_playlist.Empty()) {
        g_performKeyStatus = "Playlist is empty";
        return;
    }
    g_playlistAutoplay = on;
    g_playlistAutoplayLive = PlaylistLiveIndex();
    g_playlistAutoplaySince = glfwGetTime();
    g_performKeyStatus = on ? "Playlist: playing" : "Playlist: paused";
}

static void UpdatePlaylistAutoplay() {
    if (!g_playlistAutoplay)
        return;
    if (g_playlist.Empty()) {
        g_playlistAutoplay = false;
        return;
    }
    const double now = glfwGetTime();
    const int live = PlaylistLiveIndex();
    if (live != g_playlistAutoplayLive) {
        g_playlistAutoplayLive = live;
        g_playlistAutoplaySince = now;
        return;
    }
    if (now - g_playlistAutoplaySince < static_cast<double>(g_playlist.autoplaySeconds))
        return;
    const int target = PlaylistModel::NextIndex(live, g_playlist.Size(), g_playlist.loop);
    if (target < 0) {
        g_playlistAutoplay = false;
        g_performKeyStatus = "Playlist: reached the end";
        return;
    }
    PlaylistStep(1);
    g_playlistAutoplayLive = PlaylistLiveIndex();
    g_playlistAutoplaySince = glfwGetTime();
}

static void PrunePlaylist() {
    std::unordered_set<int> validIds;
    for (const auto& effect : g_scene) {
        if (effect)
            validIds.insert(effect->id);
    }
    g_playlist.Prune(validIds);
}

void RenderTimelineWindow() {
    ImGui::Begin("Timeline", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImGui::Checkbox("Enable Timeline Master Control (Sets iTime)", &g_timelineState.isEnabled);
    ImGui::SameLine(); HelpMarker("With this on, shader time follows the playhead. Play advances each shader at that shader's u_speed, Pause freezes it, scrubbing moves it by the playhead distance times u_speed, and Reset sets it to 0. The playhead only moves while Timeline UI Playback Control is on. With this off, each shader runs on its own clock.");

    ImGui::Checkbox("Enable Timeline UI Playback Control", &g_timelineControlActive);
    ImGui::SameLine(); HelpMarker("When this is on, Pause, Play, and Reset control the playhead. The playhead only moves while this is on. Shader time follows that playhead only when Timeline Master Control is also on. With the master off, shaders run on their own clock.");

    // Disable timeline playback UI controls if g_timelineControlActive is false
    if (!g_timelineControlActive) {
        ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.5f);
    }

    if (ImGui::Button(g_timeline_paused ? "Play" : "Pause")) {
        if (g_timelineControlActive) g_timeline_paused = !g_timeline_paused;
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset")) {
        if (g_timelineControlActive) {
            g_timelineState.currentTime_seconds = 0.0f;
            // Master off only moves the playhead. The free-running clock stays.
            if (g_timelineState.isEnabled)
                g_shaderClockResetPending = true;
        }
    }

    if (!g_timelineControlActive) {
        ImGui::PopItemFlag();
        ImGui::PopStyleVar();
    }

    ImGui::SameLine();
    ImGui::Text("Time: %.2f", g_timelineState.currentTime_seconds); // Use TimelineState

    // Add controls for zoom and scroll (basic for now)
    ImGui::SameLine(); ImGui::Spacing(); ImGui::SameLine();
    ImGui::PushItemWidth(100);
    ImGui::DragFloat("Zoom", &g_timelineState.zoomLevel, 0.1f, 0.1f, 10.0f);
    ImGui::SameLine();
    ImGui::DragFloat("Scroll", &g_timelineState.horizontalScroll_seconds, 0.5f, 0.0f, g_timelineState.totalDuration_seconds);
    ImGui::PopItemWidth();

    ImGui::Separator();
    SeedSceneTracks();
    std::vector<ImGui::TimelineItem> timelineItems;

    for (size_t i = 0; i < g_scene.size(); ++i) {
        if (!g_scene[i]) {
            continue;
        }
        timelineItems.push_back({
            g_scene[i]->id,
            g_scene[i]->name,
            &g_scene[i]->startTime,
            &g_scene[i]->endTime,
            &g_scene[i]->track
        });
    }

    bool timeline_event = ImGui::SimpleTimeline("Scene", timelineItems, &g_timelineState.currentTime_seconds, &g_selectedTimelineKey,
                               &g_timelineDrag, g_sceneEpoch.current, kTimelineTrackCount,
                               0.0f, // sequence_total_start_time_seconds
                               g_timelineState.totalDuration_seconds, // sequence_total_end_time_seconds
                               g_timelineState.horizontalScroll_seconds, // Pass scroll
                               g_timelineState.zoomLevel                 // Pass zoom
                               );

    if (timeline_event) {
        if (Effect* selected = FindEffectById(g_selectedTimelineKey)) {
            g_selectedEffect = selected;
            g_performLayout.AssignActiveNode(selected->id);
            if (auto* se = dynamic_cast<ShaderEffect*>(g_selectedEffect)) {
                g_editor.SetText(EditorTextForShader(*se));
                const std::string& compileLog = se->GetCompileErrorLog();
                if (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos)
                    g_editor.SetErrorMarkers(ParseGlslErrorLog(compileLog));
                else
                    ClearErrorMarkers();
            }
        }
    }

    ImGui::End();
}

void RenderGraphWindow() {
    ImGui::SetNextWindowSize(ImVec2(800, 600), ImGuiCond_FirstUseEver);
    bool open = true;
    if (!ImGui::Begin("Graph", &open)) {
        ImGui::End();
        if (!open)
            g_performLayout.CloseGraph();
        return;
    }

    // The Transition section sits under the canvas. Its height is measured after
    // it draws, so the first frame reserves a single header row.
    static float transitionBlockHeight = 0.0f;
    if (transitionBlockHeight < 1.0f)
        transitionBlockHeight = ImGui::GetFrameHeightWithSpacing();
    const float canvasHeight = ImMax(80.0f, ImGui::GetContentRegionAvail().y - transitionBlockHeight);

    ImGui::BeginChild("NodeEditorCanvas", ImVec2(0.0f, canvasHeight), false, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImNodes::BeginNodeEditor();
    DeferredClone pendingDuplicate;
    ImVec2 pendingDuplicatePos(0.0f, 0.0f);
    bool duplicateRequested = false;
    for (const auto& effect_ptr : g_scene) {
        if (!effect_ptr) continue;
        ImNodes::BeginNode(effect_ptr->id);
        ImNodes::BeginNodeTitleBar();
        ImGui::TextUnformatted(effect_ptr->name.c_str());
        ImNodes::EndNodeTitleBar();

        if (ImGui::BeginPopupContextItem("Node Context Menu"))
        {
            if (ImGui::MenuItem("Duplicate"))
            {
                if (effect_ptr) {
                    // Clone now, insert after this walk. push_back inside the range-for frees the iterator.
                    pendingDuplicatePos = ImNodes::GetNodeScreenSpacePos(effect_ptr->id);
                    CaptureClone(pendingDuplicate, *effect_ptr);
                    duplicateRequested = true;
                }
            }
            if (ImGui::MenuItem("Unlink"))
            {
                ApplyUnlink(UnlinkKind::WholeNode, g_scene, effect_ptr->id, 0);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Delete"))
            {
                MarkNodeForDeletion(effect_ptr->id);
            }
            ImGui::EndPopup();
        }

        // Delayed positioning for newly added nodes
        if (g_nodes_requiring_initial_position.count(effect_ptr->id)) {
            ImVec2 initial_pos = g_new_node_initial_positions[effect_ptr->id];
            ImNodes::SetNodeScreenSpacePos(effect_ptr->id, initial_pos);

            g_nodes_requiring_initial_position.erase(effect_ptr->id);
            g_new_node_initial_positions.erase(effect_ptr->id);
        }

        if (effect_ptr->GetOutputPinCount() > 0) {
            ImNodes::BeginOutputAttribute(effect_ptr->id * 10); ImGui::Text("out"); ImNodes::EndOutputAttribute();
        }
        for (int i = 0; i < effect_ptr->GetInputPinCount(); ++i) {
            ImNodes::BeginInputAttribute(effect_ptr->id * 10 + 1 + i); ImGui::Text("in %d", i); ImNodes::EndInputAttribute();
        }
        ImNodes::EndNode();
    }
    if (duplicateRequested) {
        Effect* rawPtr = CommitClone(g_scene, pendingDuplicate);
        if (rawPtr) {
            try {
                rawPtr->Load();
                if (auto* duplicatedShader = dynamic_cast<ShaderEffect*>(rawPtr)) {
                    if (!duplicatedShader->LoadNotice().empty())
                        g_consoleLog += duplicatedShader->LoadNotice() + "\n";
                }
                g_nodes_requiring_initial_position.insert(rawPtr->id);
                g_new_node_initial_positions[rawPtr->id] = pendingDuplicatePos + ImVec2(50.0f, 50.0f);
            } catch (const std::exception& e) {
                g_consoleLog += "ERROR: Failed to load duplicated node '" + rawPtr->name + "': " + std::string(e.what()) + "\n";
                const int failedId = rawPtr->id;
                g_scene.erase(std::remove_if(g_scene.begin(), g_scene.end(), [failedId](const std::unique_ptr<Effect>& effect) {
                    return effect && effect->id == failedId;
                }), g_scene.end());
            }
        }
    }
    int link_id_counter = 1;
    for (const auto& effect_ptr : g_scene) {
        if (!effect_ptr) continue;

        // Handle ShaderEffect inputs
        if (auto* se = dynamic_cast<ShaderEffect*>(effect_ptr.get())) {
            const auto& inputs = se->GetInputs();
            for (size_t i = 0; i < inputs.size(); ++i) {
                if (inputs[i]) {
                    ImNodes::Link(link_id_counter++, inputs[i]->id * 10, se->id * 10 + 1 + i);
                }
            }
        }
        // Handle OutputNode input
        else if (auto* on = dynamic_cast<OutputNode*>(effect_ptr.get())) {
            if (on->GetInputEffect()) {
                ImNodes::Link(link_id_counter++, on->GetInputEffect()->id * 10, on->id * 10 + 1);
            }
        }
    }

    static ImVec2 popup_pos;
    // Context menu for adding new nodes, triggered by right-click on the editor canvas
    // Ensuring this is called within BeginNodeEditor / EndNodeEditor
    if (ImNodes::IsEditorHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        popup_pos = ImGui::GetMousePos();
        ImGui::OpenPopup("AddNodeContextMenu");
    }

    if (ImGui::BeginPopup("AddNodeContextMenu")) {
        if (ImGui::BeginMenu("Add Effect")) {
            if (ImGui::BeginMenu("Generators")) {
                if (ImGui::MenuItem("Noise Generator")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateNoiseEffect(), popup_pos);
                if (ImGui::MenuItem("Organic Audio Viz")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateOrganicAudioVizEffect(), popup_pos);
                if (ImGui::MenuItem("Organic Fractal Tree")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateOrganicFractalTreeEffect(), popup_pos);
                if (ImGui::MenuItem("Bezier Fractal Visualizer")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateBezierFractalVisualizerEffect(), popup_pos);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Filters")) {
                if (ImGui::MenuItem("Master Color")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateMasterColorEffect(), popup_pos);
                if (ImGui::MenuItem("Color Correction")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateColorCorrectionEffect(), popup_pos);
                if (ImGui::MenuItem("Sharpen")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateSharpenEffect(), popup_pos);
                if (ImGui::MenuItem("Grain")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateGrainEffect(), popup_pos);
                if (ImGui::MenuItem("Chromatic Aberration")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateChromaticAberrationEffect(), popup_pos);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Post-Processing")) {
                if (ImGui::MenuItem("Bloom")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateBloomEffect(), popup_pos);
                if (ImGui::MenuItem("Dither")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateDitherEffect(), popup_pos);
                if (ImGui::MenuItem("Kaleidoscope")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateKaleidoscopeEffect(), popup_pos);
                if (ImGui::MenuItem("Movement")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateMovementEffect(), popup_pos);
                if (ImGui::MenuItem("Posterize")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreatePosterizeEffect(), popup_pos);
                if (ImGui::MenuItem("Tone Mapping")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateToneMappingEffect(), popup_pos);
                if (ImGui::MenuItem("Vignette")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateVignetteEffect(), popup_pos);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Image")) {
                if (ImGui::MenuItem("Image Loader")) CreateAndPlaceNode(RaymarchVibe::NodeTemplates::CreateImageLoaderEffect(), popup_pos);
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Output")) {
            if (ImGui::MenuItem("Scene Output")) CreateAndPlaceNode(std::make_unique<OutputNode>(), popup_pos);
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Arrange Nodes Here")) {
            const float GRID_SPACING_X = 250.0f;
            const float GRID_SPACING_Y = 200.0f;
            const int GRID_COLUMNS = 4;
            
            int index = 0;
            for (const auto& effect_ptr : g_scene) {
                if (!effect_ptr) continue;
                
                float x = popup_pos.x + (index % GRID_COLUMNS) * GRID_SPACING_X;
                float y = popup_pos.y + (index / GRID_COLUMNS) * GRID_SPACING_Y;
                
                ImNodes::SetNodeScreenSpacePos(effect_ptr->id, ImVec2(x, y));
                index++;
            }
        }
        ImGui::EndPopup();
    }

    ImNodes::EndNodeEditor();

    // Delete removes the canvas selection only. A text field, or any other focused panel, keeps the key.
    const bool canvasOwnsKeyboard = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) ||
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (ImGui::IsKeyReleased(ImGuiKey_Delete) &&
        ShortcutAllowed(ShortcutKey::Delete, ImGui::GetIO().WantTextInput, canvasOwnsKeyboard))
    {
        const int num_selected_nodes = ImNodes::NumSelectedNodes();
        if (num_selected_nodes > 0)
        {
            std::vector<int> selected_node_ids(num_selected_nodes);
            ImNodes::GetSelectedNodes(selected_node_ids.data());
            for (const int node_id : selected_node_ids)
            {
                MarkNodeForDeletion(node_id);
            }
        }
    }

    // Handle link creation (should remain associated with the canvas where interaction happens)
    int start_attr, end_attr;
    if (ImNodes::IsLinkCreated(&start_attr, &end_attr)) {
        // ... (link creation logic remains the same) ...
        int start_node_id = start_attr / 10;
        int end_node_id = end_attr / 10;
        Effect* start_effect = FindEffectById(start_node_id);
        Effect* end_effect = FindEffectById(end_node_id);
        bool start_is_output = (start_attr % 10 == 0);
        bool end_is_input = (end_attr % 10 != 0);

        if (start_effect && end_effect && start_node_id != end_node_id) {
            std::string linkError;
            bool linked = false;
            if (start_is_output && end_is_input) {
                int input_pin_index = (end_attr % 10) - 1;
                linked = TrySetInput(g_scene, *end_effect, input_pin_index, start_effect, linkError);
            } else if (!start_is_output && !end_is_input) {
                int input_pin_index = (start_attr % 10) - 1;
                linked = TrySetInput(g_scene, *start_effect, input_pin_index, end_effect, linkError);
            }
            if (!linked && !linkError.empty())
                g_consoleLog = linkError;
        }
    }

    // Handle Ctrl+Click on node to break links
    // Check if the main node editor canvas (where nodes are) is hovered.
    // Using IsWindowHovered with RootAndChildWindows might be more robust if popups interfere.
    // However, GetHoveredNode should only return a valid ID if a node (not empty canvas) is truly under mouse.
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::GetIO().KeyCtrl && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        int hovered_node_id = -1;
        // ImNodes::GetHoveredNode() might be what we need, or iterate nodes and check ImGui::IsItemHovered()
        // For ImNodes, it's better to use its API if available for this specific check,
        // or if it refers to a different kind of hover state.
        // A simpler way for ImNodes:
        ImNodes::IsNodeHovered(&hovered_node_id); // This updates hovered_node_id if a node is hovered by mouse

        if (hovered_node_id != -1) {
            Effect* clicked_effect = FindEffectById(hovered_node_id);
            if (clicked_effect) {
                g_consoleLog += "Ctrl+Clicked on node ID: " + std::to_string(clicked_effect->id) + " Name: " + clicked_effect->GetEffectName() + ". Breaking links.\n";
                ApplyUnlink(UnlinkKind::WholeNode, g_scene, clicked_effect->id, 0);
            }
        }
    }

    ImGui::EndChild(); // End NodeEditorCanvas

    const int num_selected_nodes = ImNodes::NumSelectedNodes();
    std::vector<int> selected_node_ids;
    if (num_selected_nodes > 0) {
        selected_node_ids.resize(num_selected_nodes);
        ImNodes::GetSelectedNodes(selected_node_ids.data());
    }

    // A new single selection switches, and Shift still forces a cut.
    // No selection, or more than one, keeps the Perform panel's shader and does not cancel a blend.
    // Choose Shader File does not change this selection, so it does not start a blend.
    static int lastNodeEditorSelection = -1;
    Effect* transitionNode = nullptr;
    if (selected_node_ids.size() == 1) {
        const int node_id = selected_node_ids[0];
        Effect* current_effect = FindEffectById(node_id);
        if (current_effect) {
            transitionNode = current_effect;
            const bool nodePickChanged = node_id != lastNodeEditorSelection;
            lastNodeEditorSelection = node_id;
            if (g_selectedEffect != current_effect) {
                SwitchPresentedEffect(current_effect, nodePickChanged, ImGui::GetIO().KeyShift);
            }
            g_performLayout.ClickNode(current_effect->id);
        } else {
            // The graph still names a node the scene no longer has. That is a removal, not an empty canvas.
            g_selectedEffect = nullptr;
            g_transitions.Cancel();
            lastNodeEditorSelection = -1;
            g_performLayout.AssignActiveNode(kNoPerformNode);
        }
    } else {
        lastNodeEditorSelection = -1;
        GraphSelection selection;
        selection.kind = selected_node_ids.size() > 1 ? GraphSelectionKind::Multiple : GraphSelectionKind::None;
        g_performLayout.NoteGraphSelection(selection);
    }

    const float transitionTop = ImGui::GetCursorPosY();
    g_transitions.RenderSettingsUI(transitionNode);
    const float transitionUsed = ImGui::GetCursorPosY() - transitionTop;
    if (transitionUsed > 1.0f)
        transitionBlockHeight = transitionUsed;

    ImGui::End();
    if (!open)
        g_performLayout.CloseGraph();
}

namespace {

#ifdef RAYMARCHVIBE_HAS_MIDI
// Every LED that was lit goes dark, then the output port closes. Safe when nothing is open.
void ShutdownMidiLeds() {
    if (g_midiOutput.IsOpen()) {
        if (g_probeIndex >= 0)
            g_midiOutput.Send({MidiLedCandidateMessage(g_probeIndex, g_probeStrip, false)});
        g_midiOutput.Send(g_ledMirror.AllOff());
    }
    g_probeIndex = -1;
    g_midiOutput.Close();
    g_ledMirror.Forget();
    g_ledFlashUntil.clear();
    g_ledResendAgain.clear();
    g_ledLastActiveNode = -1;
}

void RefreshMidiPortList() {
    g_midiPortNames = g_midiInput.PortNames();
    g_midiPortsListed = true;
    if (g_midiDeviceName.empty())
        return;
    for (const std::string& name : g_midiPortNames) {
        if (name == g_midiDeviceName)
            return;
    }
    // Same device with a new ALSA number. The open port is unaffected, so just follow the name.
    for (const std::string& name : g_midiPortNames) {
        if (StripMidiPortAddress(name) == StripMidiPortAddress(g_midiDeviceName) && g_midiInput.IsOpen()) {
            g_midiDeviceName = name;
            return;
        }
    }
    const std::string closed = g_midiDeviceName;
    ShutdownMidiLeds();
    g_midiInput.Close();
    g_midiDeviceName.clear();
    g_performKeyStatus = "MIDI port closed: " + closed;
}

void OpenMidiDevice(const std::string& name) {
    ShutdownMidiLeds();
    if (name.empty()) {
        g_midiInput.Close();
        g_midiDeviceName.clear();
        g_performKeyStatus = "MIDI input: None";
        return;
    }
    if (!g_midiPortsListed)
        RefreshMidiPortList();
    if (!g_midiInput.Open(name)) {
        g_midiDeviceName.clear();
        g_performKeyStatus = g_midiInput.LastError();
        if (g_performKeyStatus.empty())
            g_performKeyStatus = "Could not open MIDI port " + name;
        return;
    }
    // The port that opened, which can carry a newer ALSA number than the saved name.
    g_midiDeviceName = g_midiInput.OpenName().empty() ? name : g_midiInput.OpenName();
    g_performKeyStatus = "MIDI input: " + g_midiDeviceName;
    // Same device, output side. A device with no output simply gets no LEDs. The first
    // update after this sends every LED's state.
    g_midiOutput.OpenMatching(g_midiDeviceName);
    g_ledMirror.Forget();
}
#endif

void DrainMidiInput() {
#ifdef RAYMARCHVIBE_HAS_MIDI
    std::string error;
    if (g_midiInput.TakeError(error)) {
        const std::string closed = g_midiDeviceName;
        ShutdownMidiLeds();
        g_midiInput.Close();
        g_midiDeviceName.clear();
        g_performKeyStatus = error.empty() ? ("MIDI port closed: " + closed) : error;
    } else if (!g_midiDeviceName.empty() && !g_midiInput.IsOpen()) {
        const std::string closed = g_midiDeviceName;
        ShutdownMidiLeds();
        g_midiDeviceName.clear();
        g_performKeyStatus = "MIDI port closed: " + closed;
    }
    const std::vector<MidiEvent> events = g_midiInput.Drain();
    if (!events.empty())
        g_lastMidiEvent = events.back();
    {
        // A press or release of a button can change its LED on the device itself. Forget what we
        // last sent for that note, so the LED update later this frame sends the wanted state again,
        // lit or dark. A release gets one more send about 50 ms later.
        const double now = glfwGetTime();
        for (const MidiEvent& event : events) {
            if (event.kind != MidiEventKind::NoteOn && event.kind != MidiEventKind::NoteOff)
                continue;
            MidiLedKey key;
            key.channel = event.channel;
            key.number = event.number;
            g_ledMirror.ForgetKey(key);
            if (event.kind == MidiEventKind::NoteOff || event.value == 0) {
                bool found = false;
                for (auto& item : g_ledResendAgain) {
                    if (item.first == key) {
                        item.second = now + kLedResendAgainSeconds;
                        found = true;
                    }
                }
                if (!found)
                    g_ledResendAgain.emplace_back(key, now + kLedResendAgainSeconds);
            }
        }
    }
    {
        const double now = glfwGetTime();
        for (const MidiEvent& pressed : events) {
            if (!MidiButtonFires(pressed))
                continue;
            MidiLedKey key;
            key.channel = pressed.channel;
            key.number = pressed.number;
            if (g_ledFlashable.count(key) != 0)
                g_ledFlashUntil[key] = now + kLedFlashSeconds;
        }
    }
    for (const MidiEvent& seen : events) {
        // A fader sends hundreds of pitch bend steps a second. Collapse a run of the same kind on one channel.
        std::string line = FormatLastMidiMessage(seen);
        if (!g_recentMidiMessages.empty() && seen.kind == MidiEventKind::PitchBend && g_lastRecentBend == seen.channel)
            g_recentMidiMessages.back() = line;
        else
            g_recentMidiMessages.push_back(line);
        g_lastRecentBend = seen.kind == MidiEventKind::PitchBend ? seen.channel : -1;
        if (g_recentMidiMessages.size() > 6)
            g_recentMidiMessages.erase(g_recentMidiMessages.begin());
    }
    int playlistLearnSkip = -1;
    int buttonLearnSkip = -1;
    if (g_midiLearn.Listening()) {
        // A slider learn owns the next message. Drop a playlist listen rather than steal it.
        g_playlistMidiLearn = PlaylistMidiListen::None;
        ShaderEffect* listen = dynamic_cast<ShaderEffect*>(FindEffectById(g_midiLearn.NodeId()));
        if (listen == nullptr)
            g_performKeyStatus = g_midiLearn.Cancel();
        else {
            for (size_t eventIndex = 0; eventIndex < events.size(); ++eventIndex) {
                const MidiEvent& event = events[eventIndex];
                if (!g_midiLearn.Listening()) {
                    // Bound already. A guessed relative knob is checked against the messages that follow.
                    const std::string changed = g_midiLearn.Observe(event, listen->MidiBinds());
                    if (!changed.empty())
                        g_performKeyStatus = changed;
                    continue;
                }
                if (event.kind != MidiEventKind::Cc && event.kind != MidiEventKind::NoteOn && event.kind != MidiEventKind::PitchBend)
                    continue;
                const bool buttonLearn = g_midiLearn.ListeningForButton();
                const std::string learnUniform = g_midiLearn.UniformName();
                const std::string learnDisplay = g_midiLearn.DisplayName();
                const MidiLearnOffer offer = g_midiLearn.OnEvent(event, listen->MidiBinds());
                if (!offer.status.empty())
                    g_performKeyStatus = offer.status;
                // The press that taught a button does not also fire it.
                if (offer.committed && buttonLearn)
                    buttonLearnSkip = static_cast<int>(eventIndex);
                // A knob or fader on a strip brings the strip's M, S, R and select buttons with it.
                if (offer.committed && !buttonLearn)
                    g_performKeyStatus = AutoBindStripFor(*listen, learnUniform, learnDisplay, offer.status);
            }
        }
    } else if (g_midiLearn.Verifying()) {
        ShaderEffect* watched = dynamic_cast<ShaderEffect*>(FindEffectById(g_midiLearn.VerifyNodeId()));
        if (watched == nullptr) {
            g_midiLearn.StopVerifying();
        } else {
            for (const MidiEvent& event : events) {
                const std::string changed = g_midiLearn.Observe(event, watched->MidiBinds());
                if (!changed.empty())
                    g_performKeyStatus = changed;
            }
        }
    } else if (g_playlistMidiLearn != PlaylistMidiListen::None) {
        for (size_t index = 0; index < events.size(); ++index) {
            const MidiEvent& event = events[index];
            const bool noteOn = event.kind == MidiEventKind::NoteOn && event.value > 0;
            if (event.kind != MidiEventKind::Cc && !noteOn)
                continue;
            PlaylistMidiBind& bind = *MidiActionBindFor(g_playlistMidiLearn);
            PlaylistBindAssign(bind, event);
            g_performKeyStatus = std::string(MidiActionName(g_playlistMidiLearn)) + " bound to MIDI " + PlaylistBindBadge(bind);
            const PlaylistMidiListen learned = g_playlistMidiLearn;
            g_playlistMidiLearn = PlaylistMidiListen::None;
            SaveMidiAppBind(learned);
            playlistLearnSkip = static_cast<int>(index);
            break;
        }
    }
    if (events.empty())
        return;
    ShaderEffect* active = dynamic_cast<ShaderEffect*>(FindEffectById(g_performLayout.ActiveNodeId()));
    const bool sliderLearning = g_midiLearn.Listening();
    for (size_t index = 0; index < events.size(); ++index) {
        if (playlistLearnSkip >= 0 && static_cast<int>(index) == playlistLearnSkip)
            continue;
        if (buttonLearnSkip >= 0 && static_cast<int>(index) == buttonLearnSkip)
            continue;
        const MidiEvent& event = events[index];
        // An app button bind (Next, Prev, Play, Pause, Record) consumes the message so it does
        // not also move a slider. Slider learn still applies the event, matching the previous path.
        if (!sliderLearning) {
            bool consumed = false;
            const PlaylistMidiListen slots[] = {PlaylistMidiListen::Next, PlaylistMidiListen::Prev, PlaylistMidiListen::Play,
                PlaylistMidiListen::Pause, PlaylistMidiListen::Record};
            for (PlaylistMidiListen slot : slots) {
                PlaylistMidiBind& bind = *MidiActionBindFor(slot);
                if (!PlaylistBindConsumes(bind, event))
                    continue;
                consumed = true;
                if (!PlaylistBindTriggers(bind, event))
                    continue;
                if (slot == PlaylistMidiListen::Next)
                    PlaylistStep(1);
                else if (slot == PlaylistMidiListen::Prev)
                    PlaylistStep(-1);
                else if (slot == PlaylistMidiListen::Record) {
                    if (g_videoRecorder.is_recording())
                        g_recordingStopRequested = true;
                    else
                        requestStartRecording();
                } else if (slot == PlaylistMidiListen::Play || slot == PlaylistMidiListen::Pause) {
                    // Idempotent: Play starts or resumes the playlist, Pause stops it.
                    SetPlaylistAutoplay(slot == PlaylistMidiListen::Play);
                }
            }
            if (consumed)
                continue;
        }
        if (active != nullptr)
            active->ApplyMidiEvent(event, g_performKeyStatus);
    }
#endif
}

// Sends only the LEDs whose wanted state changed since the last frame.
void UpdateMidiLeds() {
#ifdef RAYMARCHVIBE_HAS_MIDI
    if (!g_midiOutput.IsOpen())
        return;
    ShaderEffect* active = dynamic_cast<ShaderEffect*>(FindEffectById(g_performLayout.ActiveNodeId()));
    const int activeId = active != nullptr ? active->id : -1;
    if (activeId != g_ledLastActiveNode) {
        // A new shader or scene. Resend everything, in case the hardware drifted.
        g_ledLastActiveNode = activeId;
        g_ledMirror.Forget();
    }
    std::map<MidiLedKey, int> wanted;
    std::vector<MidiLedKey> flashKeys;
    if (active != nullptr)
        active->CollectMidiLeds(wanted, flashKeys, MidiKnobLedCandidate());
    const auto raise = [&wanted](const MidiLedKey& key, int value) {
        const auto found = wanted.find(key);
        if (found == wanted.end() || found->second < value)
            wanted[key] = value;
    };
    // Play, Pause and Record follow the app. Next and Prev blink. Only notes have LEDs.
    const auto noteKey = [](const PlaylistMidiBind& bind, MidiLedKey& key) {
        if (!bind.bound || !bind.note)
            return false;
        key = MidiLedKey{};
        key.channel = bind.channel;
        key.number = bind.number;
        return true;
    };
    MidiLedKey key;
    // Playlist auto-advance: Play lit while it runs, Pause lit while it is stopped and the
    // playlist has something in it. Both dark when the playlist is empty.
    if (noteKey(*MidiActionBindFor(PlaylistMidiListen::Play), key))
        raise(key, g_playlistAutoplay ? kMidiLedNoteLit : 0);
    if (noteKey(*MidiActionBindFor(PlaylistMidiListen::Pause), key))
        raise(key, !g_playlistAutoplay && !g_playlist.Empty() ? kMidiLedNoteLit : 0);
    if (noteKey(*MidiActionBindFor(PlaylistMidiListen::Record), key))
        raise(key, g_videoRecorder.is_recording() ? kMidiLedNoteLit : 0);
    for (PlaylistMidiListen slot : {PlaylistMidiListen::Next, PlaylistMidiListen::Prev}) {
        if (noteKey(*MidiActionBindFor(slot), key)) {
            raise(key, 0);
            flashKeys.push_back(key);
        }
    }
    g_ledFlashable = std::set<MidiLedKey>(flashKeys.begin(), flashKeys.end());
    const double now = glfwGetTime();
    for (auto it = g_ledFlashUntil.begin(); it != g_ledFlashUntil.end();) {
        if (now < it->second && g_ledFlashable.count(it->first) != 0) {
            raise(it->first, kMidiLedNoteLit);
            ++it;
        } else {
            it = g_ledFlashUntil.erase(it);
        }
    }
    // A channel pressure meter decays on the hardware, so send the lit ones again every 200 ms.
    if (now - g_meterLastResend >= 0.2) {
        g_meterLastResend = now;
        g_ledMirror.ForgetMeters();
        if (g_probeIndex >= 0 && kMidiLedCandidateCount > g_probeIndex
            && MidiLedCandidateMessage(g_probeIndex, g_probeStrip, true).key.pressure)
            g_midiOutput.Send({MidiLedCandidateMessage(g_probeIndex, g_probeStrip, true)});
    }
    for (auto it = g_ledResendAgain.begin(); it != g_ledResendAgain.end();) {
        if (now >= it->second) {
            g_ledMirror.ForgetKey(it->first);
            it = g_ledResendAgain.erase(it);
        } else {
            ++it;
        }
    }
    g_midiOutput.Send(g_ledMirror.Update(wanted));
#endif
}

} // namespace

static void UpdateDisplayFit(int display_w, int display_h) {
    const ImGuiIO& io = ImGui::GetIO();
    float scaleX = io.DisplayFramebufferScale.x;
    float scaleY = io.DisplayFramebufferScale.y;
    if (!(scaleX > 0.0f))
        scaleX = 1.0f;
    if (!(scaleY > 0.0f))
        scaleY = 1.0f;

    if (!(g_showGui && g_performLayout.PerformVisible()) || display_w <= 0 || display_h <= 0) {
        g_displayFitFb = ViewportFit{0, 0, display_w, display_h};
        g_displayFitWinX = 0.0f;
        g_displayFitWinY = 0.0f;
        g_displayFitWinW = static_cast<float>(display_w) / scaleX;
        g_displayFitWinH = static_cast<float>(display_h) / scaleY;
        return;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float performW = PerformPanelWidth(vp->WorkSize.x);
    float destW = vp->WorkSize.x - performW;
    float destH = vp->WorkSize.y;
    if (destW < 0.0f)
        destW = 0.0f;
    if (destH < 0.0f)
        destH = 0.0f;

    const ViewportFit destFb = ImGuiRectToFramebufferViewport(
        vp->WorkPos.x, vp->WorkPos.y, destW, destH, scaleX, scaleY, display_h);
    g_displayFitFb = FitViewportPreserveAspect(
        destFb.x, destFb.y, destFb.width, destFb.height, display_w, display_h);
    g_displayFitWinX = static_cast<float>(g_displayFitFb.x) / scaleX;
    g_displayFitWinY = static_cast<float>(g_displayFitFb.y) / scaleY;
    g_displayFitWinW = static_cast<float>(g_displayFitFb.width) / scaleX;
    g_displayFitWinH = static_cast<float>(g_displayFitFb.height) / scaleY;
}

static bool DisplayFitIsLetterboxed(int display_w, int display_h) {
    return g_displayFitFb.x != 0 || g_displayFitFb.y != 0
        || g_displayFitFb.width != display_w || g_displayFitFb.height != display_h;
}

static void ApplyDisplayViewport(int display_w, int display_h) {
    if (g_displayFitFb.width > 0 && g_displayFitFb.height > 0)
        glViewport(g_displayFitFb.x, g_displayFitFb.y, g_displayFitFb.width, g_displayFitFb.height);
    else
        glViewport(0, 0, display_w, display_h);
}

static std::string EllipsizeToWidth(const std::string& text, float maxWidth) {
    if (text.empty())
        return text;
    if (maxWidth < 1.0f)
        return "...";
    if (ImGui::CalcTextSize(text.c_str()).x <= maxWidth)
        return text;
    const char* dots = "...";
    const float dotsWidth = ImGui::CalcTextSize(dots).x;
    if (dotsWidth >= maxWidth)
        return dots;
    std::string kept;
    kept.reserve(text.size());
    for (char character : text) {
        kept.push_back(character);
        if (ImGui::CalcTextSize(kept.c_str()).x + dotsWidth > maxWidth) {
            kept.pop_back();
            break;
        }
    }
    return kept + dots;
}

static std::string FormatTransitionSeconds(float duration) {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(2) << duration;
    std::string text = stream.str();
    while (!text.empty() && text.back() == '0')
        text.pop_back();
    if (!text.empty() && text.back() == '.')
        text.pop_back();
    if (text.empty())
        text = "0";
    return text;
}

static std::string PlaylistPillLabel(const TransitionSettings& settings, bool custom, bool wrap) {
    std::string label = TransitionRenderer::LabelFor(settings.type);
    label += " ";
    label += FormatTransitionSeconds(settings.duration);
    label += "s";
    if (wrap)
        label += ", back to 1";
    if (custom)
        label += "  custom";
    return label;
}

static bool PlaylistTypeCombo(const char* id, std::string& type) {
    const std::vector<std::string> offered = g_transitions.OfferedTypes();
    std::vector<std::string> shown = offered;
    bool found = false;
    for (const std::string& item : shown) {
        if (item == type)
            found = true;
    }
    if (!found) {
        if (type.empty())
            type = "cut";
        shown.insert(shown.begin(), type);
    }
    bool changed = false;
    ImGui::PushID(id);
    const std::string preview = TransitionRenderer::LabelFor(type);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##type", preview.c_str())) {
        for (int index = 0; index < static_cast<int>(shown.size()); ++index) {
            ImGui::PushID(index);
            const std::string& item = shown[static_cast<size_t>(index)];
            const std::string label = TransitionRenderer::LabelFor(item);
            if (ImGui::Selectable(label.c_str(), item == type)) {
                type = item;
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

static void EditPlaylistTransition(const char* popupId, const std::string& title,
                                   std::optional<TransitionSettings>& slot, const TransitionSettings& fallback) {
    if (!ImGui::BeginPopup(popupId))
        return;
    ImGui::TextUnformatted(title.c_str());
    TransitionSettings editing = slot.has_value() ? *slot : fallback;
    bool changed = false;
    if (PlaylistTypeCombo("pill", editing.type))
        changed = true;
    if (ImGui::Button("0.5")) {
        editing.duration = 0.5f;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("1")) {
        editing.duration = 1.0f;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("2")) {
        editing.duration = 2.0f;
        changed = true;
    }
    if (ImGui::SliderFloat("##dur", &editing.duration, 0.1f, 5.0f, "%.2f s"))
        changed = true;
    editing.duration = ClampTransitionDuration(editing.duration);
    if (changed)
        slot = editing;
    if (ImGui::Button("Reset to default"))
        slot.reset();
    ImGui::EndPopup();
}

static void DrawTransitionPill(const char* popupId, const std::string& title,
                               std::optional<TransitionSettings>& slot, const TransitionSettings& fallback, bool wrap) {
    const bool custom = slot.has_value();
    const TransitionSettings shown = custom ? *slot : fallback;
    const std::string label = PlaylistPillLabel(shown, custom, wrap);
    const ImVec4 button = custom ? ImVec4(0.72f, 0.40f, 0.08f, 1.0f) : ImVec4(0.28f, 0.28f, 0.30f, 1.0f);
    const ImVec4 hovered = custom ? ImVec4(0.82f, 0.48f, 0.12f, 1.0f) : ImVec4(0.36f, 0.36f, 0.40f, 1.0f);
    const ImVec4 active = custom ? ImVec4(0.62f, 0.32f, 0.05f, 1.0f) : ImVec4(0.22f, 0.22f, 0.24f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, button);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
    if (ImGui::Button(label.c_str(), ImVec2(-1.0f, 0.0f)))
        ImGui::OpenPopup(popupId);
    ImGui::PopStyleColor(3);
    EditPlaylistTransition(popupId, title, slot, fallback);
}

static void BeginPlaylistMidiLearn(PlaylistMidiListen slot) {
#ifndef RAYMARCHVIBE_HAS_MIDI
    (void)slot;
    g_playlistMidiLearn = PlaylistMidiListen::None;
    g_performKeyStatus = "MIDI unavailable";
#else
    if (g_playlistMidiLearn == slot) {
        g_playlistMidiLearn = PlaylistMidiListen::None;
        g_performKeyStatus = "MIDI learn cancelled";
        return;
    }
    if (g_midiLearn.Listening())
        g_performKeyStatus = g_midiLearn.Cancel();
    if (g_bindSession.Listening())
        g_performKeyStatus = g_bindSession.Cancel();
    g_playlistMidiLearn = slot;
    g_performKeyStatus = std::string("Learning MIDI for ") + MidiActionName(slot) + ". Press a button or move a control. Esc cancels.";
#endif
}

static void ClearPlaylistMidiBind(PlaylistMidiListen slot, PlaylistMidiBind& bind) {
    PlaylistBindClear(bind);
    if (g_playlistMidiLearn == slot)
        g_playlistMidiLearn = PlaylistMidiListen::None;
    SaveMidiAppBind(slot);
}

static void DrawPlaylistMidiControl(PlaylistMidiListen slot, PlaylistMidiBind& bind) {
    ImGui::PushID(slot == PlaylistMidiListen::Next ? "midi-next" : "midi-prev");
    const bool listening = g_playlistMidiLearn == slot;
    if (ImGui::SmallButton(listening ? "..." : "M"))
        BeginPlaylistMidiLearn(slot);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        ClearPlaylistMidiBind(slot, bind);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Learn MIDI for this step. Esc cancels. Right-click to unbind.");
    const std::string badge = PlaylistBindBadge(bind);
    if (!badge.empty()) {
        ImGui::SameLine();
        ImGui::SmallButton(badge.c_str());
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
            ClearPlaylistMidiBind(slot, bind);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Right-click to unbind.");
    }
    ImGui::PopID();
}

static void AcceptPlaylistDrop(int index, int& reorderFrom, int& reorderTo) {
    if (!ImGui::BeginDragDropTarget())
        return;
    if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload("RV_PLAYLIST")) {
        if (dropped->Data != nullptr && dropped->DataSize == static_cast<int>(sizeof(int))) {
            reorderFrom = *static_cast<const int*>(dropped->Data);
            reorderTo = index;
        }
    }
    ImGui::EndDragDropTarget();
}

// Scroll body for the Perform panel and the Playlist tab. The inner child is
// a little narrower than the scroll area so full-width sliders and headers
// stop short of the scrollbar, leaving the same gap as the window's left padding.
static void BeginPaddedSidebarScroll(const char* scrollId, const char* insetId, float footer) {
    ImGui::BeginChild(scrollId, ImVec2(0.0f, -footer), ImGuiChildFlags_None);
    const float rightPad = ImGui::GetStyle().WindowPadding.x;
    const float width = ImMax(1.0f, ImGui::GetContentRegionAvail().x - rightPad);
    ImGui::BeginChild(insetId, ImVec2(width, 0.0f),
        ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
}

static void EndPaddedSidebarScroll() {
    ImGui::EndChild();
    ImGui::EndChild();
}

static void RenderPlaylistTab() {
    const int count = g_playlist.Size();
    if (count == 1)
        ImGui::TextUnformatted("Playlist (1 shader)");
    else
        ImGui::Text("Playlist (%d shaders)", count);
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.7f, 0.2f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.3f, 0.8f, 0.3f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.2f, 0.6f, 0.2f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 1.0f));
    if (ImGui::Button("+ Add Shader"))
        OpenShaderFileDialog("PlaylistAddShaderDlgKey", "Choose Shader File");
    ImGui::PopStyleColor(4);

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Default");
    ImGui::SameLine();
    PlaylistTypeCombo("default", g_playlist.defaultTransition.type);
    if (ImGui::Button("0.5"))
        g_playlist.defaultTransition.duration = 0.5f;
    ImGui::SameLine();
    if (ImGui::Button("1"))
        g_playlist.defaultTransition.duration = 1.0f;
    ImGui::SameLine();
    if (ImGui::Button("2"))
        g_playlist.defaultTransition.duration = 2.0f;
    ImGui::SameLine();
    const std::string defaultDur = FormatTransitionSeconds(g_playlist.defaultTransition.duration) + "s";
    ImGui::TextUnformatted(defaultDur.c_str());
    g_playlist.defaultTransition.duration = ClampTransitionDuration(g_playlist.defaultTransition.duration);
    ImGui::TextDisabled("Next: -> / PgDn   Prev: <- / PgUp");
    if (ImGui::Button(g_playlistAutoplay ? "Pause##autoplay" : "Play##autoplay"))
        SetPlaylistAutoplay(!g_playlistAutoplay);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Auto-advance through the playlist. Each entry stays shown for the seconds below, then the playlist moves on. Loop decides whether the end wraps or stops.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80.0f);
    if (ImGui::InputFloat("s each##autoplay", &g_playlist.autoplaySeconds, 0.0f, 0.0f, "%.1f")) {
        if (!(g_playlist.autoplaySeconds >= 1.0f))
            g_playlist.autoplaySeconds = 1.0f;
        if (g_playlist.autoplaySeconds > 3600.0f)
            g_playlist.autoplaySeconds = 3600.0f;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Seconds each playlist entry stays shown while auto-advancing. 1 to 3600.");

    const float line = ImGui::GetFrameHeightWithSpacing();
    // Two control lines, plus slack so a MIDI badge can wrap inside the 320px panel.
    float footer = line * 3.0f;
    if (g_transitions.IsActive())
        footer += line * 2.0f;
    BeginPaddedSidebarScroll("##playlistrows", "##playlistinset", footer);

    const int live = PlaylistLiveIndex();
    const int nextIndex = PlaylistModel::NextIndex(live, count, g_playlist.loop);
    int reorderFrom = -1;
    int reorderTo = -1;
    int removeIndex = -1;
    int activateIndex = -1;

    if (count == 0)
        ImGui::TextDisabled("No shaders in the playlist.");

    for (int index = 0; index < count; ++index) {
        PlaylistEntry& entry = g_playlist.entries[static_cast<size_t>(index)];
        Effect* effect = FindEffectById(entry.effectId);
        if (effect == nullptr)
            continue;
        if (index > 0) {
            ImGui::PushID(index);
            const std::string title = "Transition into " + effect->name;
            DrawTransitionPill("##pill", title, entry.transition, g_playlist.defaultTransition, false);
            ImGui::PopID();
        }

        ImGui::PushID(index + 1000);
        const bool dim = live >= 0 && index < live;
        if (dim)
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.45f);

        const float avail = ImGui::GetContentRegionAvail().x;
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float gripW = 22.0f;
        const float removeW = 22.0f;
        const float badgeW = 78.0f;
        const float flex = ImMax(48.0f, avail - gripW - removeW - badgeW - spacing * 5.0f - 28.0f);
        const float nameW = flex * 0.55f;
        const float fileW = ImMax(8.0f, flex - nameW);

        if (ImGui::Button("##grip", ImVec2(gripW, 0.0f))) {
        }
        {
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const float midY = (min.y + max.y) * 0.5f;
            const float left = min.x + 4.0f;
            const float right = max.x - 4.0f;
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            const ImU32 gripColor = ImGui::GetColorU32(ImGuiCol_Text);
            drawList->AddLine(ImVec2(left, midY - 4.0f), ImVec2(right, midY - 4.0f), gripColor);
            drawList->AddLine(ImVec2(left, midY), ImVec2(right, midY), gripColor);
            drawList->AddLine(ImVec2(left, midY + 4.0f), ImVec2(right, midY + 4.0f), gripColor);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Drag to reorder");
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("RV_PLAYLIST", &index, sizeof(index));
            ImGui::Text("Move %d", index + 1);
            ImGui::EndDragDropSource();
        }
        AcceptPlaylistDrop(index, reorderFrom, reorderTo);

        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%d", index + 1);
        ImGui::SameLine();

        const std::string name = effect->name.empty() ? std::string("Shader") : effect->name;
        const std::string nameShown = EllipsizeToWidth(name, nameW);
        if (ImGui::Selectable((nameShown + "##name").c_str(), false, 0, ImVec2(nameW, 0.0f)))
            activateIndex = index;
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(name.c_str());
            ImGui::EndTooltip();
        }
        AcceptPlaylistDrop(index, reorderFrom, reorderTo);

        ImGui::SameLine();
        std::string fileName;
        if (auto* shader = dynamic_cast<ShaderEffect*>(effect))
            fileName = std::filesystem::path(shader->GetSourceFilePath()).filename().string();
        const std::string fileShown = EllipsizeToWidth(fileName, fileW);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(fileShown.empty() ? "" : fileShown.c_str());
        if (!fileName.empty() && ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(fileName.c_str());
            ImGui::EndTooltip();
        }

        ImGui::SameLine();
        if (index == live) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.35f, 0.90f, 0.40f, 1.0f));
            ImGui::TextUnformatted("LIVE");
            ImGui::PopStyleColor();
        }
        if (nextIndex == index) {
            if (index == live)
                ImGui::SameLine();
            ImGui::TextUnformatted("NEXT");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
            removeIndex = index;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Remove from playlist (node stays in graph)");

        if (dim)
            ImGui::PopStyleVar();
        ImGui::PopID();
    }

    if (g_playlist.loop && count > 0) {
        Effect* first = FindEffectById(g_playlist.entries[0].effectId);
        const std::string firstName = first != nullptr && !first->name.empty() ? first->name : "1";
        ImGui::PushID("wrap");
        DrawTransitionPill("##pill", "Transition into " + firstName, g_playlist.wrapTransition, g_playlist.defaultTransition, true);
        ImGui::PopID();
    }

    EndPaddedSidebarScroll();

    if (removeIndex >= 0)
        g_playlist.Remove(removeIndex);
    else if (reorderFrom >= 0)
        g_playlist.Reorder(reorderFrom, reorderTo);
    if (activateIndex >= 0 && activateIndex != removeIndex)
        PlaylistGoTo(activateIndex, true, 0);

    const int sizeNow = g_playlist.Size();
    const int liveNow = PlaylistLiveIndex();
    const bool empty = sizeNow <= 0;
    const bool prevOff = empty || PlaylistModel::PrevIndex(liveNow, sizeNow, g_playlist.loop) < 0;
    const bool nextOff = empty || PlaylistModel::NextIndex(liveNow, sizeNow, g_playlist.loop) < 0;

    if (prevOff)
        ImGui::BeginDisabled();
    if (ImGui::Button("<< Prev"))
        PlaylistStep(-1);
    const bool prevTip = prevOff && !empty && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    if (prevOff)
        ImGui::EndDisabled();
    if (prevTip)
        ImGui::SetTooltip("End of playlist");
    ImGui::SameLine();
    DrawPlaylistMidiControl(PlaylistMidiListen::Prev, g_playlist.midiPrev);

    if (nextOff)
        ImGui::BeginDisabled();
    if (ImGui::Button("Next >>"))
        PlaylistStep(1);
    const bool nextTip = nextOff && !empty && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    if (nextOff)
        ImGui::EndDisabled();
    if (nextTip)
        ImGui::SetTooltip("End of playlist");
    ImGui::SameLine();
    DrawPlaylistMidiControl(PlaylistMidiListen::Next, g_playlist.midiNext);
    ImGui::SameLine();
    ImGui::Checkbox("Loop", &g_playlist.loop);

    if (g_transitions.IsActive()) {
        const char* fromName = "previous";
        if (Effect* source = g_transitions.Source()) {
            if (!source->name.empty())
                fromName = source->name.c_str();
        }
        const char* toName = "next";
        if (Effect* target = g_transitions.Target()) {
            if (!target->name.empty())
                toName = target->name.c_str();
        }
        const std::string blend = std::string("Blending ") + fromName + " -> " + toName;
        ImGui::TextUnformatted(blend.c_str());
        ImGui::ProgressBar(g_transitions.Progress(), ImVec2(-1.0f, 0.0f));
    }
}

void RenderMidiWindow() {
    ImGui::SetNextWindowSize(ImVec2(360.0f, 180.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("MIDI", &g_showMidiWindow)) {
        ImGui::End();
        return;
    }

#ifdef RAYMARCHVIBE_HAS_MIDI
    if (!g_midiPortsListed)
        RefreshMidiPortList();

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Device");
    ImGui::SameLine();
    const float midiGap = ImGui::GetStyle().ItemInnerSpacing.x;
    const float refreshWidth = ImGui::CalcTextSize("Refresh").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SetNextItemWidth(ImMax(1.0f, ImGui::GetContentRegionAvail().x - refreshWidth - midiGap));
    const char* midiPreview = g_midiDeviceName.empty() ? "None" : g_midiDeviceName.c_str();
    const bool comboOpen = ImGui::BeginCombo("##midiDevice", midiPreview);
    // A device plugged in after launch shows up each time the list is opened.
    static bool s_comboWasOpen = false;
    if (comboOpen && !s_comboWasOpen)
        RefreshMidiPortList();
    s_comboWasOpen = comboOpen;
    if (comboOpen) {
        if (ImGui::Selectable("None", g_midiDeviceName.empty()))
            OpenMidiDevice("");
        for (int index = 0; index < static_cast<int>(g_midiPortNames.size()); ++index) {
            ImGui::PushID(index);
            const bool selected = g_midiPortNames[static_cast<size_t>(index)] == g_midiDeviceName;
            if (ImGui::Selectable(g_midiPortNames[static_cast<size_t>(index)].c_str(), selected))
                OpenMidiDevice(g_midiPortNames[static_cast<size_t>(index)]);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("MIDI input. None means no port is open.");
    ImGui::SameLine(0.0f, midiGap);
    if (ImGui::Button("Refresh"))
        RefreshMidiPortList();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Look again for MIDI input ports");

    if (g_midiDeviceName.empty())
        ImGui::TextUnformatted("Status: None");
    else
        ImGui::Text("Status: Connected to %s", g_midiDeviceName.c_str());

    if (g_lastMidiEvent.has_value())
        ImGui::TextWrapped("Last message: %s", FormatLastMidiMessage(*g_lastMidiEvent).c_str());
    else
        ImGui::TextUnformatted("Last message: None");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Kind, channel, value and the raw bytes in hex. Shows every channel message the port sends.");
    if (g_recentMidiMessages.size() > 1) {
        ImGui::TextDisabled("Recent:");
        for (size_t index = g_recentMidiMessages.size() - 1; index-- > 0;)
            ImGui::TextDisabled("  %s", g_recentMidiMessages[index].c_str());
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Button actions");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Learn picks the next button press (or a knob or fader). Play and Pause start and stop the playlist's auto-advance (Play on the Playlist tab does the same). Next and Prev are saved with the scene, the rest with your settings.");
    const PlaylistMidiListen actionSlots[] = {PlaylistMidiListen::Play, PlaylistMidiListen::Pause, PlaylistMidiListen::Next,
        PlaylistMidiListen::Prev, PlaylistMidiListen::Record};
    for (PlaylistMidiListen slot : actionSlots) {
        PlaylistMidiBind& bind = *MidiActionBindFor(slot);
        ImGui::PushID(MidiActionName(slot));
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%-7s", MidiActionName(slot));
        ImGui::SameLine(72.0f);
        const bool listening = g_playlistMidiLearn == slot;
        if (ImGui::Button(listening ? "...###learn" : "Learn###learn"))
            BeginPlaylistMidiLearn(slot);
        ImGui::SameLine();
        if (ImGui::Button("Clear"))
            ClearPlaylistMidiBind(slot, bind);
        ImGui::SameLine();
        const std::string badge = PlaylistBindBadge(bind);
        if (badge.empty())
            ImGui::TextDisabled("not bound");
        else
            ImGui::TextUnformatted(badge.c_str());
        ImGui::PopID();
    }

    ImGui::Separator();
    {
        bool autoStrip = AutoBindStripButtons();
        if (ImGui::Checkbox("Auto-bind strip buttons", &autoStrip)) {
            const std::string error = SetAutoBindStripButtons(autoStrip);
            if (!error.empty())
                g_performKeyStatus = error;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Learning a slider from a strip's fader (pitch bend ch 1..8) or knob (CC 16..23) also binds that strip's buttons: M = set max, S = set min, R = reset, select = toggle lock. Notes already used by another bind are skipped. Right-click > Button bind still overrides one.");
    }
    if (g_midiOutput.IsOpen())
        ImGui::Text("LED output: %s", g_midiOutput.OpenName().c_str());
    else
        ImGui::TextDisabled("LED output: none (this device has no output port, or no device is open)");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Lit buttons: Lock while locked, Record while recording, Play and Pause with the playlist auto-advance, and Max, Min, Reset, Next and Prev blink when pressed. The LED under a bound strip knob or fader uses the Knob LED message below, which is a guess until tried on your controller.");
    {
        // The knob LED rule and the probe that finds it. A bound knob or fader on a strip lights this LED.
        int knobLed = MidiKnobLedCandidate();
        std::string preview = knobLed < 0 ? std::string("None") : MidiLedCandidateLabel(knobLed, 0);
        ImGui::SetNextItemWidth(ImMax(1.0f, ImGui::GetContentRegionAvail().x * 0.7f));
        if (ImGui::BeginCombo("Knob LED message", preview.c_str())) {
            if (ImGui::Selectable("None", knobLed < 0))
                knobLed = -1;
            for (int index = 0; index < kMidiLedCandidateCount; ++index) {
                const std::string label = std::to_string(index + 1) + ": " + MidiLedCandidateLabel(index, 0);
                if (ImGui::Selectable(label.c_str(), knobLed == index))
                    knobLed = index;
            }
            ImGui::EndCombo();
        }
        if (knobLed != MidiKnobLedCandidate()) {
            const std::string error = SetMidiKnobLedCandidate(knobLed);
            if (!error.empty())
                g_performKeyStatus = error;
            g_ledMirror.Forget();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The message that lights the LED under a strip's knob while its knob or fader is bound. Shown for strip 1 (the strip number is added). The default is a channel pressure meter, sent again every 200 ms. Use Probe strip LEDs to find the one your controller answers to.");

        ImGui::TextUnformatted("Probe strip LEDs");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60.0f);
        int stripNumber = g_probeStrip + 1;
        if (ImGui::DragInt("strip##probe", &stripNumber, 0.1f, 1, 8)) {
            stripNumber = std::min(8, std::max(1, stripNumber));
            if (g_probeIndex >= 0 && g_midiOutput.IsOpen())
                g_midiOutput.Send({MidiLedCandidateMessage(g_probeIndex, g_probeStrip, false)});
            g_probeStrip = stripNumber - 1;
            if (g_probeIndex >= 0 && g_midiOutput.IsOpen())
                g_midiOutput.Send({MidiLedCandidateMessage(g_probeIndex, g_probeStrip, true)});
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!g_midiOutput.IsOpen());
        if (ImGui::Button("Next probe")) {
            if (g_probeIndex >= 0)
                g_midiOutput.Send({MidiLedCandidateMessage(g_probeIndex, g_probeStrip, false)});
            g_probeIndex = g_probeIndex + 1 < kMidiLedCandidateCount ? g_probeIndex + 1 : -1;
            if (g_probeIndex >= 0) {
                g_midiOutput.Send({MidiLedCandidateMessage(g_probeIndex, g_probeStrip, true)});
                g_performKeyStatus = "Probe " + std::to_string(g_probeIndex + 1) + "/" + std::to_string(kMidiLedCandidateCount)
                    + ": " + MidiLedCandidateLabel(g_probeIndex, g_probeStrip);
            } else {
                g_performKeyStatus = "Probe finished: everything off";
            }
            g_ledMirror.Forget();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop##probe") && g_probeIndex >= 0) {
            g_midiOutput.Send({MidiLedCandidateMessage(g_probeIndex, g_probeStrip, false)});
            g_probeIndex = -1;
            g_ledMirror.Forget();
            g_performKeyStatus = "Probe stopped: everything off";
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Each press turns the last probe off and sends the next one to this strip. Tell me which number lights an LED under the knob. The status line at the bottom shows the message. Stop turns it off.");
        if (g_probeIndex >= 0)
            ImGui::Text("Probe %d/%d: %s", g_probeIndex + 1, kMidiLedCandidateCount, MidiLedCandidateLabel(g_probeIndex, g_probeStrip).c_str());
    }
    {
        // Sends one raw message, so the right LED message for a button or knob can be found by hand.
        static int s_ledKind = 0;
        static int s_ledChannel = 1;
        static int s_ledNumber = 28;
        static int s_ledValue = 127;
        ImGui::TextUnformatted("LED test");
        ImGui::SetNextItemWidth(70.0f);
        ImGui::Combo("##ledKind", &s_ledKind, "Note\0CC\0");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(54.0f);
        ImGui::DragInt("ch##led", &s_ledChannel, 0.2f, kMidiChannelMin, kMidiChannelMax);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(54.0f);
        ImGui::DragInt("num##led", &s_ledNumber, 0.2f, 0, 127);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(54.0f);
        ImGui::DragInt("val##led", &s_ledValue, 0.2f, 0, 127);
        s_ledChannel = std::min(kMidiChannelMax, std::max(kMidiChannelMin, s_ledChannel));
        s_ledNumber = std::min(127, std::max(0, s_ledNumber));
        s_ledValue = std::min(127, std::max(0, s_ledValue));
        ImGui::SameLine();
        ImGui::BeginDisabled(!g_midiOutput.IsOpen());
        if (ImGui::Button("Send##led")) {
            MidiLedMessage test;
            test.key.cc = s_ledKind == 1;
            test.key.channel = s_ledChannel;
            test.key.number = s_ledNumber;
            test.value = s_ledValue;
            const std::array<unsigned char, 3> bytes = MidiLedBytes(test);
            g_midiOutput.SendRaw(bytes.data(), 3);
            char hex[32];
            std::snprintf(hex, sizeof(hex), "%02X %02X %02X", bytes[0], bytes[1], bytes[2]);
            g_performKeyStatus = std::string("LED test sent: ") + hex;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Sends this one message to the output port. A button LED is usually a note at 127 (on) or 0 (off). A V-Pot ring is CC 48 to 55.");
    }

    ImGui::Separator();
    // Relative (endless) knobs only. An absolute knob or fader ignores this.
    float sensitivity = MidiSensitivity();
    ImGui::SetNextItemWidth(ImMax(1.0f, ImGui::GetContentRegionAvail().x * 0.55f));
    if (ImGui::SliderFloat("Sensitivity", &sensitivity, kMidiSensitivityMin, kMidiSensitivityMax, "%.2f",
            ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp))
        SetMidiSensitivity(sensitivity, false);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        const std::string error = SetMidiSensitivity(sensitivity, true);
        if (!error.empty())
            g_performKeyStatus = error;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("How far an endless knob moves a slider per click. 1.0 is a hundredth of its range. Faders and absolute knobs are not affected. Right-click a slider > MIDI knob mode to change a bind.");
#else
    ImGui::TextDisabled("MIDI unavailable");
#endif

    ImGui::End();
}

void RenderPerformPanel() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float width = PerformPanelWidth(viewport->WorkSize.x);
    const float height = ImMax(1.0f, viewport->WorkSize.y);
    ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - width, viewport->WorkPos.y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
        | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (!ImGui::Begin("Perform", nullptr, flags)) {
        ImGui::End();
        ImGui::PopStyleVar();
        return;
    }

    const bool forcingPlaylist = g_forcePlaylistTab;
    if (ImGui::BeginTabBar("##sidebartabs")) {
        if (ImGui::BeginTabItem("Perform")) {
            if (!forcingPlaylist)
                g_sidebarOnPlaylistTab = false;

    const float footer = ImGui::GetFrameHeightWithSpacing();
    BeginPaddedSidebarScroll("##performbody", "##performinset", footer);

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Glide");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("0%% is instant. Higher values ease the picture toward the slider. 100%% settles in about 2 seconds. Keys and MIDI set that target.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SliderFloat("##performGlide", &g_glidePercent, 0.0f, 100.0f, "%.0f%%");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("0%% is instant. Higher values ease the picture toward the slider. 100%% settles in about 2 seconds. Keys and MIDI set that target.");
    g_glidePercent = ClampGlidePercent(g_glidePercent);

    Effect* effect = FindEffectById(g_performLayout.ActiveNodeId());
    if (!effect) {
        ImGui::TextWrapped("No shader selected.");
    } else {
        // Node id, then each parameter, then the widget role. Another node with the same uniforms stays separate.
        ImGui::PushID(effect->id);
        if (auto* shaderNode = dynamic_cast<ShaderEffect*>(effect))
            shaderNode->SetInterfaceEpoch(g_sceneEpoch.current);

        effect->RenderUI();
        ImGui::PopID();
    }

    EndPaddedSidebarScroll();
    const char* statusLine = g_performKeyStatus.empty() ? " " : g_performKeyStatus.c_str();
    ImGui::TextUnformatted(statusLine);

            ImGui::EndTabItem();
        }
        const ImGuiTabItemFlags playlistFlags = forcingPlaylist ? ImGuiTabItemFlags_SetSelected : 0;
        if (ImGui::BeginTabItem("Playlist", nullptr, playlistFlags)) {
            g_sidebarOnPlaylistTab = true;
            RenderPlaylistTab();
            ImGui::EndTabItem();
        }
        g_forcePlaylistTab = false;
        ImGui::EndTabBar();
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

void RenderHelpWindow() {
    ImGui::SetNextWindowSize(ImVec2(440, 420), ImGuiCond_FirstUseEver);
    bool open = true;
    if (!ImGui::Begin("Help", &open)) {
        ImGui::End();
        if (!open)
            g_performLayout.SetHelpVisible(false);
        return;
    }

    ImGui::TextWrapped("When the Perform panel is open, the picture sits beside it and keeps its aspect ratio. Hide the panel from the View menu, or hide the whole interface with Space, and the picture fills the window. Sliders for the active shader are in the Perform panel. Shadertoy Mode is in the File menu and the Shader Editor; source path and compile output are in the Shader Editor and Console.");
    ImGui::Separator();
    ImGui::TextUnformatted("Shortcuts");
    ImGui::BulletText("F1: Start or stop recording");
    ImGui::BulletText("F2: Show or hide the Graph");
    ImGui::BulletText("F3: Audio Reactivity");
    ImGui::BulletText("F4: FPS meter");
    ImGui::BulletText("F5: Refresh the shader, when the Shader Editor is focused");
    ImGui::BulletText("F6: Show or hide this Help");
    ImGui::BulletText("F7: Show or hide the keyboard map for the active shader, including MIDI bindings");
    ImGui::BulletText("F8: Playlist");
    ImGui::BulletText("F9: Show or hide the projector output window (View > Output Window / Output Display)");
    ImGui::BulletText("Windowed output has a title bar you can drag. Right-click the output window for Fullscreen Borderless or Windowed, including on this display");
    ImGui::BulletText("Playlist next: Right arrow or Page Down. Previous: Left arrow or Page Up. A slider bind on the live shader wins for those keys and for F8 and F9. M beside Next and Prev learns a global MIDI note or CC");
    ImGui::BulletText("Space: Show or hide the interface");
    ImGui::BulletText("Shift+click a node: Cut (instant switch)");
    ImGui::BulletText("Perform slider: wheel nudges (Shift fine, Ctrl coarse). Right-click a slider for Lock, Reset, Bind key and MIDI bind");
    ImGui::BulletText("Bind, in the menu bar after Audio, shows the L, R, B and M buttons on each slider. They stay hidden until you turn it on. A small L, B or M mark still appears on a locked or bound slider");
    ImGui::BulletText("B binds two keys. Click B, press the down key, then the up key. Esc cancels. Right-click B uses the next free pair: Q/E, R/F, T/G, Y/H, U/J");
    ImGui::BulletText("M learns MIDI. Click M, then move a knob or fader. A badge such as 1:16 is the channel and CC (channels are 1-16), 1:PB is a pitch bend fader, and 'rel' marks an endless knob (right-click the slider > MIDI knob mode to change it). Esc, or clicking M again, cancels. Right-click M or the badge to unbind");
    ImGui::BulletText("CC 0 is the slider minimum and CC 127 is the maximum. A checkbox is off for 0-63 and on for 64-127. A note turns a checkbox on and off. A number follows a CC only. A colour or vector sets every channel to that value");
    ImGui::BulletText("A locked slider ignores MIDI. A fader still moves unlocked sliders while a text field is focused. Glide eases a MIDI move the same way it eases the wheel");
    ImGui::BulletText("View > MIDI picks a MIDI input, binds Play, Pause, Next, Prev and Record to buttons, and has an LED test row. Right-click a slider > Button bind learns Set to max, Set to min, Reset and Toggle lock on separate buttons (the lock button lights while locked). Refresh updates the list. None means nothing is open. If a port cannot be opened, the choice stays on None. The window also shows the most recent CC or note");
    ImGui::BulletText("Hold a bound key to move that slider. A full range takes about 3 seconds. Shift is 10x slower, Ctrl is 4x faster. Ctrl wins if both are held");
    ImGui::BulletText("Glide, in the Perform header, eases the picture toward the sliders. 0 is instant. Higher values catch up more slowly, and 100%% settles in about 2 seconds. Keys still ramp the target. MIDI sets that same target, so the picture eases the same way");
    ImGui::BulletText("A locked slider ignores its keys. Typing in a text field does not move sliders or finish a bind");
    ImGui::BulletText("W, A, S, and D are reserved for the camera. F1-F7, F11, F12, Space, and Escape are reserved too");
    ImGui::Separator();
    ImGui::TextUnformatted("Graph");
    ImGui::TextWrapped("Right-click the canvas to add a node.");
    ImGui::TextWrapped("Drag a pin to another pin to link them.");
    ImGui::TextWrapped("Click a node to switch to it. Cut is the default transition. Shift+click cuts.");
    ImGui::TextWrapped("Ctrl+click a node to break its links.");
    ImGui::TextWrapped("Middle-mouse drag pans the canvas. The mouse wheel zooms.");
    ImGui::TextWrapped("Transition settings, including Reload, are at the bottom of the Graph window.");

    ImGui::End();
    if (!open)
        g_performLayout.SetHelpVisible(false);
}

void RenderKeyboardMap() {
    if (!g_performLayout.KeyMapVisible())
        return;

    ImGui::SetNextWindowSize(ImVec2(320, 280), ImGuiCond_FirstUseEver);
    bool open = true;
    if (!ImGui::Begin("Keyboard Map", &open)) {
        ImGui::End();
        if (!open)
            g_performLayout.SetKeyMapVisible(false);
        return;
    }

    Effect* effect = FindEffectById(g_performLayout.ActiveNodeId());
    auto* shader = dynamic_cast<ShaderEffect*>(effect);
    if (shader == nullptr) {
        ImGui::TextWrapped("No shader selected.");
    } else {
        ImGui::TextWrapped("%s", shader->GetEffectName().c_str());
        const std::vector<KeybindRow> rows = shader->Keybinds().Rows(shader->id);
        const std::vector<MidiBindRow> midiRows = shader->MidiBinds().Rows(shader->id);
        if (rows.empty() && midiRows.empty()) {
            ImGui::TextDisabled("No keys bound.");
        } else {
            for (const KeybindRow& row : rows)
                ImGui::BulletText("%s    %s / %s", row.displayName.c_str(), KeyToken(row.down).c_str(), KeyToken(row.up).c_str());
        }
        if (!midiRows.empty()) {
            ImGui::Separator();
            ImGui::TextUnformatted("MIDI");
            for (const MidiBindRow& row : midiRows) {
                std::string what;
                if (row.hasCc)
                    what = FormatCcBadge(row.channel, row.cc);
                if (row.hasCc && MidiEncoderIsRelative(row.encoder))
                    what += " rel";
                if (row.hasBend) {
                    if (!what.empty())
                        what += "  ";
                    what += FormatBendBadge(row.bendChannel);
                }
                if (row.hasNote) {
                    if (!what.empty())
                        what += "  ";
                    what += FormatNoteBadge(row.noteChannel, row.note);
                }
                for (int index = 0; index < kMidiButtonActionCount; ++index) {
                    const MidiButtonBind& button = row.buttons[static_cast<size_t>(index)];
                    if (!button.has)
                        continue;
                    if (!what.empty())
                        what += "  ";
                    what += std::string(MidiButtonActionMark(static_cast<MidiButtonAction>(index))) + " " + FormatNoteBadge(button.channel, button.note);
                }
                ImGui::Bullet();
                ImGui::TextUnformatted((row.displayName + "    " + what).c_str());
            }
        }
    }

    ImGui::End();
    if (!open)
        g_performLayout.SetKeyMapVisible(false);
}

void RenderConsoleWindow() {
    ImGui::SetNextWindowSize(ImVec2(800, 200), ImGuiCond_FirstUseEver);
    ImGui::Begin("Console");
    if (ImGui::Button("Clear")) { g_consoleLog = ""; }
    ImGui::SameLine();
    if (ImGui::Button("Copy")) { ImGui::SetClipboardText(g_consoleLog.c_str()); }
    ImGui::Separator();
    ImGui::TextWrapped("%s", g_consoleLog.c_str());
    ImGui::End();
}

void RenderShadertoyWindow() {
    if (!g_showShadertoyWindow) return;

    ImGui::SetNextWindowSize(ImVec2(500, 200), ImGuiCond_FirstUseEver);
    ImGui::Begin("Shadertoy", &g_showShadertoyWindow);

    static char shadertoyIdBuffer[256] = "";

    ImGui::InputTextWithHint("API Key", "Enter your key", g_shadertoyApiKeyBuffer, sizeof(g_shadertoyApiKeyBuffer), ImGuiInputTextFlags_Password);
    ImGui::InputTextWithHint("ID/URL", "e.g., Ms2SD1 or full URL", shadertoyIdBuffer, sizeof(shadertoyIdBuffer));
    
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.7f, 0.2f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.3f, 0.8f, 0.3f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.2f, 0.6f, 0.2f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    if (ImGui::Button("Load", ImVec2(-1, 0))) { // Full width button
        std::string idOrUrl = shadertoyIdBuffer;
        if (!idOrUrl.empty()) {
            std::string shaderId = ShadertoyIntegration::ExtractId(idOrUrl);
            if (!shaderId.empty()) {
                g_consoleLog = "Fetching Shadertoy " + shaderId + "...";
                std::string fetchError;
                std::string passName;
                std::string apiKey = g_shadertoyApiKeyBuffer;
                std::string fetchedCode = ShadertoyIntegration::FetchCode(shaderId, apiKey, fetchError, &passName);

                if (!fetchedCode.empty()) {
                    auto newEffect = std::make_unique<ShaderEffect>("", SCR_WIDTH, SCR_HEIGHT, true);
                    newEffect->name = "Shadertoy - " + shaderId;
                    // The id and the Image pass stay on the node. This still compiles only that one pass.
                    newEffect->SetRemoteOrigin(shaderId, passName);
                    newEffect->LoadShaderFromSource(fetchedCode);
                    newEffect->Load();

                    const std::string& compileLog = newEffect->GetCompileErrorLog();
                    if (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos) {
                        g_consoleLog = "Shadertoy '" + shaderId + "' fetched, but compilation failed. Log:\n" + compileLog;
                    } else {
                        g_editor.SetText(newEffect->GetShaderSource());
                        ClearErrorMarkers();
                        g_scene.push_back(std::move(newEffect));                        g_consoleLog = "Shadertoy '" + shaderId + "' fetched and applied!";
                        g_showShadertoyWindow = false; // Close window on success
                    }
                } else {
                    g_consoleLog = fetchError;
                    if (g_consoleLog.empty()) {
                        g_consoleLog = "Failed to retrieve code for Shadertoy ID: " + shaderId + ". Check API key and ID.";
                    }
                }
            } else {
                g_consoleLog = "Invalid Shadertoy ID or URL format.";
            }
        } else {
            g_consoleLog = "Please enter a Shadertoy ID or URL.";
        }
    }
    ImGui::PopStyleColor(4);

    ImGui::End();
}

void RenderFpsMeter() {
    if (!g_showFpsMeter) return;
    ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
    const float PAD = 10.0f;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImVec2 work_pos = viewport->WorkPos; // Use work area to avoid menu-bar/task-bar, if any!
    ImVec2 work_size = viewport->WorkSize;
    ImVec2 window_pos, window_pos_pivot;
    // Sit left of the Perform panel (same width rule as RenderPerformPanel) so they never overlap.
    const float performWidth = g_performLayout.PerformVisible() ? PerformPanelWidth(work_size.x) : 0.0f;
    window_pos.x = work_pos.x + work_size.x - performWidth - PAD;
    window_pos.y = work_pos.y + PAD;
    window_pos_pivot.x = 1.0f;
    window_pos_pivot.y = 0.0f;
    ImGui::SetNextWindowPos(window_pos, ImGuiCond_Always, window_pos_pivot);
    ImGui::SetNextWindowBgAlpha(0.35f); // Transparent background
    if (ImGui::Begin("FPS Overlay", nullptr, window_flags)) {
        ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
    }
    ImGui::End();
}

void RenderCameraHelpText() {
    if (!g_cameraControlsEnabled) return;

    const float DISTANCE = 30.0f;
    ImVec2 window_pos = ImVec2(DISTANCE, DISTANCE);
    ImVec2 window_pos_pivot = ImVec2(0.0f, 0.0f);
    ImGui::SetNextWindowPos(window_pos, ImGuiCond_Always, window_pos_pivot);
    ImGui::SetNextWindowBgAlpha(0.35f); // Transparent background

    ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;

    if (ImGui::Begin("Camera Controls Help", NULL, window_flags)) {
        ImGui::Text("Camera & Light Controls");
        ImGui::Separator();
        ImGui::Text("Orbit Camera: Left-Click + Drag");
        ImGui::Text("Pan Camera: Right-Click + Drag");
        ImGui::Text("Zoom Camera: Scroll Wheel");
        ImGui::Text("Orbit Light: Ctrl + Left-Click + Drag");
    }
    ImGui::End();
}

enum class TransportIcon { Play, Pause, Stop };

// Fixed-size transport button. The active one is the full color; the others keep a darker shade.
static bool TransportIconButton(const char* id, bool selected, const ImVec4& color, TransportIcon icon) {
    const ImVec2 size(40.0f, 26.0f);
    const ImVec4 face = selected ? color : ImVec4(color.x * 0.38f, color.y * 0.38f, color.z * 0.38f, 1.0f);
    const ImVec4 hover = selected
        ? ImVec4(ImMin(color.x + 0.10f, 1.0f), ImMin(color.y + 0.10f, 1.0f), ImMin(color.z + 0.10f, 1.0f), 1.0f)
        : ImVec4(color.x * 0.55f, color.y * 0.55f, color.z * 0.55f, 1.0f);
    const ImVec4 held = ImVec4(color.x * 0.78f, color.y * 0.78f, color.z * 0.78f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, face);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, held);
    const bool pressed = ImGui::Button(id, size);
    ImGui::PopStyleColor(3);

    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    const ImU32 col = ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, selected ? 1.0f : 0.88f));
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (icon == TransportIcon::Play) {
        draw->AddTriangleFilled(ImVec2(c.x - 4.0f, c.y - 5.5f), ImVec2(c.x - 4.0f, c.y + 5.5f), ImVec2(c.x + 6.0f, c.y), col);
    } else if (icon == TransportIcon::Pause) {
        draw->AddRectFilled(ImVec2(c.x - 5.5f, c.y - 5.0f), ImVec2(c.x - 2.0f, c.y + 5.0f), col, 1.0f);
        draw->AddRectFilled(ImVec2(c.x + 2.0f, c.y - 5.0f), ImVec2(c.x + 5.5f, c.y + 5.0f), col, 1.0f);
    } else {
        draw->AddRectFilled(ImVec2(c.x - 4.5f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y + 4.5f), col, 1.5f);
    }
    return pressed;
}

static const ImVec4 kEqColorGreen(0.20f, 0.86f, 0.22f, 1.0f);
static const ImVec4 kEqColorYellow(0.95f, 0.85f, 0.15f, 1.0f);
static const ImVec4 kEqColorOrange(1.00f, 0.55f, 0.10f, 1.0f);
static const ImVec4 kEqColorRed(0.95f, 0.18f, 0.12f, 1.0f);
static const float kEqOrangeStopDb = 6.0f;
static const ImVec4 kEqOffGrab(0.38f, 0.38f, 0.38f, 1.0f);
static const ImVec4 kEqOffGrabActive(0.62f, 0.62f, 0.62f, 1.0f);

// -12..0 green to yellow, 0 yellow, 0..+6 yellow to orange, +6..+12 orange to red.
static ImVec4 EqDbColor(float db) {
    const float min_db = AudioSystem::kEqualizerMinDb;
    const float max_db = AudioSystem::kEqualizerMaxDb;
    db = ImClamp(db, min_db, max_db);
    if (db < 0.0f) {
        const float span = 0.0f - min_db;
        const float t = span > 0.0f ? (db - min_db) / span : 1.0f;
        return ImLerp(kEqColorGreen, kEqColorYellow, ImSaturate(t));
    }
    if (db < kEqOrangeStopDb) {
        return ImLerp(kEqColorYellow, kEqColorOrange, ImSaturate(db / kEqOrangeStopDb));
    }
    const float span = max_db - kEqOrangeStopDb;
    const float t = span > 0.0f ? (db - kEqOrangeStopDb) / span : 1.0f;
    return ImLerp(kEqColorOrange, kEqColorRed, ImSaturate(t));
}

static ImVec4 EqDbActiveColor(const ImVec4& color) {
    return ImLerp(color, ImVec4(1.0f, 1.0f, 1.0f, 1.0f), 0.22f);
}

static float EqCatmullRom(float p0, float p1, float p2, float p3, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

static ImVec2 EqCatmullRom(const ImVec2& p0, const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, float t) {
    return ImVec2(EqCatmullRom(p0.x, p1.x, p2.x, p3.x, t), EqCatmullRom(p0.y, p1.y, p2.y, p3.y, t));
}

// Thin bar inside the track from the 0 dB centre to the grab. Matches ImGui's vertical slider insets.
static void DrawEqLevelFill(const ImVec2& item_min, const ImVec2& item_max, float db, const ImVec4& color) {
    if (std::fabs(db) < 0.05f) {
        return;
    }
    const float grab_padding = 2.0f;
    const float frame_h = item_max.y - item_min.y;
    const float slider_sz = frame_h - grab_padding * 2.0f;
    if (slider_sz < 1.0f) {
        return;
    }
    const float grab_sz = ImMin(ImGui::GetStyle().GrabMinSize, slider_sz);
    const float usable_top = item_min.y + grab_padding + grab_sz * 0.5f;
    const float usable_bottom = item_max.y - grab_padding - grab_sz * 0.5f;
    const float min_db = AudioSystem::kEqualizerMinDb;
    const float max_db = AudioSystem::kEqualizerMaxDb;
    const float span = max_db - min_db;
    const float t = span > 0.0f ? ImSaturate((db - min_db) / span) : 0.5f;
    const float grab_pos = ImLerp(usable_top, usable_bottom, 1.0f - t);
    const float zero_pos = (usable_top + usable_bottom) * 0.5f;

    float y0 = db > 0.0f ? grab_pos + grab_sz * 0.5f : zero_pos;
    float y1 = db > 0.0f ? zero_pos : grab_pos - grab_sz * 0.5f;
    const float y_min = item_min.y + 1.0f;
    const float y_max = item_max.y - 1.0f;
    y0 = ImClamp(y0, y_min, y_max);
    y1 = ImClamp(y1, y_min, y_max);
    if (y1 - y0 < 1.0f) {
        return;
    }

    const float inner_l = item_min.x + grab_padding;
    const float inner_r = item_max.x - grab_padding;
    const float bar_w = ImMin(3.0f, ImMax(1.0f, inner_r - inner_l));
    const float mid_x = (item_min.x + item_max.x) * 0.5f;
    const ImVec2 fill_min(mid_x - bar_w * 0.5f, y0);
    const ImVec2 fill_max(mid_x + bar_w * 0.5f, y1);
    ImVec4 fill = color;
    fill.w = 0.40f;
    ImGui::GetWindowDrawList()->AddRectFilled(fill_min, fill_max, ImGui::GetColorU32(fill));
}

static void DrawEqResponseGraph(const ImVec2& panel_min, const ImVec2& panel_max, const float* center_x, const float* band_db, int band_count, float preamp_db, bool eq_on) {
    const float border_px = 1.0f;
    if (band_count < 2 || panel_max.x <= panel_min.x + border_px * 2.0f || panel_max.y <= panel_min.y + border_px * 2.0f) {
        return;
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    // One pixel of slack so the border's anti-aliased edge is not shaved off.
    ImGui::PushClipRect(ImVec2(panel_min.x - 1.0f, panel_min.y - 1.0f), ImVec2(panel_max.x + 1.0f, panel_max.y + 1.0f), true);

    const float panel_rounding = 2.0f;
    const ImU32 bg = ImGui::GetColorU32(ImVec4(0.03f, 0.07f, 0.03f, 1.0f));
    draw->AddRectFilled(panel_min, panel_max, bg, panel_rounding);

    // Lines sit inside the 1 px frame so the stroke stays visible on top.
    const ImVec2 inner_min(panel_min.x + border_px, panel_min.y + border_px);
    const ImVec2 inner_max(panel_max.x - border_px, panel_max.y - border_px);
    ImGui::PushClipRect(inner_min, inner_max, true);

    const ImU32 grid_col = eq_on ? IM_COL32(90, 150, 80, 80) : IM_COL32(150, 150, 150, 55);
    const float min_db = AudioSystem::kEqualizerMinDb;
    const float max_db = AudioSystem::kEqualizerMaxDb;
    const float db_span = max_db - min_db;
    const auto db_to_y = [&](float db) {
        const float t = db_span > 0.0f ? ImSaturate((db - min_db) / db_span) : 0.5f;
        return ImLerp(inner_max.y, inner_min.y, t);
    };

    const float zero_y = db_to_y(0.0f);
    draw->AddLine(ImVec2(inner_min.x, zero_y), ImVec2(inner_max.x, zero_y), grid_col, 1.0f);
    for (int i = 0; i < band_count; ++i) {
        const float x = center_x[i];
        draw->AddLine(ImVec2(x, inner_min.y), ImVec2(x, inner_max.y), grid_col, 1.0f);
    }

    ImVec4 preamp_color = eq_on ? EqDbColor(preamp_db) : ImVec4(0.55f, 0.55f, 0.55f, 1.0f);
    preamp_color.w = eq_on ? 0.35f : 0.28f;
    const float preamp_y = db_to_y(preamp_db);
    draw->AddLine(ImVec2(inner_min.x, preamp_y), ImVec2(inner_max.x, preamp_y), ImGui::GetColorU32(preamp_color), 1.0f);

    ImVec2 points[AudioSystem::kEqualizerBandCount];
    float dbs[AudioSystem::kEqualizerBandCount];
    for (int i = 0; i < band_count; ++i) {
        dbs[i] = band_db[i];
        points[i] = ImVec2(center_x[i], db_to_y(dbs[i]));
    }

    const int segments = 8;
    const ImU32 grey_curve = IM_COL32(170, 170, 170, 150);
    const auto stroke_curve = [&](float thickness, bool glow) {
        for (int span = 0; span < band_count - 1; ++span) {
            const int i0 = span > 0 ? span - 1 : 0;
            const int i3 = (span + 2 < band_count) ? span + 2 : band_count - 1;
            ImVec2 previous = points[span];
            for (int step = 1; step <= segments; ++step) {
                const float t = static_cast<float>(step) / static_cast<float>(segments);
                const ImVec2 next = EqCatmullRom(points[i0], points[span], points[span + 1], points[i3], t);
                const float mid_t = (static_cast<float>(step) - 0.5f) / static_cast<float>(segments);
                const float mid_db = EqCatmullRom(dbs[i0], dbs[span], dbs[span + 1], dbs[i3], mid_t);
                ImU32 col = grey_curve;
                if (eq_on) {
                    ImVec4 color = EqDbColor(mid_db);
                    if (glow) {
                        color.w = 0.25f;
                    } else {
                        color.x = ImMin(1.0f, color.x + 0.10f);
                        color.y = ImMin(1.0f, color.y + 0.10f);
                        color.z = ImMin(1.0f, color.z + 0.05f);
                    }
                    col = ImGui::GetColorU32(color);
                }
                draw->AddLine(previous, next, col, thickness);
                previous = next;
            }
        }
    };
    if (eq_on) {
        stroke_curve(6.5f, true);
    }
    stroke_curve(3.0f, false);

    ImGui::PopClipRect();
    const ImVec2 border_min(panel_min.x + border_px * 0.5f, panel_min.y + border_px * 0.5f);
    const ImVec2 border_max(panel_max.x - border_px * 0.5f, panel_max.y - border_px * 0.5f);
    const ImU32 border_col = ImGui::GetColorU32(eq_on ? ImVec4(0.25f, 0.45f, 0.25f, 1.0f) : ImVec4(0.42f, 0.42f, 0.42f, 1.0f));
    draw->AddRect(border_min, border_max, border_col, panel_rounding, 0, border_px);
    ImGui::PopClipRect();
}

// Small-caps card title with a short green tick on the left.
static void DrawCardTitle(const char* title) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float text_h = ImGui::GetTextLineHeight();
    const float tick_w = 3.0f;
    draw->AddRectFilled(ImVec2(p.x, p.y + 2.0f), ImVec2(p.x + tick_w, p.y + text_h - 1.0f), ImGui::GetColorU32(ImVec4(0.35f, 0.82f, 0.38f, 1.0f)), 1.0f);

    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    const ImU32 col = ImGui::GetColorU32(ImVec4(0.76f, 0.78f, 0.82f, 1.0f));
    float x = p.x + tick_w + 7.0f;
    for (const char* c = title; *c != '\0'; ++c) {
        char glyph[2] = {*c, '\0'};
        draw->AddText(font, size, ImVec2(x, p.y), col, glyph);
        x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, glyph).x + 1.15f;
    }
    ImGui::Dummy(ImVec2(ImMax(1.0f, x - p.x), text_h));
}

// slider_h is the fader travel. thin_labels switches the frequency captions to the small font.
// The band-area rect is measured once and shared by the curve and the sliders.
static void RenderGraphicEqualizer(float slider_h, bool thin_labels) {
    slider_h = ImMax(150.0f, slider_h);
    const float graph_h = 50.0f;
    const int band_count = AudioSystem::kEqualizerBandCount;
    const ImGuiStyle& style = ImGui::GetStyle();

    bool eq_on = g_audioSystem.IsEqualizerEnabled();
    const float on_w = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize("On").x;
    const float reset_w = ImGui::CalcTextSize("Reset").x + style.FramePadding.x * 2.0f;
    const float controls_w = on_w + style.ItemSpacing.x + reset_w;
    ImGui::AlignTextToFramePadding();
    DrawCardTitle("EQUALIZER");
    ImGui::SameLine();
    const float header_rest = ImGui::GetContentRegionAvail().x;
    if (header_rest > controls_w) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + header_rest - controls_w);
    }
    if (ImGui::Checkbox("On##Equalizer", &eq_on)) {
        g_audioSystem.SetEqualizerEnabled(eq_on);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset##Equalizer")) {
        g_audioSystem.ResetEqualizer();
    }

    const float avail = ImGui::GetContentRegionAvail().x;
    const float scale_w = ImMax(ImGui::CalcTextSize("+12").x, ImGui::CalcTextSize("-12").x);
    const float pre_w = 36.0f;
    const float divider_slot = 16.0f;
    const float bands_w = ImMax(1.0f, avail - scale_w - style.ItemSpacing.x - pre_w - divider_slot);
    const float col_w = bands_w / static_cast<float>(band_count);
    const float band_slider_w = ImMin(44.0f, ImMax(12.0f, col_w - 8.0f));

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float scale_x = origin.x;
    const float pre_x = scale_x + scale_w + style.ItemSpacing.x;
    const float bands_x = pre_x + pre_w + divider_slot;
    const float divider_x = pre_x + pre_w + divider_slot * 0.5f;
    float center_x[AudioSystem::kEqualizerBandCount];
    for (int i = 0; i < band_count; ++i) {
        center_x[i] = bands_x + (static_cast<float>(i) + 0.5f) * col_w;
    }
    const ImVec2 graph_min(bands_x, origin.y);
    const ImVec2 graph_max(bands_x + bands_w, origin.y + graph_h);
    ImGui::Dummy(ImVec2(avail, graph_h));
    const float slider_y = ImGui::GetCursorScreenPos().y;

    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.03f, 0.07f, 0.03f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.08f, 0.16f, 0.08f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.10f, 0.20f, 0.10f, 1.0f));

    float preamp_db = g_audioSystem.GetEqualizerPreampDb();
    const ImVec4 preamp_grab = eq_on ? EqDbColor(preamp_db) : kEqOffGrab;
    const ImVec4 preamp_grab_active = eq_on ? EqDbActiveColor(preamp_grab) : kEqOffGrabActive;
    ImGui::SetCursorScreenPos(ImVec2(pre_x, slider_y));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, preamp_grab);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, preamp_grab_active);
    if (ImGui::VSliderFloat("##EqPreamp", ImVec2(pre_w, slider_h), &preamp_db, AudioSystem::kEqualizerMinDb, AudioSystem::kEqualizerMaxDb, "")) {
        g_audioSystem.SetEqualizerPreampDb(preamp_db);
    }
    const ImVec2 preamp_rect_min = ImGui::GetItemRectMin();
    const ImVec2 preamp_rect_max = ImGui::GetItemRectMax();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Preamp: %+.1f dB", g_audioSystem.GetEqualizerPreampDb());
    }
    ImGui::PopStyleColor(2);
    if (eq_on) {
        DrawEqLevelFill(preamp_rect_min, preamp_rect_max, preamp_db, EqDbColor(preamp_db));
    }

    float band_db[AudioSystem::kEqualizerBandCount];
    for (int i = 0; i < band_count; ++i) {
        ImGui::PushID(i);
        band_db[i] = g_audioSystem.GetEqualizerBandDb(i);
        const ImVec4 band_grab = eq_on ? EqDbColor(band_db[i]) : kEqOffGrab;
        const ImVec4 band_grab_active = eq_on ? EqDbActiveColor(band_grab) : kEqOffGrabActive;
        ImGui::SetCursorScreenPos(ImVec2(center_x[i] - band_slider_w * 0.5f, slider_y));
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, band_grab);
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, band_grab_active);
        if (ImGui::VSliderFloat("##EqBand", ImVec2(band_slider_w, slider_h), &band_db[i], AudioSystem::kEqualizerMinDb, AudioSystem::kEqualizerMaxDb, "")) {
            g_audioSystem.SetEqualizerBandDb(i, band_db[i]);
        }
        const ImVec2 band_rect_min = ImGui::GetItemRectMin();
        const ImVec2 band_rect_max = ImGui::GetItemRectMax();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%.0f Hz: %+.1f dB", AudioSystem::kEqualizerBands[i].hz, g_audioSystem.GetEqualizerBandDb(i));
        }
        ImGui::PopStyleColor(2);
        if (eq_on) {
            DrawEqLevelFill(band_rect_min, band_rect_max, band_db[i], EqDbColor(band_db[i]));
        }
        ImGui::PopID();
    }
    ImGui::PopStyleColor(3);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 scale_col = ImGui::GetColorU32(ImVec4(0.55f, 0.86f, 0.40f, eq_on ? 1.0f : 0.45f));
    const float text_h = ImGui::GetTextLineHeight();
    draw->AddText(ImVec2(scale_x, slider_y), scale_col, "+12");
    draw->AddText(ImVec2(scale_x, slider_y + (slider_h - text_h) * 0.5f), scale_col, "0");
    draw->AddText(ImVec2(scale_x, slider_y + slider_h - text_h), scale_col, "-12");
    draw->AddLine(ImVec2(divider_x, slider_y + 2.0f), ImVec2(divider_x, slider_y + slider_h - 2.0f), IM_COL32(90, 110, 90, 140), 1.0f);

    if (g_audioSmallFont != nullptr) {
        ImGui::PushFont(g_audioSmallFont);
    }
    char pre_buf[32];
    snprintf(pre_buf, sizeof(pre_buf), "%+.1f", preamp_db);
    const float db_w = ImGui::CalcTextSize("dB").x;
    const float val_w = ImGui::CalcTextSize(pre_buf).x;
    const float read_x = pre_x + (pre_w - ImMax(db_w, val_w)) * 0.5f;
    const float read_y = graph_min.y + graph_h - ImGui::GetTextLineHeight() * 2.0f - 2.0f;
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(read_x + (ImMax(db_w, val_w) - db_w) * 0.5f, read_y), IM_COL32(140, 150, 140, 200), "dB");
    const ImVec4 pre_col = eq_on ? EqDbColor(preamp_db) : ImVec4(0.62f, 0.62f, 0.62f, 1.0f);
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(read_x + (ImMax(db_w, val_w) - val_w) * 0.5f, read_y + ImGui::GetTextLineHeight()), ImGui::GetColorU32(pre_col), pre_buf);
    if (g_audioSmallFont != nullptr) {
        ImGui::PopFont();
    }

    DrawEqResponseGraph(graph_min, graph_max, center_x, band_db, band_count, preamp_db, eq_on);

    const float label_y = slider_y + slider_h + style.ItemSpacing.y;
    const bool use_small = thin_labels && g_audioSmallFont != nullptr;
    if (use_small) {
        ImGui::PushFont(g_audioSmallFont);
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.62f, 0.90f, 0.48f, eq_on ? 1.0f : 0.45f));
    auto place_label = [&](const char* label, float center) {
        const float label_w = ImGui::CalcTextSize(label).x;
        ImGui::SetCursorScreenPos(ImVec2(center - label_w * 0.5f, label_y));
        ImGui::TextUnformatted(label);
    };
    place_label("Pre", pre_x + pre_w * 0.5f);
    for (int i = 0; i < band_count; ++i) {
        place_label(AudioSystem::kEqualizerBands[i].label, center_x[i]);
    }
    ImGui::PopStyleColor();
    if (use_small) {
        ImGui::PopFont();
    }
}

// Fixed hue across 20 Hz..20 kHz: magenta/red, through green/cyan, out to blue/violet.
static ImVec4 SpectrumHueColor(float freq_t, float value, float whiten) {
    float hue = freq_t * 0.80f + 0.92f;
    hue -= std::floor(hue);
    float r = 0.0f, g = 0.0f, b = 0.0f;
    ImGui::ColorConvertHSVtoRGB(hue, 0.90f, ImSaturate(value), r, g, b);
    const float w = ImSaturate(whiten);
    return ImVec4(r + (1.0f - r) * w, g + (1.0f - g) * w, b + (1.0f - b) * w, 1.0f);
}

// Bin 0 is DC and is never read. Positions below bin 1 fade up from silence so
// sub-bin bass bars don't all copy the same sample.
static float SpectrumBinMagnitude(const float* fft, int bin_count, float bin_pos) {
    if (fft == nullptr || bin_count < 2) {
        return 0.0f;
    }
    if (bin_pos <= 1.0f) {
        return fft[1] * ImSaturate(bin_pos);
    }
    const float last = static_cast<float>(bin_count - 1);
    if (bin_pos >= last) {
        return fft[bin_count - 1];
    }
    const int i0 = static_cast<int>(bin_pos);
    const float t = bin_pos - static_cast<float>(i0);
    return fft[i0] * (1.0f - t) + fft[i0 + 1] * t;
}

// Max magnitude of the bins inside [bin_lo, bin_hi]. Ranges narrower than one
// bin interpolate between neighbours instead of stair-stepping.
static float SpectrumBarMagnitude(const float* fft, int bin_count, float bin_lo, float bin_hi) {
    if (fft == nullptr || bin_count < 2 || !(bin_hi > bin_lo)) {
        return 0.0f;
    }
    const float mid = 0.5f * (bin_lo + bin_hi);
    if ((bin_hi - bin_lo) < 1.0f || bin_hi <= 1.0f) {
        return SpectrumBinMagnitude(fft, bin_count, mid);
    }
    int first = static_cast<int>(std::ceil(bin_lo));
    int last = static_cast<int>(std::floor(bin_hi));
    if (first < 1) {
        first = 1;
    }
    if (last >= bin_count) {
        last = bin_count - 1;
    }
    if (last < first) {
        return SpectrumBinMagnitude(fft, bin_count, ImMax(mid, 1.0f));
    }
    float mag = 0.0f;
    for (int i = first; i <= last; ++i) {
        if (fft[i] > mag) {
            mag = fft[i];
        }
    }
    return mag;
}

static void RenderSpectrumMonitor(float panel_width, float height) {
    static constexpr int kSpecBars = 64;
    static float levels[kSpecBars] = {};
    static float peaks[kSpecBars] = {};
    static float peak_vel[kSpecBars] = {};
    static float peak_hold[kSpecBars] = {};
    static uint64_t lastVisualGeneration = 0;
    const uint64_t visualGeneration = g_audioSystem.VisualGeneration();
    if (VisualGenerationChanged(lastVisualGeneration, visualGeneration)) {
        ResetSpectrumHistory(levels, peaks, peak_vel, peak_hold, kSpecBars);
        lastVisualGeneration = visualGeneration;
    }

    const float plot_h = ImMax(48.0f, height);
    ImGui::InvisibleButton("##SpectrumMonitor", ImVec2(ImMax(1.0f, panel_width), plot_h));
    const ImVec2 panel_min = ImGui::GetItemRectMin();
    const ImVec2 panel_max = ImGui::GetItemRectMax();
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;

    const float* fft = nullptr;
    int bin_count = 0;
    const auto& fft_data = g_audioSystem.GetFFTData();
    if (!fft_data.empty()) {
        fft = fft_data.data();
        bin_count = static_cast<int>(fft_data.size());
    }
    const ma_uint32 sample_rate_u = g_audioSystem.GetCurrentInputSampleRate();
    const float sample_rate = sample_rate_u > 0 ? static_cast<float>(sample_rate_u) : 48000.0f;
    const float bins_per_hz = static_cast<float>(AudioSystem::FFT_SIZE) / sample_rate;

    float dt = ImGui::GetIO().DeltaTime;
    if (!(dt > 0.0f)) {
        dt = 1.0f / 60.0f;
    }
    dt = ImMin(dt, 0.050f);
    const float release = 1.0f - std::exp(-dt / 0.180f);
    const float now = static_cast<float>(ImGui::GetTime());

    const float f_min = 20.0f;
    const float f_max = 20000.0f;
    const float log_min = std::log(f_min);
    const float log_span = std::log(f_max) - log_min;
    const auto hz_at = [&](float t) {
        return std::exp(log_min + log_span * ImSaturate(t));
    };

    float center_hz[kSpecBars];
    float bass_sum = 0.0f;
    int bass_n = 0;
    float max_level = 0.0f;
    for (int i = 0; i < kSpecBars; ++i) {
        const float f0 = hz_at(static_cast<float>(i) / static_cast<float>(kSpecBars));
        const float f1 = hz_at(static_cast<float>(i + 1) / static_cast<float>(kSpecBars));
        const float fc = hz_at((static_cast<float>(i) + 0.5f) / static_cast<float>(kSpecBars));
        center_hz[i] = fc;

        float mag = 0.0f;
        if (f0 < sample_rate * 0.5f) {
            const float bin_lo = f0 * bins_per_hz;
            const float bin_hi = ImMin(f1, sample_rate * 0.5f) * bins_per_hz;
            mag = SpectrumBarMagnitude(fft, bin_count, bin_lo, bin_hi);
        }
        if (!std::isfinite(mag) || mag < 0.0f) {
            mag = 0.0f;
        }
        const float tilt = (fc > 1000.0f) ? 3.0f * std::log2(fc / 1000.0f) : 0.0f;
        const float db = 20.0f * std::log10(mag / AudioSystem::BAND_REFERENCE + 1.0e-6f) + tilt;
        const float level = ImSaturate((db + 60.0f) / 60.0f);

        if (level >= levels[i]) {
            levels[i] = level;
        } else {
            levels[i] += (level - levels[i]) * release;
        }
        if (!std::isfinite(levels[i])) {
            levels[i] = 0.0f;
        }

        if (levels[i] >= peaks[i]) {
            peaks[i] = levels[i];
            peak_vel[i] = 0.0f;
            peak_hold[i] = 0.40f;
        } else if (peak_hold[i] > 0.0f) {
            peak_hold[i] = ImMax(0.0f, peak_hold[i] - dt);
        } else {
            peak_vel[i] += 3.4f * dt;
            peaks[i] -= peak_vel[i] * dt;
            if (peaks[i] <= levels[i]) {
                peaks[i] = levels[i];
                peak_vel[i] = 0.0f;
            }
        }

        if (fc <= 160.0f) {
            bass_sum += levels[i];
            ++bass_n;
        }
        if (levels[i] > max_level) {
            max_level = levels[i];
        }
    }
    const float bass = (bass_n > 0) ? bass_sum / static_cast<float>(bass_n) : 0.0f;

    if (panel_max.x <= panel_min.x + 4.0f || panel_max.y <= panel_min.y + 8.0f) {
        return;
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImGui::PushClipRect(ImVec2(panel_min.x - 4.0f, panel_min.y - 4.0f), ImVec2(panel_max.x + 4.0f, panel_max.y + 4.0f), true);

    const float panel_rounding = 2.0f;
    draw->AddRectFilled(panel_min, panel_max, ImGui::GetColorU32(ImVec4(0.03f, 0.07f, 0.03f, 1.0f)), panel_rounding);

    const float border_room = 1.0f;
    const ImVec2 inner_min(panel_min.x + border_room, panel_min.y + border_room);
    const ImVec2 inner_max(panel_max.x - border_room, panel_max.y - border_room);
    ImGui::PushClipRect(inner_min, inner_max, true);

    const float label_h = ImGui::GetTextLineHeight();
    const float plot_top = inner_min.y + label_h;
    const float plot_bot = inner_max.y;
    const float plot_left = inner_min.x;
    const float plot_right = inner_max.x;
    const bool plot_ok = (plot_bot > plot_top + 8.0f) && (plot_right > plot_left + 4.0f);

    int hover_bar = -1;
    if (plot_ok) {
        const float bar_area = (plot_bot - plot_top) * 0.74f;
        const float baseline = plot_top + bar_area;
        const float bar_span = ImMax(1.0f, bar_area - 2.0f);
        const float refl_span = ImMax(1.0f, plot_bot - baseline - 1.0f);
        const float slot = (plot_right - plot_left) / static_cast<float>(kSpecBars);
        const float bar_w = ImMax(1.0f, slot - 1.0f);
        const ImU32 grid_col = IM_COL32(80, 140, 70, 55);
        const ImU32 base_col = IM_COL32(130, 190, 110, 100);

        ImGui::PushClipRect(ImVec2(inner_min.x, plot_top), inner_max, true);

        const float grid_hz[] = {50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f};
        float grid_x[IM_ARRAYSIZE(grid_hz)];
        for (int g = 0; g < IM_ARRAYSIZE(grid_hz); ++g) {
            const float t = (std::log(grid_hz[g]) - log_min) / log_span;
            grid_x[g] = ImLerp(plot_left, plot_right, ImSaturate(t));
            draw->AddLine(ImVec2(grid_x[g], plot_top), ImVec2(grid_x[g], plot_bot), grid_col, 1.0f);
        }
        draw->AddLine(ImVec2(plot_left, baseline), ImVec2(plot_right, baseline), base_col, 1.0f);

        ImVec2 tops[kSpecBars];
        for (int i = 0; i < kSpecBars; ++i) {
            const float freq_t = (static_cast<float>(i) + 0.5f) / static_cast<float>(kSpecBars);
            const float cx = plot_left + (static_cast<float>(i) + 0.5f) * slot;
            const float x0 = cx - bar_w * 0.5f;
            const float x1 = cx + bar_w * 0.5f;
            const float y_top = baseline - levels[i] * bar_span;
            tops[i] = ImVec2(cx, y_top);

            const ImVec4 top_col = SpectrumHueColor(freq_t, 0.62f + 0.38f * levels[i], levels[i] * levels[i] * 0.80f);
            const ImVec4 bot_col = SpectrumHueColor(freq_t, 0.18f + 0.12f * levels[i], 0.0f);

            if (levels[i] > 0.01f) {
                ImVec4 glow = top_col;
                glow.w = 0.15f;
                draw->AddRectFilled(ImVec2(x0 - 1.5f, y_top), ImVec2(x1 + 1.5f, baseline), ImGui::GetColorU32(glow));
                if (levels[i] >= 0.80f) {
                    const float hot = (levels[i] - 0.80f) / 0.20f;
                    ImVec4 hot_glow = top_col;
                    hot_glow.w = 0.15f + hot * 0.12f;
                    const float extra = 3.0f + hot * 7.0f;
                    draw->AddRectFilled(ImVec2(x0 - 3.0f, y_top - extra), ImVec2(x1 + 3.0f, y_top + 4.0f), ImGui::GetColorU32(hot_glow));
                }
                draw->AddRectFilledMultiColor(
                    ImVec2(x0, y_top), ImVec2(x1, baseline),
                    ImGui::GetColorU32(top_col), ImGui::GetColorU32(top_col),
                    ImGui::GetColorU32(bot_col), ImGui::GetColorU32(bot_col));

                ImVec4 refl_top = bot_col;
                refl_top.w = 0.25f;
                ImVec4 refl_bot = bot_col;
                refl_bot.w = 0.0f;
                const float refl_h = levels[i] * refl_span;
                draw->AddRectFilledMultiColor(
                    ImVec2(x0, baseline + 1.0f), ImVec2(x1, baseline + 1.0f + refl_h),
                    ImGui::GetColorU32(refl_top), ImGui::GetColorU32(refl_top),
                    ImGui::GetColorU32(refl_bot), ImGui::GetColorU32(refl_bot));
            }

            if (peaks[i] > 0.02f) {
                const float peak_y = baseline - peaks[i] * bar_span;
                ImVec4 cap = SpectrumHueColor(freq_t, 1.0f, 0.75f);
                ImVec4 cap_glow = cap;
                cap_glow.w = 0.30f;
                draw->AddLine(ImVec2(x0 - 0.5f, peak_y), ImVec2(x1 + 0.5f, peak_y), ImGui::GetColorU32(cap_glow), 5.0f);
                draw->AddLine(ImVec2(x0, peak_y), ImVec2(x1, peak_y), ImGui::GetColorU32(cap), 2.0f);
            }
        }

        if (max_level > 0.02f) {
            const auto stroke_curve = [&](float thickness, float alpha, float whiten) {
                const int steps = 4;
                for (int span = 0; span < kSpecBars - 1; ++span) {
                    const int i0 = span > 0 ? span - 1 : 0;
                    const int i3 = (span + 2 < kSpecBars) ? span + 2 : kSpecBars - 1;
                    ImVec2 previous = tops[span];
                    for (int step = 1; step <= steps; ++step) {
                        const float t = static_cast<float>(step) / static_cast<float>(steps);
                        const ImVec2 next = EqCatmullRom(tops[i0], tops[span], tops[span + 1], tops[i3], t);
                        const float mid_t = (static_cast<float>(step) - 0.5f) / static_cast<float>(steps);
                        const float mid_level = ImSaturate(EqCatmullRom(levels[i0], levels[span], levels[span + 1], levels[i3], mid_t));
                        if (mid_level < 0.02f) {
                            previous = next;
                            continue;
                        }
                        const float freq_t = ImSaturate((static_cast<float>(span) + mid_t) / static_cast<float>(kSpecBars - 1));
                        ImVec4 color = SpectrumHueColor(freq_t, 0.70f + 0.30f * mid_level, whiten);
                        color.x = ImMin(1.0f, color.x + 0.08f);
                        color.y = ImMin(1.0f, color.y + 0.08f);
                        color.z = ImMin(1.0f, color.z + 0.04f);
                        color.w = alpha * (0.35f + 0.65f * mid_level);
                        draw->AddLine(previous, next, ImGui::GetColorU32(color), thickness);
                        previous = next;
                    }
                }
            };

            stroke_curve(6.5f, 0.22f, 0.0f);
            stroke_curve(3.0f, 1.0f, 0.28f);
        }

        ImGui::PopClipRect();

        const char* grid_text[] = {"50", "100", "200", "500", "1k", "2k", "5k", "10k"};
        const ImU32 label_col = IM_COL32(150, 190, 140, 170);
        for (int g = 0; g < IM_ARRAYSIZE(grid_text); ++g) {
            const ImVec2 text_sz = ImGui::CalcTextSize(grid_text[g]);
            const float tx = ImClamp(grid_x[g] - text_sz.x * 0.5f, inner_min.x, ImMax(inner_min.x, inner_max.x - text_sz.x));
            draw->AddText(ImVec2(tx, inner_min.y), label_col, grid_text[g]);
        }

        if (hovered && slot > 0.0f) {
            hover_bar = static_cast<int>((mouse.x - plot_left) / slot);
            hover_bar = ImClamp(hover_bar, 0, kSpecBars - 1);
        }
    }

    ImGui::PopClipRect();

    const float wobble = 0.82f + 0.18f * std::sin(now * 3.5f);
    const float breath = bass * wobble;
    const float border_px = 1.0f + breath * 2.2f;
    const ImVec2 border_min(panel_min.x + border_px * 0.5f, panel_min.y + border_px * 0.5f);
    const ImVec2 border_max(panel_max.x - border_px * 0.5f, panel_max.y - border_px * 0.5f);
    const ImU32 border_col = ImGui::GetColorU32(ImLerp(ImVec4(0.25f, 0.45f, 0.25f, 1.0f), ImVec4(0.75f, 1.0f, 0.70f, 1.0f), ImSaturate(breath)));
    draw->AddRect(border_min, border_max, border_col, panel_rounding, 0, border_px);

    ImGui::PopClipRect();

    if (hover_bar >= 0) {
        const float hz = center_hz[hover_bar];
        const float shown_db = -60.0f + levels[hover_bar] * 60.0f;
        if (hz >= 1000.0f) {
            ImGui::SetTooltip("%.2f kHz   %+.1f dB", hz / 1000.0f, shown_db);
        } else {
            ImGui::SetTooltip("%.0f Hz   %+.1f dB", hz, shown_db);
        }
    }
}

// MM:SS, or H:MM:SS once the file runs past an hour. Truncates, matching a player clock.
static void FormatPlaybackClock(char* buf, size_t buf_size, float seconds) {
    if (!(seconds > 0.0f)) {
        seconds = 0.0f;
    }
    int whole = static_cast<int>(seconds);
    const int hours = whole / 3600;
    whole %= 3600;
    const int minutes = whole / 60;
    const int secs = whole % 60;
    if (hours > 0) {
        snprintf(buf, buf_size, "%d:%02d:%02d", hours, minutes, secs);
    } else {
        snprintf(buf, buf_size, "%02d:%02d", minutes, secs);
    }
}

static const char* AudioFileBasename(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        return "";
    }
    const char* base = path;
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    return base;
}

enum class AudioWindowLayout { Thin, Stacked, Wide };

// 20 px of hysteresis so a scrollbar appearing at the breakpoint cannot flip the layout.
static AudioWindowLayout AudioWindowLayoutFor(float width) {
    static AudioWindowLayout mode = AudioWindowLayout::Stacked;
    switch (mode) {
    case AudioWindowLayout::Wide:
        if (width < 1060.0f) {
            mode = (width < 460.0f) ? AudioWindowLayout::Thin : AudioWindowLayout::Stacked;
        }
        break;
    case AudioWindowLayout::Thin:
        if (width >= 500.0f) {
            mode = (width >= 1120.0f) ? AudioWindowLayout::Wide : AudioWindowLayout::Stacked;
        }
        break;
    case AudioWindowLayout::Stacked:
        if (width < 480.0f) {
            mode = AudioWindowLayout::Thin;
        } else if (width >= 1100.0f) {
            mode = AudioWindowLayout::Wide;
        }
        break;
    }
    return mode;
}

static void BeginAudioCard(const char* id, const ImVec2& size, bool auto_height) {
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 9.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.34f, 0.35f, 0.38f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.11f, 0.13f, 1.0f));
    ImGuiChildFlags child_flags = ImGuiChildFlags_Border;
    if (auto_height) {
        child_flags |= ImGuiChildFlags_AutoResizeY;
    }
    const ImGuiWindowFlags window_flags = auto_height ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None;
    ImGui::BeginChild(id, size, child_flags, window_flags);
}

static float EndAudioCard() {
    ImGui::EndChild();
    const float height = ImGui::GetItemRectSize().y;
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    return height;
}

// Header, 50 px graph, and the frequency captions sit around the faders.
// outer_h is the card's outer height. The extra pixels keep the auto card from growing a scrollbar.
static float EqualizerSliderHeightForOuter(float outer_h, bool thin_labels) {
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float label_h = (thin_labels && g_audioSmallFont != nullptr) ? g_audioSmallFont->FontSize : ImGui::GetTextLineHeight();
    const float chrome = 9.0f * 2.0f + ImGui::GetFrameHeight() + spacing * 3.0f + 50.0f + label_h + 8.0f;
    return ImMax(150.0f, outer_h - chrome);
}

static float EqualizerSliderHeightFromInner(float inner_h, bool thin_labels) {
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float label_h = (thin_labels && g_audioSmallFont != nullptr) ? g_audioSmallFont->FontSize : ImGui::GetTextLineHeight();
    const float chrome = ImGui::GetFrameHeight() + spacing * 3.0f + 50.0f + label_h + 6.0f;
    return ImMax(150.0f, inner_h - chrome);
}

static float SourceSegmentWidth() {
    const float label = ImMax(ImGui::CalcTextSize("Microphone").x, ImGui::CalcTextSize("Audio File").x);
    return ImFloor(label + 28.0f);
}

static bool DrawSourceSegment(const char* id, const char* label, bool selected, bool left, float width) {
    const float height = ImGui::GetFrameHeight();
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(width, height));
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();

    ImVec4 fill = selected ? ImVec4(0.16f, 0.48f, 0.24f, 1.0f) : ImVec4(0.14f, 0.15f, 0.17f, 1.0f);
    if (held) {
        fill = selected ? ImVec4(0.12f, 0.36f, 0.18f, 1.0f) : ImVec4(0.18f, 0.19f, 0.22f, 1.0f);
    } else if (hovered) {
        fill = selected ? ImVec4(0.22f, 0.58f, 0.32f, 1.0f) : ImVec4(0.22f, 0.24f, 0.27f, 1.0f);
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float rounding = 5.0f;
    const ImDrawFlags corners = left ? ImDrawFlags_RoundCornersLeft : ImDrawFlags_RoundCornersRight;
    draw->AddRectFilled(a, b, ImGui::GetColorU32(fill), rounding, corners);
    draw->AddRect(a, b, ImGui::GetColorU32(ImVec4(0.32f, 0.38f, 0.34f, 1.0f)), rounding, corners, 1.0f);

    const ImVec2 label_size = ImGui::CalcTextSize(label);
    const float center_x = (a.x + b.x) * 0.5f;
    const float center_y = (a.y + b.y) * 0.5f;
    const float text_x = center_x - label_size.x * 0.5f;
    const ImU32 text_col = selected ? IM_COL32(236, 248, 236, 255) : IM_COL32(176, 182, 188, 255);
    draw->AddText(ImVec2(text_x, center_y - label_size.y * 0.5f), text_col, label);
    if (selected) {
        draw->AddCircleFilled(ImVec2(text_x - 8.0f, center_y), 3.0f, IM_COL32(214, 245, 206, 255));
    }
    return pressed;
}

static void DrawSourceToggle(bool show_label) {
    if (show_label) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Source");
        ImGui::SameLine(0.0f, 8.0f);
    }
    const float half = SourceSegmentWidth();
    const auto current = g_audioSystem.GetCurrentAudioSource();
    if (DrawSourceSegment("##SrcMic", "Microphone", current == AudioSystem::AudioSource::Microphone, true, half)) {
        if (current != AudioSystem::AudioSource::Microphone
            && !refuseRecordingChange(RecordingSession::ChangeKind::Source)) {
            g_audioSystem.SetCurrentAudioSource(AudioSystem::AudioSource::Microphone);
        }
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (DrawSourceSegment("##SrcFile", "Audio File", current == AudioSystem::AudioSource::AudioFile, false, half)) {
        if (current != AudioSystem::AudioSource::AudioFile
            && !refuseRecordingChange(RecordingSession::ChangeKind::Source)) {
            g_audioSystem.SetCurrentAudioSource(AudioSystem::AudioSource::AudioFile);
        }
    }
}

static float SourceToggleWidth(bool show_label) {
    float width = SourceSegmentWidth() * 2.0f;
    if (show_label) {
        width += ImGui::CalcTextSize("Source").x + 8.0f;
    }
    return width;
}

static void RenderAudioLinkRow(float content_w, bool thin) {
    const float content_x = ImGui::GetCursorPosX();
    const bool show_label = !thin;
    const float group_w = SourceToggleWidth(show_label);

    ImGui::Checkbox("Audio Link", &g_enableAudioLink);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Feeds audio into shaders (iAudioBands / iAudioAmp)");
    }

    const float checkbox_w = ImGui::GetItemRectSize().x;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const bool fits = checkbox_w + gap + group_w <= content_w;
    if (fits) {
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::SetCursorPosX(content_x + content_w - group_w);
    } else {
        ImGui::SetCursorPosX(content_x + ImMax(0.0f, content_w - group_w));
    }
    DrawSourceToggle(show_label);
}

// Drag anywhere on the track. While the button is active the knob follows the mouse
// so it does not wait a frame for GetPlaybackProgress().
static void DrawSeekTimeline(float width, float progress, float duration, bool with_times) {
    char elapsed[16];
    char total[16];
    const float safe_duration = duration > 0.0f ? duration : 0.0f;
    FormatPlaybackClock(elapsed, sizeof(elapsed), ImSaturate(progress) * safe_duration);
    FormatPlaybackClock(total, sizeof(total), safe_duration);

    const float row_y = ImGui::GetCursorPosY();
    const float text_h = ImGui::GetTextLineHeight();
    const float widget_h = 26.0f;
    const float gap = 8.0f;
    const ImVec4 time_color(0.78f, 0.86f, 0.76f, 1.0f);
    float track_w = ImMax(1.0f, width);
    if (with_times) {
        const float elapsed_w = ImMax(ImGui::CalcTextSize(elapsed).x, ImGui::CalcTextSize("00:00").x);
        const float total_w = ImMax(ImGui::CalcTextSize(total).x, ImGui::CalcTextSize("00:00").x);
        track_w = ImMax(1.0f, width - elapsed_w - total_w - gap * 2.0f);

        ImGui::SetCursorPosY(row_y + (widget_h - text_h) * 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, time_color);
        const float elapsed_x = ImGui::GetCursorPosX();
        ImGui::TextUnformatted(elapsed);
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::SetCursorPosX(elapsed_x + elapsed_w + gap);
        ImGui::SetCursorPosY(row_y);
    }

    ImGui::InvisibleButton("##Seek", ImVec2(track_w, widget_h));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    const ImVec2 a = ImGui::GetItemRectMin();
    const ImVec2 b = ImGui::GetItemRectMax();
    const float span = ImMax(1.0f, b.x - a.x);
    const float mouse_t = ImSaturate((ImGui::GetIO().MousePos.x - a.x) / span);
    float t = ImSaturate(progress);
    if (active && safe_duration > 0.0f) {
        t = mouse_t;
        g_audioSystem.SetPlaybackProgress(t);
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float cy = (a.y + b.y) * 0.5f;
    const float track_h = 6.0f;
    const ImVec2 track_min(a.x, cy - track_h * 0.5f);
    const ImVec2 track_max(b.x, cy + track_h * 0.5f);
    draw->AddRectFilled(track_min, track_max, IM_COL32(24, 28, 26, 255), 3.0f);
    const float head_x = ImLerp(a.x, b.x, t);
    if (head_x > a.x + 1.0f) {
        const ImDrawFlags fill_corners = (t > 0.995f) ? ImDrawFlags_RoundCornersAll : ImDrawFlags_RoundCornersLeft;
        draw->AddRectFilled(track_min, ImVec2(head_x, track_max.y), IM_COL32(72, 186, 86, 255), 3.0f, fill_corners);
    }
    const float knob_r = (hovered || active) ? 7.0f : 5.5f;
    const ImVec2 knob(head_x, cy);
    draw->AddCircleFilled(knob, knob_r, IM_COL32(230, 250, 230, 255));
    draw->AddCircle(knob, knob_r, IM_COL32(64, 190, 78, 255), 0, 2.0f);

    if ((hovered || active) && safe_duration > 0.0f) {
        char tip[16];
        FormatPlaybackClock(tip, sizeof(tip), mouse_t * safe_duration);
        ImGui::SetTooltip("%s", tip);
    }

    if (with_times) {
        ImGui::SameLine(0.0f, gap);
        ImGui::SetCursorPosY(row_y + (widget_h - text_h) * 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, time_color);
        ImGui::TextUnformatted(total);
        ImGui::PopStyleColor();
    }
}

static void RenderTransportRow(bool thin) {
    const float progress = g_audioSystem.GetPlaybackProgress();
    const float duration = g_audioSystem.GetPlaybackDuration();
    const auto transport = g_audioSystem.GetTransportState();
    const float row_y = ImGui::GetCursorPosY();
    const ImVec4 play_color(0.20f, 0.70f, 0.20f, 1.0f);
    const ImVec4 pause_color(0.90f, 0.48f, 0.08f, 1.0f);
    const ImVec4 stop_color(0.80f, 0.20f, 0.20f, 1.0f);

    if (TransportIconButton("##Play", transport == AudioSystem::TransportState::Playing, play_color, TransportIcon::Play)) {
        g_audioSystem.Play();
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (TransportIconButton("##Pause", transport == AudioSystem::TransportState::Paused, pause_color, TransportIcon::Pause)) {
        g_audioSystem.Pause();
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (TransportIconButton("##Stop", transport == AudioSystem::TransportState::Stopped, stop_color, TransportIcon::Stop)) {
        const bool microphoneTake = g_recordingSession.active()
            && g_recordingSession.frozen().producer == RecordingSession::ProducerKind::MicrophoneCallback;
        if (microphoneTake)
            refuseRecordingChange(RecordingSession::ChangeKind::Device);
        else
            g_audioSystem.Stop();
    }

    char elapsed[16];
    char total[16];
    const float safe_duration = duration > 0.0f ? duration : 0.0f;
    FormatPlaybackClock(elapsed, sizeof(elapsed), ImSaturate(progress) * safe_duration);
    FormatPlaybackClock(total, sizeof(total), safe_duration);

    const float stop_right = ImGui::GetItemRectMax().x;
    const float content_right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float rest = content_right - stop_right - 12.0f;
    const float elapsed_w = ImMax(ImGui::CalcTextSize(elapsed).x, ImGui::CalcTextSize("00:00").x);
    const float total_w = ImMax(ImGui::CalcTextSize(total).x, ImGui::CalcTextSize("00:00").x);
    const bool inline_timeline = !thin && rest >= elapsed_w + total_w + 16.0f + 48.0f;

    if (inline_timeline) {
        ImGui::SameLine(0.0f, 12.0f);
        DrawSeekTimeline(ImGui::GetContentRegionAvail().x, progress, duration, true);
        return;
    }

    char clock[40];
    snprintf(clock, sizeof(clock), "%s / %s", elapsed, total);
    const float clock_w = ImGui::CalcTextSize(clock).x;
    const float room = content_right - stop_right - 8.0f;
    if (room >= clock_w) {
        ImGui::SameLine(0.0f, 8.0f);
        const float shift = room - clock_w;
        if (shift > 0.0f) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + shift);
        }
        const float text_h = ImGui::GetTextLineHeight();
        ImGui::SetCursorPosY(row_y + (26.0f - text_h) * 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.78f, 0.86f, 0.76f, 1.0f));
        ImGui::TextUnformatted(clock);
        ImGui::PopStyleColor();
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.78f, 0.86f, 0.76f, 1.0f));
        ImGui::TextUnformatted(clock);
        ImGui::PopStyleColor();
    }
    DrawSeekTimeline(ImGui::GetContentRegionAvail().x, progress, duration, false);
}

static void RenderNowPlayingBody(bool thin) {
    DrawCardTitle("NOW PLAYING");

    if (g_audioSystem.GetCurrentAudioSource() == AudioSystem::AudioSource::Microphone) {
        ImGui::TextDisabled("Input Device");
        const auto& devices = g_audioSystem.GetCaptureDeviceGUINames();
        const auto& deviceIds = g_audioSystem.GetCaptureDeviceSelectableLabels();
        if (devices.empty()) {
            ImGui::TextUnformatted("No capture devices found.");
            return;
        }
        const int selectedDeviceIndex = g_audioSystem.GetSelectedCaptureDeviceIndex();
        const char* preview = (selectedDeviceIndex >= 0 && (size_t)selectedDeviceIndex < devices.size()) ? devices[selectedDeviceIndex] : "None";
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::BeginCombo("##InputDevice", preview)) {
            for (size_t i = 0; i < devices.size(); ++i) {
                const bool is_selected = (selectedDeviceIndex == (int)i);
                const char* rowLabel = (i < deviceIds.size() && deviceIds[i] != nullptr) ? deviceIds[i] : devices[i];
                if (ImGui::Selectable(rowLabel, is_selected)) {
                    if (selectedDeviceIndex != (int)i
                        && !refuseRecordingChange(RecordingSession::ChangeKind::Device)) {
                        g_audioSystem.SetSelectedCaptureDeviceIndex(static_cast<int>(i));
                        g_audioSystem.InitializeAndStartSelectedCaptureDevice();
                    }
                }
                if (is_selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        return;
    }

    const LoadedMediaView loadedMedia = g_audioSystem.GetLoadedMedia();
    const NowPlayingText nowPlaying = DescribeNowPlaying(loadedMedia, g_audioSystem.GetAudioFilePathBuffer());
    const bool has_name = nowPlaying.hasTitle;
    const char* title = nowPlaying.title.c_str();
    const bool loaded = loadedMedia.loaded;
    const std::string& error = g_audioSystem.GetLastError();
    const bool failed = !loaded && !error.empty();
    const char* status = loaded ? "Loaded" : (failed ? "Error" : "Not Loaded");

    const float text_h = ImGui::GetTextLineHeight();
    const ImVec2 status_size = ImGui::CalcTextSize(status);
    const float pill_h = text_h + 8.0f;
    const float pill_w = status_size.x + 24.0f;
    const float title_h = (g_audioTitleFont != nullptr) ? g_audioTitleFont->FontSize : text_h;
    const float line_h = ImMax(title_h, pill_h);
    const float row_w = ImMax(1.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 row = ImGui::GetCursorScreenPos();
    const float name_w = ImMax(0.0f, row_w - pill_w - 8.0f);

    if (g_audioTitleFont != nullptr) {
        ImGui::PushFont(g_audioTitleFont);
    }
    ImGui::PushStyleColor(ImGuiCol_Text, has_name ? ImVec4(0.96f, 0.97f, 0.96f, 1.0f) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const float title_y = row.y + (line_h - title_h) * 0.5f;
    ImGui::RenderTextEllipsis(
        ImGui::GetWindowDrawList(),
        ImVec2(row.x, title_y),
        ImVec2(row.x + name_w, title_y + title_h),
        row.x + name_w,
        row.x + name_w,
        title,
        nullptr,
        nullptr);
    ImGui::PopStyleColor();
    if (g_audioTitleFont != nullptr) {
        ImGui::PopFont();
    }

    ImVec4 pill_fill(0.16f, 0.16f, 0.18f, 1.0f);
    ImVec4 pill_border(0.42f, 0.42f, 0.46f, 1.0f);
    ImVec4 pill_text(0.70f, 0.70f, 0.74f, 1.0f);
    ImVec4 pill_dot(0.55f, 0.55f, 0.58f, 1.0f);
    if (loaded) {
        pill_fill = ImVec4(0.08f, 0.24f, 0.12f, 1.0f);
        pill_border = ImVec4(0.35f, 0.75f, 0.40f, 1.0f);
        pill_text = ImVec4(0.78f, 0.95f, 0.78f, 1.0f);
        pill_dot = ImVec4(0.45f, 0.90f, 0.50f, 1.0f);
    } else if (failed) {
        pill_fill = ImVec4(0.30f, 0.09f, 0.09f, 1.0f);
        pill_border = ImVec4(0.85f, 0.28f, 0.24f, 1.0f);
        pill_text = ImVec4(0.98f, 0.76f, 0.72f, 1.0f);
        pill_dot = ImVec4(0.95f, 0.35f, 0.30f, 1.0f);
    }
    const float pill_y = row.y + (line_h - pill_h) * 0.5f;
    const ImVec2 pill_min(row.x + row_w - pill_w, pill_y);
    const ImVec2 pill_max(pill_min.x + pill_w, pill_y + pill_h);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float pill_rounding = pill_h * 0.5f;
    draw->AddRectFilled(pill_min, pill_max, ImGui::GetColorU32(pill_fill), pill_rounding);
    draw->AddRect(pill_min, pill_max, ImGui::GetColorU32(pill_border), pill_rounding, 0, 1.0f);
    const float pill_cy = (pill_min.y + pill_max.y) * 0.5f;
    draw->AddCircleFilled(ImVec2(pill_min.x + 9.0f, pill_cy), 3.0f, ImGui::GetColorU32(pill_dot));
    draw->AddText(ImVec2(pill_min.x + 16.0f, pill_cy - status_size.y * 0.5f), ImGui::GetColorU32(pill_text), status);
    if (failed && ImGui::IsMouseHoveringRect(pill_min, pill_max)) {
        ImGui::SetTooltip("%s", error.c_str());
    }
    ImGui::Dummy(ImVec2(row_w, line_h));

    if (!error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
        ImGui::TextWrapped("%s", error.c_str());
        ImGui::PopStyleColor();
    }
    if (nowPlaying.draftDiffers) {
        const char* draftBase = AudioFileBasename(g_audioSystem.GetAudioFilePathBuffer());
        if (draftBase[0] != '\0') {
            ImGui::TextDisabled("%s (not loaded)", draftBase);
        } else {
            ImGui::TextDisabled("(not loaded)");
        }
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    char* audioFilePath = g_audioSystem.GetAudioFilePathBuffer();
    const float browse_w = ImFloor(ImGui::CalcTextSize("Browse").x + style.FramePadding.x * 2.0f);
    const float load_w = ImFloor(ImGui::CalcTextSize("Load").x + style.FramePadding.x * 2.0f);
    const float path_row_w = ImGui::GetContentRegionAvail().x;
    const float path_w = path_row_w - browse_w - load_w - style.ItemSpacing.x * 2.0f;
    const bool one_row = path_w >= 24.0f;

    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.66f, 0.68f, 0.70f, 1.0f));
    ImGui::SetNextItemWidth(one_row ? path_w : -1.0f);
    ImGui::InputText("##AudioFilePath", audioFilePath, AUDIO_FILE_PATH_BUFFER_SIZE);
    ImGui::PopStyleColor();
    if (one_row) {
        ImGui::SameLine();
    }
    if (ImGui::Button("Browse##AudioFile", ImVec2(browse_w, 0.0f))) {
        ImGuiFileDialog::Instance()->OpenDialog("ChooseAudioFileDlgKey", "Choose Audio File", ".mp3,.wav", IGFD::FileDialogConfig{".", "", "", 1, nullptr, ImGuiFileDialogFlags_None, {}, 250.0f, {}});
    }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.7f, 0.2f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.3f, 0.8f, 0.3f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.2f, 0.6f, 0.2f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    if (ImGui::Button("Load##AudioFile", ImVec2(load_w, 0.0f))) {
        if (!refuseRecordingChange(RecordingSession::ChangeKind::File))
            g_audioSystem.LoadWavFile(audioFilePath);
    }
    ImGui::PopStyleColor(4);

    if (loaded) {
        RenderTransportRow(thin);
    }
}

static ImVec4 LevelSegmentColor(float t) {
    t = ImSaturate(t);
    if (t < 0.62f) {
        return kEqColorGreen;
    }
    if (t < 0.82f) {
        return ImLerp(kEqColorGreen, kEqColorYellow, (t - 0.62f) / 0.20f);
    }
    return ImLerp(kEqColorYellow, kEqColorRed, (t - 0.82f) / 0.18f);
}

static void RenderLevelMeter(float width) {
    static float peak = 0.0f;
    float amp = g_audioSystem.GetCurrentAmplitude();
    if (!(amp >= 0.0f)) {
        amp = 0.0f;
    }
    const float shown = ImSaturate(amp);
    float dt = ImGui::GetIO().DeltaTime;
    if (dt < 0.0f) {
        dt = 0.0f;
    }
    if (dt > 0.05f) {
        dt = 0.05f;
    }
    if (shown >= peak) {
        peak = shown;
    } else {
        peak = ImMax(0.0f, peak - dt * 0.18f);
    }

    const float db = (amp <= 1.0e-6f) ? -60.0f : ImMax(-60.0f, 20.0f * std::log10(amp));
    char readout[48];
    snprintf(readout, sizeof(readout), "%.0f%%  %+.1f dB", amp * 100.0f, db);

    const float label_w = ImGui::CalcTextSize("Level").x;
    const float read_w = ImMax(ImGui::CalcTextSize(readout).x, ImGui::CalcTextSize("000%  -00.0 dB").x);
    const float gap = 8.0f;
    const float row_h = ImGui::GetFrameHeight();
    float meter_w = width - label_w - read_w - gap * 2.0f;
    if (meter_w < 8.0f) {
        meter_w = ImMax(0.0f, width - label_w - gap);
    }

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float text_h = ImGui::GetTextLineHeight();
    const float text_y = origin.y + (row_h - text_h) * 0.5f;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddText(ImVec2(origin.x, text_y), ImGui::GetColorU32(ImGuiCol_TextDisabled), "Level");

    if (meter_w >= 8.0f) {
        const int segments = 30;
        float gap_px = 1.5f;
        float seg_w = (meter_w - gap_px * static_cast<float>(segments - 1)) / static_cast<float>(segments);
        if (seg_w < 1.5f) {
            gap_px = 1.0f;
            seg_w = (meter_w - gap_px * static_cast<float>(segments - 1)) / static_cast<float>(segments);
        }
        if (seg_w < 1.0f) {
            gap_px = 0.0f;
            seg_w = meter_w / static_cast<float>(segments);
        }
        const float seg_h = 9.0f;
        const float meter_x = origin.x + label_w + gap;
        const float meter_y = origin.y + (row_h - seg_h) * 0.5f;
        for (int i = 0; i < segments; ++i) {
            const float center_t = (static_cast<float>(i) + 0.5f) / static_cast<float>(segments);
            ImVec4 color = LevelSegmentColor(center_t);
            if (center_t > shown) {
                color.x *= 0.22f;
                color.y *= 0.22f;
                color.z *= 0.22f;
            }
            const float x = meter_x + static_cast<float>(i) * (seg_w + gap_px);
            draw->AddRectFilled(ImVec2(x, meter_y), ImVec2(x + seg_w, meter_y + seg_h), ImGui::GetColorU32(color), 1.0f);
        }
        if (peak >= 0.005f) {
            const float tick_x = meter_x + ImSaturate(peak) * meter_w;
            draw->AddLine(ImVec2(tick_x, meter_y - 2.0f), ImVec2(tick_x, meter_y + seg_h + 2.0f), IM_COL32(236, 236, 220, 230), 2.0f);
        }
    }

    const float read_x = origin.x + width - ImGui::CalcTextSize(readout).x;
    draw->AddText(ImVec2(read_x, text_y), IM_COL32(214, 224, 208, 255), readout);
    ImGui::Dummy(ImVec2(ImMax(1.0f, width), row_h));
}

// plot_h < 0 fills whatever vertical space the card has left under the title.
static void RenderSpectrumBody(float plot_h) {
    DrawCardTitle("SPECTRUM");
    const float width = ImMax(1.0f, ImGui::GetContentRegionAvail().x);
    float height = plot_h;
    if (height < 0.0f) {
        const float meter_h = ImGui::GetFrameHeight();
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        height = ImMax(80.0f, ImGui::GetContentRegionAvail().y - meter_h - spacing - 1.0f);
    }
    RenderSpectrumMonitor(width, height);
    RenderLevelMeter(width);
}

static void RenderAudioStacked(bool thin) {
    BeginAudioCard("##now", ImVec2(0.0f, 0.0f), true);
    RenderNowPlayingBody(thin);
    EndAudioCard();

    BeginAudioCard("##spectrum", ImVec2(0.0f, 0.0f), true);
    RenderSpectrumBody(170.0f);
    EndAudioCard();

    const float budget = ImGui::GetContentRegionAvail().y;
    const float slider_h = thin ? 150.0f : EqualizerSliderHeightForOuter(budget, false);
    BeginAudioCard("##eq", ImVec2(0.0f, 0.0f), true);
    RenderGraphicEqualizer(slider_h, thin);
    EndAudioCard();
}

static void RenderAudioWideColumns() {
    const float gap = 8.0f;
    const float content_w = ImMax(1.0f, ImGui::GetContentRegionAvail().x);
    const float body_h = ImMax(220.0f, ImFloor(ImGui::GetContentRegionAvail().y));
    const float col_w = ImMax(1.0f, ImFloor((content_w - gap) * 0.5f));
    const float right_w = ImMax(1.0f, content_w - col_w - gap);
    const ImVec2 origin = ImGui::GetCursorPos();

    BeginAudioCard("##now", ImVec2(col_w, 0.0f), true);
    RenderNowPlayingBody(false);
    const float now_h = EndAudioCard();

    const float spec_h = ImMax(220.0f, body_h - now_h - gap);
    ImGui::SetCursorPos(ImVec2(origin.x, origin.y + now_h + gap));
    BeginAudioCard("##spectrum", ImVec2(col_w, spec_h), false);
    RenderSpectrumBody(-1.0f);
    EndAudioCard();

    ImGui::SetCursorPos(ImVec2(origin.x + col_w + gap, origin.y));
    BeginAudioCard("##eq", ImVec2(right_w, body_h), false);
    const float slider_h = EqualizerSliderHeightFromInner(ImGui::GetContentRegionAvail().y, false);
    RenderGraphicEqualizer(slider_h, false);
    EndAudioCard();

    const float used = ImMax(body_h, now_h + gap + spec_h);
    ImGui::SetCursorPos(ImVec2(origin.x, origin.y + used));
}

void RenderAudioReactivityWindow() {
    ImGui::SetNextWindowSize(ImVec2(720.0f, 820.0f), ImGuiCond_FirstUseEver);
    const bool visible = ImGui::Begin("Audio Reactivity", &g_showAudioWindow);
    if (visible) {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 8.0f));
        const float content_w = ImGui::GetContentRegionAvail().x;
        const AudioWindowLayout layout = AudioWindowLayoutFor(content_w);
        RenderAudioLinkRow(content_w, layout == AudioWindowLayout::Thin);
        ImGui::Separator();
        if (layout == AudioWindowLayout::Wide) {
            RenderAudioWideColumns();
        } else {
            RenderAudioStacked(layout == AudioWindowLayout::Thin);
        }
        ImGui::PopStyleVar();
    }

    ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
    if (ImGuiFileDialog::Instance()->Display("ChooseAudioFileDlgKey")) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            std::string filePathName = ImGuiFileDialog::Instance()->GetFilePathName();
            g_audioSystem.SetAudioFilePath(filePathName.c_str());
        }
        ImGuiFileDialog::Instance()->Close();
    }
    ImGui::End();
}

static const char* kOutputVertexSrc =
    "#version 330 core\n"
    "layout (location = 0) in vec2 aPos;\n"
    "layout (location = 1) in vec2 aTexCoords;\n"
    "out vec2 TexCoords;\n"
    "void main() {\n"
    "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
    "    TexCoords = aTexCoords;\n"
    "}\n";

static const char* kOutputFragmentSrc =
    "#version 330 core\n"
    "out vec4 FragColor;\n"
    "in vec2 TexCoords;\n"
    "uniform sampler2D screenTexture;\n"
    "void main() {\n"
    "    FragColor = texture(screenTexture, TexCoords);\n"
    "}\n";

// Solid quads for the output menu. ImGui's backends stay bound to the main window.
static const char* kOutputMenuVertexSrc =
    "#version 330 core\n"
    "layout (location = 0) in vec2 aPos;\n"
    "layout (location = 1) in vec3 aColor;\n"
    "out vec3 vColor;\n"
    "void main() {\n"
    "    vColor = aColor;\n"
    "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
    "}\n";

static const char* kOutputMenuFragmentSrc =
    "#version 330 core\n"
    "in vec3 vColor;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "    FragColor = vec4(vColor, 1.0);\n"
    "}\n";

static void LogOutputSettings(const std::string& error) {
    if (error.empty())
        return;
    g_consoleLog += error;
    if (error.back() != '\n')
        g_consoleLog += '\n';
}

static void RefreshOutputMonitors() {
    g_output.monitors.clear();
    g_output.monitorPtrs.clear();
    int count = 0;
    GLFWmonitor** list = glfwGetMonitors(&count);
    if (list == nullptr || count <= 0)
        return;
    for (int index = 0; index < count; ++index) {
        GLFWmonitor* monitor = list[index];
        MonitorInfo info;
        if (monitor != nullptr) {
            if (const char* raw = glfwGetMonitorName(monitor))
                info.name = raw;
            if (const GLFWvidmode* mode = glfwGetVideoMode(monitor)) {
                info.width = mode->width;
                info.height = mode->height;
                info.refreshHz = mode->refreshRate;
            }
        }
        g_output.monitors.push_back(info);
        g_output.monitorPtrs.push_back(monitor);
    }
}

// Index into the same glfwGetMonitors order RefreshOutputMonitors stores.
// -1 when the window's centre is not on a display we can name.
static int MainWindowMonitorIndex() {
    GLFWwindow* window = g_output.mainWindow;
    if (window == nullptr)
        return -1;
    int windowX = 0;
    int windowY = 0;
    int windowW = 0;
    int windowH = 0;
    glfwGetWindowPos(window, &windowX, &windowY);
    glfwGetWindowSize(window, &windowW, &windowH);
    if (windowW <= 0)
        windowW = 1;
    if (windowH <= 0)
        windowH = 1;
    const int centreX = windowX + windowW / 2;
    const int centreY = windowY + windowH / 2;
    int count = 0;
    GLFWmonitor** list = glfwGetMonitors(&count);
    if (list == nullptr || count <= 0)
        return -1;
    for (int index = 0; index < count; ++index) {
        if (list[index] == nullptr)
            continue;
        int monitorX = 0;
        int monitorY = 0;
        glfwGetMonitorPos(list[index], &monitorX, &monitorY);
        const GLFWvidmode* mode = glfwGetVideoMode(list[index]);
        if (mode == nullptr || mode->width <= 0 || mode->height <= 0)
            continue;
        if (centreX >= monitorX && centreY >= monitorY
            && centreX < monitorX + mode->width && centreY < monitorY + mode->height)
            return index;
    }
    return -1;
}

static void RememberWindowedRect() {
    if (g_output.window == nullptr || g_output.monitor != nullptr)
        return;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    glfwGetWindowPos(g_output.window, &x, &y);
    glfwGetWindowSize(g_output.window, &w, &h);
    if (w > 0 && h > 0) {
        g_output.windowedX = x;
        g_output.windowedY = y;
        g_output.windowedW = w;
        g_output.windowedH = h;
    }
}

static void FocusMainWindow() {
    if (g_output.mainWindow != nullptr)
        glfwFocusWindow(g_output.mainWindow);
}

static void ApplyOutputCursor() {
    if (g_output.window == nullptr)
        return;
    // Fullscreen hides the pointer. The menu and a windowed title bar both need it.
    const bool fullscreen = !g_output.settings.windowed && g_output.monitor != nullptr;
    const bool show = !fullscreen || g_output.menu.open;
    glfwSetInputMode(g_output.window, GLFW_CURSOR, show ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_HIDDEN);
}

static void MoveOutputToWindowed() {
    if (g_output.window == nullptr)
        return;
    g_output.monitor = nullptr;
    g_output.settings.windowed = true;
    const int w = g_output.windowedW > 0 ? g_output.windowedW : kOutputWindowedDefaultW;
    const int h = g_output.windowedH > 0 ? g_output.windowedH : kOutputWindowedDefaultH;
    glfwSetWindowMonitor(g_output.window, nullptr, g_output.windowedX, g_output.windowedY, w, h, 0);
    // The title bar is the only handle for dragging onto another screen.
    glfwSetWindowAttrib(g_output.window, GLFW_DECORATED, GLFW_TRUE);
    g_output.menu.open = false;
    ApplyOutputCursor();
    FocusMainWindow();
}

static void MoveOutputToMonitor(int index) {
    if (g_output.window == nullptr || index < 0 || index >= static_cast<int>(g_output.monitorPtrs.size()))
        return;
    GLFWmonitor* monitor = g_output.monitorPtrs[index];
    const GLFWvidmode* mode = monitor != nullptr ? glfwGetVideoMode(monitor) : nullptr;
    if (monitor == nullptr || mode == nullptr) {
        g_consoleLog += "Output window: no video mode for that display; staying windowed.\n";
        g_output.settings.windowed = true;
        if (g_output.monitor != nullptr)
            MoveOutputToWindowed();
        return;
    }
    RememberWindowedRect();
    g_output.monitor = monitor;
    g_output.settings.windowed = false;
    if (index < static_cast<int>(g_output.monitors.size()))
        g_output.settings.displayName = g_output.monitors[index].name;
    // Decorations off first: on Wayland, toggling after SetWindowMonitor can be ignored.
    // Leave this window focused; yanking keys back to the app can drop the fullscreen request.
    glfwSetWindowAttrib(g_output.window, GLFW_DECORATED, GLFW_FALSE);
    glfwSetWindowMonitor(g_output.window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
    g_output.menu.open = false;
    ApplyOutputCursor();
}

static GLuint CompileOutputStage(GLenum type, const char* source, const char* label) {
    const GLuint shader = glCreateShader(type);
    if (shader == 0)
        return 0;
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char info[512];
        info[0] = '\0';
        glGetShaderInfoLog(shader, static_cast<GLsizei>(sizeof(info)), nullptr, info);
        g_consoleLog += "Output window: ";
        g_consoleLog += label;
        g_consoleLog += " shader failed: ";
        g_consoleLog += info;
        g_consoleLog += '\n';
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

// Compiled once on the main context so opening the output window does not stall a frame.
// Programs are shared with the output context. VAOs are not, so the mesh is separate.
static bool CompileOutputBlitProgram() {
    if (g_output.program != 0)
        return true;
    const GLuint vertex = CompileOutputStage(GL_VERTEX_SHADER, kOutputVertexSrc, "vertex");
    const GLuint fragment = CompileOutputStage(GL_FRAGMENT_SHADER, kOutputFragmentSrc, "fragment");
    if (vertex == 0 || fragment == 0) {
        if (vertex != 0)
            glDeleteShader(vertex);
        if (fragment != 0)
            glDeleteShader(fragment);
        return false;
    }
    const GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char info[512];
        info[0] = '\0';
        glGetProgramInfoLog(program, static_cast<GLsizei>(sizeof(info)), nullptr, info);
        g_consoleLog += "Output window: blit program failed: ";
        g_consoleLog += info;
        g_consoleLog += '\n';
        glDeleteProgram(program);
        return false;
    }
    g_output.program = program;
    g_output.textureUniform = glGetUniformLocation(program, "screenTexture");
    return true;
}

static bool CompileOutputMenuProgram() {
    if (g_output.menuProgram != 0)
        return true;
    const GLuint vertex = CompileOutputStage(GL_VERTEX_SHADER, kOutputMenuVertexSrc, "menu vertex");
    const GLuint fragment = CompileOutputStage(GL_FRAGMENT_SHADER, kOutputMenuFragmentSrc, "menu fragment");
    if (vertex == 0 || fragment == 0) {
        if (vertex != 0)
            glDeleteShader(vertex);
        if (fragment != 0)
            glDeleteShader(fragment);
        return false;
    }
    const GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char info[512];
        info[0] = '\0';
        glGetProgramInfoLog(program, static_cast<GLsizei>(sizeof(info)), nullptr, info);
        g_consoleLog += "Output window: menu program failed: ";
        g_consoleLog += info;
        g_consoleLog += '\n';
        glDeleteProgram(program);
        return false;
    }
    g_output.menuProgram = program;
    return true;
}

// The output context must be current. The main renderer’s VAO is not shared.
static bool CreateOutputVao() {
    if (g_output.vao != 0 && g_output.vbo != 0)
        return true;
    const float quad[] = {
        -1.0f,  1.0f,  0.0f, 1.0f,
        -1.0f, -1.0f,  0.0f, 0.0f,
         1.0f, -1.0f,  1.0f, 0.0f,
        -1.0f,  1.0f,  0.0f, 1.0f,
         1.0f, -1.0f,  1.0f, 0.0f,
         1.0f,  1.0f,  1.0f, 1.0f
    };
    glGenVertexArrays(1, &g_output.vao);
    glGenBuffers(1, &g_output.vbo);
    if (g_output.vao == 0 || g_output.vbo == 0)
        return false;
    glBindVertexArray(g_output.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_output.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

// The menu VAO is not shared, so it is created in the output context with the blit mesh.
static bool CreateOutputMenuVao() {
    if (g_output.menuVao != 0 && g_output.menuVbo != 0)
        return true;
    glGenVertexArrays(1, &g_output.menuVao);
    glGenBuffers(1, &g_output.menuVbo);
    if (g_output.menuVao == 0 || g_output.menuVbo == 0)
        return false;
    const float dummy = 0.0f;
    glBindVertexArray(g_output.menuVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_output.menuVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(dummy), &dummy, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(2 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

// Hints apply to the next glfwCreateWindow. Restore them before returning so a later
// window is unaffected. Context version and profile stay as the main window left them.
struct OutputHintScope {
    explicit OutputHintScope(bool decorated) {
        // Windowed needs a title bar. Fullscreen stays borderless.
        glfwWindowHint(GLFW_DECORATED, decorated ? GLFW_TRUE : GLFW_FALSE);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
        glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
        glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
        glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);
        // Otherwise a fullscreen output iconifies the moment the main window takes the keys back.
        glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_FALSE);
    }
    ~OutputHintScope() {
        glfwWindowHint(GLFW_DECORATED, GLFW_TRUE);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
        glfwWindowHint(GLFW_FOCUSED, GLFW_TRUE);
        glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_TRUE);
        glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);
        glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_TRUE);
    }
    OutputHintScope(const OutputHintScope&) = delete;
    OutputHintScope& operator=(const OutputHintScope&) = delete;
};

static void ReleaseOutputBlitProgram() {
    if (g_output.program != 0) {
        glDeleteProgram(g_output.program);
        g_output.program = 0;
        g_output.textureUniform = -1;
    }
    if (g_output.menuProgram != 0) {
        glDeleteProgram(g_output.menuProgram);
        g_output.menuProgram = 0;
    }
}

static void DestroyOutputWindow() {
    if (g_output.window == nullptr) {
        g_output.monitor = nullptr;
        g_output.vao = 0;
        g_output.vbo = 0;
        g_output.menuVao = 0;
        g_output.menuVbo = 0;
        g_output.menu = {};
        return;
    }
    GLFWwindow* previous = glfwGetCurrentContext();
    glfwMakeContextCurrent(g_output.window);
    // VAOs are not shared. Deleting them in the main context could hit the renderer's quad.
    // The blit program stays: it is shared, and the next open should not compile again.
    if (glfwGetCurrentContext() == g_output.window) {
        if (g_output.vao != 0)
            glDeleteVertexArrays(1, &g_output.vao);
        if (g_output.vbo != 0)
            glDeleteBuffers(1, &g_output.vbo);
        if (g_output.menuVao != 0)
            glDeleteVertexArrays(1, &g_output.menuVao);
        if (g_output.menuVbo != 0)
            glDeleteBuffers(1, &g_output.menuVbo);
    }
    g_output.vao = 0;
    g_output.vbo = 0;
    g_output.menuVao = 0;
    g_output.menuVbo = 0;
    g_output.menu = {};
    GLFWwindow* restore = previous == g_output.window ? g_output.mainWindow : previous;
    glfwMakeContextCurrent(restore);
    glfwDestroyWindow(g_output.window);
    g_output.window = nullptr;
    g_output.monitor = nullptr;
}

static void EnsureOutputWindow() {
    if (g_output.window != nullptr || !g_output.settings.open)
        return;
    if (g_output.mainWindow == nullptr) {
        g_consoleLog += "Output window: the main window is not ready.\n";
        g_output.settings.open = false;
        return;
    }

    RefreshOutputMonitors();
    const bool wantedFullscreen = !g_output.settings.windowed;
    const std::string savedName = g_output.settings.displayName;
    GLFWmonitor* fullscreen = nullptr;
    int width = g_output.windowedW > 0 ? g_output.windowedW : kOutputWindowedDefaultW;
    int height = g_output.windowedH > 0 ? g_output.windowedH : kOutputWindowedDefaultH;
    if (wantedFullscreen) {
        const int mainIndex = MainWindowMonitorIndex();
        const int index = ResolveOutputMonitor(savedName, g_output.monitors, mainIndex);
        if (index < 0 || index >= static_cast<int>(g_output.monitorPtrs.size())) {
            g_output.settings.windowed = true;
            if (g_output.monitors.empty())
                g_consoleLog += "Output window: no display is connected; opening windowed.\n";
            else if (static_cast<int>(g_output.monitors.size()) == 1)
                g_consoleLog += "Output display stays windowed; it is the only monitor.\n";
            else if (!savedName.empty())
                g_consoleLog += "Output display " + savedName + " disconnected; output window is now windowed.\n";
        } else {
            GLFWmonitor* monitor = g_output.monitorPtrs[index];
            const GLFWvidmode* mode = monitor != nullptr ? glfwGetVideoMode(monitor) : nullptr;
            if (monitor == nullptr || mode == nullptr) {
                g_consoleLog += "Output window: no video mode for that display; opening windowed.\n";
                g_output.settings.windowed = true;
            } else {
                fullscreen = monitor;
                width = mode->width;
                height = mode->height;
                g_output.settings.windowed = false;
                g_output.settings.displayName = g_output.monitors[index].name;
                if (!savedName.empty() && savedName != g_output.monitors[index].name) {
                    g_consoleLog += "Output display " + savedName + " is not connected; output window is using "
                        + g_output.monitors[index].name + ".\n";
                }
            }
        }
    }

    GLFWwindow* created = nullptr;
    {
        OutputHintScope hints(fullscreen == nullptr);
        created = glfwCreateWindow(width, height, "RaymarchVibe Output", fullscreen, g_output.mainWindow);
    }
    if (created == nullptr) {
        g_consoleLog += "Output window: could not create the window.\n";
        g_output.settings.open = false;
        return;
    }

    g_output.window = created;
    g_output.monitor = fullscreen;
    // The main framebuffer callback resizes node and blend targets. This window must not have it.
    // The mouse callback only serves this window's menu. It does not write iMouse.
    glfwSetKeyCallback(created, OutputKeyCallback);
    glfwSetMouseButtonCallback(created, OutputMouseButtonCallback);
    ApplyOutputCursor();
    // The hint covers creation. Set the attribute too so a later monitor switch is not the only path.
    glfwSetWindowAttrib(created, GLFW_DECORATED, fullscreen == nullptr ? GLFW_TRUE : GLFW_FALSE);
    if (fullscreen == nullptr)
        glfwSetWindowPos(created, g_output.windowedX, g_output.windowedY);

    GLFWwindow* previous = glfwGetCurrentContext();
    glfwMakeContextCurrent(created);
    // The output swap must not wait on its own vsync. The main window's interval is not touched.
    glfwSwapInterval(0);
    const bool meshReady = CreateOutputVao();
    const bool menuReady = CreateOutputMenuVao();
    glfwMakeContextCurrent(previous);
    if (g_output.program == 0)
        g_consoleLog += "Output window: the picture blit failed to compile; the output stays black.\n";
    else if (!meshReady)
        g_consoleLog += "Output window: could not create the blit mesh; the output stays black.\n";
    if (!menuReady)
        g_consoleLog += "Output window: the mode menu could not be created.\n";
    FocusMainWindow();
}

static void SetOutputOpen(bool open) {
    if (open == g_output.settings.open && open == (g_output.window != nullptr))
        return;
    g_output.settings.open = open;
    if (open)
        EnsureOutputWindow();
    else {
        g_output.closeRequested = false;
        DestroyOutputWindow();
    }
    LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
}

static void SelectOutputWindowed() {
    g_output.settings.windowed = true;
    if (g_output.window != nullptr)
        MoveOutputToWindowed();
    LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
}

static void SelectOutputMonitor(int index) {
    RefreshOutputMonitors();
    if (index < 0 || index >= static_cast<int>(g_output.monitors.size())) {
        SelectOutputWindowed();
        return;
    }
    const int resolved = OutputMonitorAvoidingMainPanel(
        index, static_cast<int>(g_output.monitors.size()), MainWindowMonitorIndex());
    if (resolved == kOutputWindowed) {
        g_consoleLog += "Output display stays windowed; it is the only monitor.\n";
        SelectOutputWindowed();
        return;
    }
    g_output.settings.windowed = false;
    g_output.settings.displayName = g_output.monitors[index].name;
    if (g_output.window != nullptr)
        MoveOutputToMonitor(index);
    else if (g_output.settings.open)
        EnsureOutputWindow();
    LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
}

static void NoteMissingOutputMonitor() {
    if (g_output.settings.windowed)
        return;
    const std::string name = g_output.settings.displayName;
    if (OutputMonitorAfterDisconnect(name, g_output.monitors) != kOutputWindowed)
        return;
    // The stored pointer may already be dead. Drop it before any further monitor call.
    g_output.monitor = nullptr;
    g_output.settings.windowed = true;
    if (g_output.window != nullptr)
        MoveOutputToWindowed();
    if (!name.empty())
        g_consoleLog += "Output display " + name + " disconnected; output window is now windowed.\n";
    LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
}

// Work areas, in the same order as RefreshOutputMonitors. A missing work area
// falls back to the monitor origin plus its current video mode.
static std::vector<MonitorRect> OutputMonitorRects() {
    std::vector<MonitorRect> rects;
    rects.reserve(g_output.monitorPtrs.size());
    for (GLFWmonitor* monitor : g_output.monitorPtrs) {
        MonitorRect rect;
        if (monitor != nullptr) {
            glfwGetMonitorWorkarea(monitor, &rect.x, &rect.y, &rect.width, &rect.height);
            if (rect.width <= 0 || rect.height <= 0) {
                rect = {};
                glfwGetMonitorPos(monitor, &rect.x, &rect.y);
                if (const GLFWvidmode* mode = glfwGetVideoMode(monitor)) {
                    rect.width = mode->width;
                    rect.height = mode->height;
                }
            }
        }
        rects.push_back(rect);
    }
    return rects;
}

static void FullscreenOutputOnCurrentMonitor() {
    if (g_output.window == nullptr)
        return;
    RefreshOutputMonitors();
    // Already fullscreen. Escape, F9, and the close button still close; this does not undo it.
    if (g_output.monitor != nullptr || glfwGetWindowMonitor(g_output.window) != nullptr)
        return;

    // This is an explicit menu choice. It may cover the main app's monitor;
    // the user can right-click back to Windowed. Do not use
    // OutputMonitorAvoidingMainPanel or SelectOutputMonitor, which refuse that.
    if (g_output.monitors.empty() || g_output.monitorPtrs.empty()) {
        g_consoleLog += "Output window: no display is connected; staying windowed.\n";
        return;
    }

    int windowX = 0;
    int windowY = 0;
    int windowW = 0;
    int windowH = 0;
    glfwGetWindowPos(g_output.window, &windowX, &windowY);
    glfwGetWindowSize(g_output.window, &windowW, &windowH);

    const int saved = OutputMonitorAfterDisconnect(g_output.settings.displayName, g_output.monitors);
    const int hit = MonitorIndexForWindow(
        windowX, windowY, windowW, windowH, OutputMonitorRects(), kOutputWindowed);
    const int index = ResolveExplicitFullscreenMonitor(
        hit, saved, static_cast<int>(g_output.monitors.size()));
    if (index == kOutputWindowed || index >= static_cast<int>(g_output.monitorPtrs.size())) {
        g_consoleLog += "Output window: no display is connected; staying windowed.\n";
        return;
    }
    g_output.settings.windowed = false;
    g_output.settings.displayName = g_output.monitors[index].name;
    MoveOutputToMonitor(index);
    LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
}

static void OutputMouseButtonCallback(GLFWwindow* window, int button, int action, int mods) {
    (void)mods;
    // Client area only. The title bar is the compositor's, and this must not touch iMouse.
    if (action != GLFW_PRESS)
        return;
    if (button != GLFW_MOUSE_BUTTON_LEFT && button != GLFW_MOUSE_BUTTON_RIGHT)
        return;

    double cursorX = 0.0;
    double cursorY = 0.0;
    glfwGetCursorPos(window, &cursorX, &cursorY);
    const int x = static_cast<int>(cursorX);
    const int y = static_cast<int>(cursorY);

    OutputMenuEvent event = OutputMenuEvent::LeftPress;
    OutputMenuHit hit = OutputMenuHit::Outside;
    if (button == GLFW_MOUSE_BUTTON_RIGHT) {
        g_output.menuAnchorX = x;
        g_output.menuAnchorY = y;
        event = OutputMenuEvent::RightPress;
    } else if (g_output.menu.open) {
        int winW = 0;
        int winH = 0;
        glfwGetWindowSize(window, &winW, &winH);
        const OutputMenuLayout layout = PlaceOutputMenu(
            g_output.menuAnchorX, g_output.menuAnchorY, winW, winH,
            kOutputMenuWidth, kOutputMenuItemHeight);
        hit = HitOutputMenu(x, y, layout);
    }

    const OutputMenuResult result = ApplyOutputMenuEvent(
        g_output.menu, g_output.settings.windowed, event, hit);
    g_output.menu = result.state;
    if (result.action == OutputMenuAction::MakeFullscreen)
        FullscreenOutputOnCurrentMonitor();
    else if (result.action == OutputMenuAction::MakeWindowed)
        SelectOutputWindowed();
    ApplyOutputCursor();
}

static void OutputKeyCallback(GLFWwindow* window, int key, int scancode, int action, int mods) {
    (void)window;
    (void)scancode;
    (void)mods;
    if (action != GLFW_PRESS)
        return;
    // Do not close the main window. The flag is handled on the next frame, outside this callback.
    if (key == GLFW_KEY_ESCAPE) {
        const OutputMenuResult result = ApplyOutputMenuEvent(
            g_output.menu, g_output.settings.windowed, OutputMenuEvent::Escape, OutputMenuHit::Outside);
        g_output.menu = result.state;
        // Same hold must not close this window after dismissing the menu, and must
        // not quit the app if focus returns to the main window while Escape is down.
        g_output.ignoreEscapeUntilRelease = true;
        if (result.action == OutputMenuAction::CloseWindow)
            g_output.closeRequested = true;
        ApplyOutputCursor();
        return;
    }
    if (key == GLFW_KEY_F9) {
        g_output.ignoreF9UntilRelease = true;
        g_output.closeRequested = true;
    }
}

static GLFWmonitorfun g_prevMonitorCallback = nullptr; // ImGui's GLFW backend installs one; keep it working

static void OutputMonitorCallback(GLFWmonitor* monitor, int event) {
    if (g_prevMonitorCallback != nullptr)
        g_prevMonitorCallback(monitor, event);
    if (event == GLFW_CONNECTED) {
        std::string name;
        if (monitor != nullptr) {
            if (const char* raw = glfwGetMonitorName(monitor))
                name = raw;
        }
        RefreshOutputMonitors();
        g_consoleLog += "Output display connected";
        if (!name.empty()) {
            g_consoleLog += ": ";
            g_consoleLog += name;
        }
        g_consoleLog += ".\n";
        return;
    }
    if (event != GLFW_DISCONNECTED)
        return;

    std::string name = "display";
    if (monitor != nullptr) {
        if (const char* raw = glfwGetMonitorName(monitor)) {
            if (raw[0] != '\0')
                name = raw;
        }
    }
    const bool ours = monitor != nullptr && g_output.monitor == monitor;
    if (ours)
        g_output.monitor = nullptr;
    RefreshOutputMonitors();
    if (!ours)
        return;
    g_output.settings.windowed = true;
    if (g_output.window != nullptr)
        MoveOutputToWindowed();
    g_consoleLog += "Output display " + name + " disconnected; output window is now windowed.\n";
    LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
}

static void PollOutputWindowClose() {
    if (g_output.window == nullptr)
        return;
    if (!g_output.closeRequested && !glfwWindowShouldClose(g_output.window))
        return;
    g_output.closeRequested = false;
    g_output.settings.open = false;
    DestroyOutputWindow();
    LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
}

// 5x7 glyphs, bit 4 on the left. Only the letters the two menu labels use.
struct OutputMenuGlyph {
    char code;
    unsigned char rows[7];
};

static const OutputMenuGlyph kOutputMenuGlyphs[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'B', {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e}},
    {'F', {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0a}},
    {'c', {0x00, 0x0e, 0x11, 0x10, 0x10, 0x11, 0x0e}},
    {'d', {0x01, 0x01, 0x0d, 0x13, 0x11, 0x11, 0x0e}},
    {'e', {0x00, 0x0e, 0x11, 0x1f, 0x10, 0x10, 0x0e}},
    {'i', {0x04, 0x00, 0x0c, 0x04, 0x04, 0x04, 0x0e}},
    {'l', {0x18, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0e}},
    {'n', {0x00, 0x16, 0x19, 0x11, 0x11, 0x11, 0x11}},
    {'o', {0x00, 0x0e, 0x11, 0x11, 0x11, 0x11, 0x0e}},
    {'r', {0x00, 0x16, 0x19, 0x10, 0x10, 0x10, 0x10}},
    {'s', {0x00, 0x0f, 0x10, 0x0e, 0x01, 0x11, 0x0e}},
    {'u', {0x00, 0x11, 0x11, 0x11, 0x11, 0x13, 0x0d}},
    {'w', {0x00, 0x11, 0x11, 0x11, 0x15, 0x15, 0x0a}},
};

static const unsigned char* OutputMenuGlyphRows(char code) {
    for (const OutputMenuGlyph& glyph : kOutputMenuGlyphs) {
        if (glyph.code == code)
            return glyph.rows;
    }
    return nullptr;
}

static void AppendMenuQuad(std::vector<float>& verts, int x, int y, int w, int h,
                           float r, float g, float b,
                           float scaleX, float scaleY, float fbW, float fbH) {
    const float x0 = static_cast<float>(x) * scaleX;
    const float y0 = static_cast<float>(y) * scaleY;
    const float x1 = static_cast<float>(x + w) * scaleX;
    const float y1 = static_cast<float>(y + h) * scaleY;
    const float cx0 = (x0 / fbW) * 2.0f - 1.0f;
    const float cx1 = (x1 / fbW) * 2.0f - 1.0f;
    const float cy0 = 1.0f - (y0 / fbH) * 2.0f;
    const float cy1 = 1.0f - (y1 / fbH) * 2.0f;
    const float corners[6][2] = {
        {cx0, cy0}, {cx0, cy1}, {cx1, cy1},
        {cx0, cy0}, {cx1, cy1}, {cx1, cy0},
    };
    for (const float* corner : corners) {
        verts.push_back(corner[0]);
        verts.push_back(corner[1]);
        verts.push_back(r);
        verts.push_back(g);
        verts.push_back(b);
    }
}

static void AppendOutputMenuText(std::vector<float>& verts, int x, int y, const char* text,
                                 float r, float g, float b,
                                 float scaleX, float scaleY, float fbW, float fbH) {
    if (text == nullptr)
        return;
    int pen = x;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        if (const unsigned char* rows = OutputMenuGlyphRows(*cursor)) {
            for (int row = 0; row < 7; ++row) {
                for (int col = 0; col < 5; ++col) {
                    if ((rows[row] & (1 << (4 - col))) == 0)
                        continue;
                    AppendMenuQuad(verts, pen + col * kOutputMenuScale, y + row * kOutputMenuScale,
                                   kOutputMenuScale, kOutputMenuScale,
                                   r, g, b, scaleX, scaleY, fbW, fbH);
                }
            }
        }
        pen += kOutputMenuAdvance;
    }
}

// Bitmap quads in the output context. The show picture is already in this window,
// and a recording reads the main framebuffer, so the menu stays off the take.
static void DrawOutputMenu() {
    if (!g_output.menu.open || g_output.window == nullptr)
        return;
    if (g_output.menuProgram == 0 || g_output.menuVao == 0)
        return;
    int winW = 0;
    int winH = 0;
    int fbW = 0;
    int fbH = 0;
    glfwGetWindowSize(g_output.window, &winW, &winH);
    glfwGetFramebufferSize(g_output.window, &fbW, &fbH);
    if (winW <= 0 || winH <= 0 || fbW <= 0 || fbH <= 0)
        return;

    const OutputMenuLayout layout = PlaceOutputMenu(
        g_output.menuAnchorX, g_output.menuAnchorY, winW, winH,
        kOutputMenuWidth, kOutputMenuItemHeight);
    double cursorX = 0.0;
    double cursorY = 0.0;
    glfwGetCursorPos(g_output.window, &cursorX, &cursorY);
    const OutputMenuHit hover = HitOutputMenu(static_cast<int>(cursorX), static_cast<int>(cursorY), layout);

    const float scaleX = static_cast<float>(fbW) / static_cast<float>(winW);
    const float scaleY = static_cast<float>(fbH) / static_cast<float>(winH);
    const float fbWf = static_cast<float>(fbW);
    const float fbHf = static_cast<float>(fbH);
    const float baseR = 0.10f;
    const float baseG = 0.10f;
    const float baseB = 0.12f;
    const float hotR = 0.22f;
    const float hotG = 0.30f;
    const float hotB = 0.44f;
    const float textR = 0.94f;
    const float textG = 0.94f;
    const float textB = 0.96f;

    std::vector<float> verts;
    const char* labels[2] = {"Fullscreen Borderless", "Windowed"};
    const bool current[2] = {!g_output.settings.windowed, g_output.settings.windowed};
    const bool hot[2] = {hover == OutputMenuHit::Fullscreen, hover == OutputMenuHit::Windowed};
    const int textTop = (kOutputMenuItemHeight - 7 * kOutputMenuScale) / 2;
    for (int item = 0; item < 2; ++item) {
        const int itemY = layout.y + item * kOutputMenuItemHeight;
        const float rowR = hot[item] ? hotR : baseR;
        const float rowG = hot[item] ? hotG : baseG;
        const float rowB = hot[item] ? hotB : baseB;
        AppendMenuQuad(verts, layout.x, itemY, layout.width, kOutputMenuItemHeight,
                       rowR, rowG, rowB, scaleX, scaleY, fbWf, fbHf);
        if (current[item]) {
            const int mark = 10;
            const int markX = layout.x + (kOutputMenuGutter - mark) / 2;
            const int markY = itemY + (kOutputMenuItemHeight - mark) / 2;
            AppendMenuQuad(verts, markX, markY, mark, mark, textR, textG, textB,
                           scaleX, scaleY, fbWf, fbHf);
        }
        AppendOutputMenuText(verts, layout.x + kOutputMenuGutter, itemY + textTop, labels[item],
                             textR, textG, textB, scaleX, scaleY, fbWf, fbHf);
    }
    if (verts.empty())
        return;

    const GLboolean savedCull = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_CULL_FACE);
    glViewport(0, 0, fbW, fbH);
    glUseProgram(g_output.menuProgram);
    glBindVertexArray(g_output.menuVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_output.menuVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)),
                 verts.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(verts.size() / 5));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    if (savedCull == GL_TRUE)
        glEnable(GL_CULL_FACE);
}

static void PresentOutputWindow(GLuint texture, int sourceW, int sourceH) {
    if (g_output.window == nullptr)
        return;
    if (g_output.monitor == nullptr)
        RememberWindowedRect();

    // Flush in the main context so the shared texture's writes are visible, then leave
    // that context's GL state alone. Swap interval on this window was set to 0 at creation.
    GLFWwindow* previous = glfwGetCurrentContext();
    glFlush();
    glfwMakeContextCurrent(g_output.window);
    if (glfwGetCurrentContext() != g_output.window) {
        if (!g_output.contextErrorLogged) {
            g_consoleLog += "Output window: could not make the output context current.\n";
            g_output.contextErrorLogged = true;
        }
        glfwMakeContextCurrent(previous);
        return;
    }

    GLint savedViewport[4] = {0, 0, 0, 0};
    GLint savedProgram = 0;
    GLint savedVao = 0;
    GLint savedActive = GL_TEXTURE0;
    GLint savedTexture = 0;
    GLfloat savedClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glGetIntegerv(GL_VIEWPORT, savedViewport);
    glGetIntegerv(GL_CURRENT_PROGRAM, &savedProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &savedVao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &savedActive);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, savedClear);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &savedTexture);
    const GLboolean savedBlend = glIsEnabled(GL_BLEND);
    const GLboolean savedDepth = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean savedScissor = glIsEnabled(GL_SCISSOR_TEST);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    int outW = 0;
    int outH = 0;
    glfwGetFramebufferSize(g_output.window, &outW, &outH);
    if (outW < 0)
        outW = 0;
    if (outH < 0)
        outH = 0;
    glViewport(0, 0, outW, outH);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // sourceW/sourceH is the main framebuffer, which is the size of the composited texture.
    if (texture != 0 && g_output.program != 0 && g_output.vao != 0 && outW > 0 && outH > 0) {
        const ViewportFit fit = FitOutputFrame(sourceW, sourceH, outW, outH);
        if (fit.width > 0 && fit.height > 0) {
            glViewport(fit.x, fit.y, fit.width, fit.height);
            glUseProgram(g_output.program);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, texture);
            if (g_output.textureUniform >= 0)
                glUniform1i(g_output.textureUniform, 0);
            glBindVertexArray(g_output.vao);
            glDrawArrays(GL_TRIANGLES, 0, 6);
        }
    }
    checkGLError("Output window blit");
    if (g_output.menu.open) {
        DrawOutputMenu();
        checkGLError("Output window menu");
    }
    glfwSwapBuffers(g_output.window);

    glBindVertexArray(static_cast<GLuint>(savedVao));
    glUseProgram(static_cast<GLuint>(savedProgram));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(savedTexture));
    if (static_cast<GLenum>(savedActive) != GL_TEXTURE0)
        glActiveTexture(static_cast<GLenum>(savedActive));
    glClearColor(savedClear[0], savedClear[1], savedClear[2], savedClear[3]);
    if (savedBlend == GL_TRUE)
        glEnable(GL_BLEND);
    else
        glDisable(GL_BLEND);
    if (savedDepth == GL_TRUE)
        glEnable(GL_DEPTH_TEST);
    else
        glDisable(GL_DEPTH_TEST);
    if (savedScissor == GL_TRUE)
        glEnable(GL_SCISSOR_TEST);
    else
        glDisable(GL_SCISSOR_TEST);
    glViewport(savedViewport[0], savedViewport[1], savedViewport[2], savedViewport[3]);
    glfwMakeContextCurrent(previous);
}

static void LoadAndApplyOutputWindow() {
    const OutputSettingsLoad loaded = LoadOutputWindowSettings();
    LogOutputSettings(loaded.error);
    g_output.settings = loaded.settings;
    if (!g_output.settings.open)
        return;
    const OutputWindowSettings before = g_output.settings;
    EnsureOutputWindow();
    if (g_output.settings.open != before.open
        || g_output.settings.windowed != before.windowed
        || g_output.settings.displayName != before.displayName) {
        LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
    }
}

// Main Application
int main(int argc, char** argv) {
    // Parse CLI flags early
    ParseCommandLineArgs(argc, argv);

    // Always log the parsed flags for verification
    std::cout << "Command line parsed: verbose=" << (g_verboseLogging ? "ON" : "OFF")
              << ", load='" << g_initialShaderPath << "'" << std::endl;
    // Set GLFW error callback BEFORE glfwInit()
    glfwSetErrorCallback(glfw_error_callback);

    if (!glfwInit()) {
        std::cerr << "Failed to initialize GLFW" << std::endl;
        return -1;
    }

    // Add GLFW window hints for OpenGL 3.3 Core Profile
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window = glfwCreateWindow(SCR_WIDTH, SCR_HEIGHT, "RaymarchVibe", NULL, NULL);
    if (window == NULL) {
        std::cerr << "Failed to create GLFW window" << std::endl;
        glfwTerminate();
        return -1;
    }
    glfwMakeContextCurrent(window);
    gladLoadGLLoader((GLADloadproc)glfwGetProcAddress);
    ShaderEffect::InitializeDummyTexture(); // Initialize the dummy texture for all shader effects
    glfwSetFramebufferSizeCallback(window, framebuffer_size_callback);
    glfwSetCursorPosCallback(window, mouse_cursor_position_callback);
    glfwSetMouseButtonCallback(window, mouse_button_callback);
    glfwSetScrollCallback(window, scroll_callback);
    glfwSetDropCallback(window, drop_callback);
    // Before ImGui init, so ImGui chains its own focus callback onto this one.
    glfwSetWindowFocusCallback(window, window_focus_callback);

    g_renderer.Init();
    g_transitions.Init(g_renderer, SCR_WIDTH, SCR_HEIGHT);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImNodes::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.IniFilename = nullptr; // Disable imgui.ini
    io.IniFilename = nullptr; // Disable imgui.ini
    io.Fonts->AddFontDefault();
    ImFontConfig audio_title_cfg;
    audio_title_cfg.SizePixels = 17.0f;
    g_audioTitleFont = io.Fonts->AddFontDefault(&audio_title_cfg);
    ImFontConfig audio_small_cfg;
    audio_small_cfg.SizePixels = 11.0f;
    g_audioSmallFont = io.Fonts->AddFontDefault(&audio_small_cfg);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Commenting these out again as they cause "not declared in scope" errors,
    // suggesting a deeper issue with ImGui version/include paths.
    // io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;


    ImGui::StyleColorsDark();
    // When viewports are enabled we tweak WindowRounding/WindowBg to make them look like main window.
    // ImGuiStyle& style = ImGui::GetStyle(); // Unused variable
    // Commenting out viewport-specific style changes as ViewportsEnable flag is causing issues
    // if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    // {
    //     style.WindowRounding = 0.0f;
    //     style.Colors[ImGuiCol_WindowBg].w = 1.0f;
    // }

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
    g_themes.applyTheme("Bess Dark"); // Apply default theme
    g_editor.SetLanguageDefinition(TextEditor::LanguageDefinition::GLSL());
    g_audioSystem.SetRecordingSession(&g_recordingSession);
    g_audioSystem.Initialize();
    g_audioSystem.RegisterListener(&g_videoRecorder); // Connect audio system to video recorder

    // Load initial shader (default or CLI-provided)
    auto defaultEffect = std::make_unique<ShaderEffect>(g_initialShaderPath, SCR_WIDTH, SCR_HEIGHT);
    if (g_initialShaderPath != "shaders/raymarch_v2.frag") {
        defaultEffect->name = std::filesystem::path(g_initialShaderPath).filename().string();
        if (defaultEffect->name.empty()) defaultEffect->name = "Custom Shader";
        VLog(std::string("Loading shader from: ") + g_initialShaderPath);
    } else {
        defaultEffect->name = "Raymarch Plasma v2";
    }
    defaultEffect->startTime = 0.0f;
    defaultEffect->endTime = g_timelineState.totalDuration_seconds; // Default duration
    g_scene.push_back(std::move(defaultEffect));

    // A successful four-to-one compile unlinks the extra pins through the same path as the properties panel.
    ShaderEffect::SetShaderPinUnlink([](int nodeId, int pin) {
        ApplyUnlink(UnlinkKind::Pin, g_scene, nodeId, pin);
    });
    SetTextureWarningLog([](const std::string& line) {
        g_consoleLog += line;
        g_consoleLog += "\n";
    });

    // Load all effects in the scene (just the default for now)
    for (const auto& effect_ptr : g_scene) {
        effect_ptr->Load();
    }

    // Select the default effect and load its code into the editor
    if (!g_scene.empty()) {
        g_selectedEffect = g_scene[0].get();
        if (g_selectedEffect)
            g_performLayout.AssignActiveNode(g_selectedEffect->id);
        if (auto* se = dynamic_cast<ShaderEffect*>(g_selectedEffect)) {
            const std::string shown = (!se->LastApplyCommitted() && !se->UnappliedDraft().empty())
                ? se->UnappliedDraft() : se->GetShaderSource();
            g_editor.SetText(shown);
            g_editorSession.BindShader(se->id, se->GetSourceFilePath(), shown);
            ClearErrorMarkers();
            const std::string& compileLog = se->GetCompileErrorLog();
            if (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos) {
                g_editor.SetErrorMarkers(ParseGlslErrorLog(compileLog));
                g_consoleLog += "Default shader (" + se->name + ") issue: " + compileLog + "\n";
            } else {
                g_consoleLog += "Default shader (" + se->name + ") loaded successfully.\n";
            }
        }
    }

    // No auto-linking needed for a single node setup

    SetPendingTextureOpener([](int nodeId, int pin) {
        g_editorSession.OpenLoadTexture(nodeId, pin, g_sceneEpoch.current);
    });
    ShaderEffect::SetPerformBindUi(&g_bindSession, &g_performKeyStatus);
    ShaderEffect::SetPerformMidiUi(&g_midiLearn, &g_performKeyStatus);

    float deltaTime = 0.0f, lastFrameTime = 0.0f;
    // static bool first_time_docking = true; // Unused variable
    static size_t last_scene_size = 0;

    g_output.mainWindow = window;
    // Before any output window exists. The program is shared; the VAO is created on open.
    CompileOutputBlitProgram();
    CompileOutputMenuProgram();
    // ImGui's backend already set a monitor callback; ours chains to it and puts it back at shutdown.
    g_prevMonitorCallback = glfwSetMonitorCallback(OutputMonitorCallback);
    LoadAndApplyOutputWindow();
    LogOutputSettings(ApplyLoadedPerformSliderControlsPrefs().error);

    while(!glfwWindowShouldClose(window)) {
        PollOutputWindowClose();
        // --- Process Drag and Drop Queue ---
        std::vector<DroppedFile> files_to_process;
        {
            std::lock_guard<std::mutex> lock(g_dropped_files_mutex);
            if (!g_dropped_files_queue.empty()) {
                files_to_process.swap(g_dropped_files_queue);
            }
        }

        for (const auto& file_info : files_to_process) {
            g_consoleLog += "Dropped shader file: " + file_info.path + "\n";
            auto newEffect = std::make_unique<ShaderEffect>(file_info.path, SCR_WIDTH, SCR_HEIGHT);
            newEffect->name = std::filesystem::path(file_info.path).filename().string();
            
            // CreateAndPlaceNode will load the shader and set g_selectedEffect to it
            CreateAndPlaceNode(std::move(newEffect), file_info.drop_pos);

            // After adding and loading, check for compilation errors
            if (auto* se = dynamic_cast<ShaderEffect*>(g_selectedEffect)) {
                const std::string& compileLog = se->GetCompileErrorLog();
                if (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos) {
                    g_consoleLog += "ERROR loading dropped shader '" + se->name + "':\n" + compileLog + "\n";
                    // Set error markers in editor for the newly selected effect
                    g_editor.SetErrorMarkers(ParseGlslErrorLog(compileLog));
                } else {
                    g_consoleLog += "Successfully loaded dropped shader: " + se->name + "\n";
                    ClearErrorMarkers(); // Clear any previous error markers
                }
            }
        }


        // Check if a node was added to reset the console log spam guard
        if (g_scene.size() > last_scene_size) {
            g_no_output_logged = false;
        }
        last_scene_size = g_scene.size();

        // Process deferred deletions at the start of the frame
        if (!g_nodes_to_delete.empty()) {
            for (int node_id : g_nodes_to_delete) {
                ApplyUnlink(UnlinkKind::WholeNode, g_scene, node_id, 0);
                // NotifyRemoved snapshots a blend source before the node's FBO is destroyed.
                DestroyNodeAfterNotify(g_scene, node_id, [&](Effect* dying) {
                    g_transitions.NotifyRemoved(dying);
                    if (g_lastShownEffect == dying)
                        g_lastShownEffect = nullptr;
                    g_performLayout.RemoveNode(node_id);
                    if (g_selectedEffect && g_selectedEffect->id == node_id)
                        g_selectedEffect = nullptr;
                    g_editorSession.NoteNodeRemoved(node_id);
                });
            }
            g_nodes_to_delete.clear();
        }
        PrunePlaylist();

        float currentFrameTime = (float)glfwGetTime();
        deltaTime = currentFrameTime - lastFrameTime;
        lastFrameTime = currentFrameTime;

        // An encoder failure from the previous frame stops the take before another block is read.
        if (g_videoRecorder.has_terminal_error())
            finishRecordingTake();

        // --- Offline Rendering Logic ---
        // The frozen take decides this, not the live Offline Rendering checkbox.
        // Process this tick (audio for [tick, tick+1) and the picture at tick), then
        // advance after the picture is captured. Time comes from the tick count.
        const bool offlineTake = g_videoRecorder.is_recording() && g_recordingSession.active()
            && g_recordingSession.frozen().offline;
        if (offlineTake) {
            deltaTime = 1.0f / 60.0f; // Fixed 60 FPS time step. Offline recording does not follow another fps.
            const RecordingSession::Frozen frozen = g_recordingSession.frozen();
            const OfflineClock::Interval interval = g_offlineClock.current();
            if (!g_offlineClock.armed() || !interval.ok) {
                failRecordingTake("The offline recording clock stopped.");
            } else {
                g_offlineTime = static_cast<float>(interval.pictureSeconds);
                bool opened = true;
                if (frozen.source == RecordingSession::SourceKind::AudioFile && g_audioSystem.IsAudioFileLoaded())
                    g_audioSystem.StopActiveDevice();
                if (frozen.recordAudio && frozen.producer == RecordingSession::ProducerKind::OfflineFile) {
                    if (!g_audioSystem.IsAudioFileLoaded()) {
                        failRecordingTake("The offline audio file is no longer available. The take was stopped.");
                        opened = false;
                    } else if (!pullExactFileBlock(frozen, interval.audioFrames, interval.audioSampleCount, false)) {
                        failRecordingTake("The offline audio file no longer matches this take. The take was stopped.");
                        opened = false;
                    }
                }
                if (opened && g_videoRecorder.is_recording())
                    g_offlineCapturePending = true;
            }
        }

        // A 165 Hz display cannot vsync to 60 fps (165/60 is not an integer). Sampling
        // whichever refresh falls near a 1/60 boundary records pictures 2 or 3 refreshes
        // apart and the file plays those gaps as equal steps. While recording, step time
        // by exactly 1/60 and capture only that step. In-between refreshes repeat it.
        bool recordTick = false;
        const bool realtimeRecording = g_videoRecorder.is_recording() && g_recordingSession.active()
            && !g_recordingSession.frozen().offline;
        if (g_videoRecorder.is_recording() && !g_recordingSession.active())
            finishRecordingTake();
        if (!g_videoRecorder.is_recording()) {
            g_audioSystem.EndRecordPull();
            if (g_recordingSession.active())
                g_recordingSession.Stop();
        }
        if (!realtimeRecording) {
            g_recordingClockLive = false;
        } else if (!g_recordingClockLive) {
            g_recordingClockLive = true;
            g_recordingTimeOrigin = g_timelineState.isEnabled
                ? static_cast<double>(g_timelineState.currentTime_seconds)
                : glfwGetTime();
            g_recordingTimeAccum = 0.0;
            g_recordingTicks = -1;
            recordTick = true;
        } else {
            constexpr double kRecordStep = 1.0 / 60.0;
            g_recordingTimeAccum += static_cast<double>(deltaTime);
            if (g_recordingTimeAccum >= kRecordStep) {
                g_recordingTimeAccum -= kRecordStep;
                if (g_recordingTimeAccum > kRecordStep)
                    g_recordingTimeAccum = kRecordStep;
                recordTick = true;
            }
        }
        if (recordTick)
            ++g_recordingTicks;
        const double recordingShownTime = g_recordingTimeOrigin
            + (g_recordingTicks < 0 ? 0.0 : static_cast<double>(g_recordingTicks) / 60.0);

        // --- Hot-reloading Check (every second) ---
        static float hot_reload_timer = 0.0f;
        hot_reload_timer += deltaTime;
        if (hot_reload_timer > 1.0f) {
            for (const auto& effect_ptr : g_scene) {
                if (auto* se = dynamic_cast<ShaderEffect*>(effect_ptr.get())) {
                    if (g_editorSession.BoundNodeId() == se->id)
                        g_editorSession.NoteEditorText(g_editor.GetText());
                    std::filesystem::file_time_type stamp{};
                    const bool haveStamp = se->TryGetSourceWriteTime(stamp);
                    if (haveStamp && g_hotReloadDeclinedNode == se->id && stamp == g_hotReloadDeclinedStamp)
                        continue;
                    const EditorSession::HotReload hotReload = g_editorSession.DecideHotReload(se->id, se->SourceFileIsNewer());
                    if (hotReload == EditorSession::HotReload::Ask) {
                        g_hotReloadAskNode = se->id;
                        g_hotReloadAskStamp = stamp;
                        continue;
                    }
                    if (hotReload != EditorSession::HotReload::Apply)
                        continue;
                    if (se->CheckForUpdatesAndReload()) {
                        const std::string& compileLog = se->GetCompileErrorLog();
                        const bool failed = !se->LastApplyCommitted()
                            || (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos);
                        if (failed) {
                            g_consoleLog += "Hot-reload ERROR for " + se->GetEffectName() + ":\n" + compileLog + "\n";
                            if (se == g_selectedEffect) {
                                if (!se->UnappliedDraft().empty())
                                    g_editor.SetText(se->UnappliedDraft());
                                g_editor.SetErrorMarkers(ParseGlslErrorLog(compileLog));
                            }
                        } else {
                            g_consoleLog += "Hot-reloaded shader: " + se->GetEffectName() + "\n";
                            if (se == g_selectedEffect) {
                                g_editor.SetText(se->GetShaderSource());
                                g_editorSession.ReplaceFromDisk(se->GetShaderSource());
                                ClearErrorMarkers();
                            }
                        }
                    }
                }
            }
            hot_reload_timer = 0.0f;
        }

        // File takes: the shader hears the same 1/60 block that is written into the file.
        // Held refreshes keep that picture, so the envelope must not decay between ticks.
        const bool expectFilePull = g_videoRecorder.is_recording() && g_recordingSession.active()
            && g_recordingSession.frozen().producer == RecordingSession::ProducerKind::RealtimeFilePull;
        if (expectFilePull && recordTick)
            pullRealtimeFileAudio();
        const bool filePull = g_audioSystem.IsRecordPullActive();
        if (!filePull || recordTick)
            g_audioSystem.ProcessAudio(filePull ? (1.0f / 60.0f) : deltaTime);

        // Advance g_timelineState.currentTime_seconds based on its own UI controls (play/pause)
        // This happens if the timeline's UI playback controls are active AND it's not paused.
        if (g_timelineControlActive && !g_timeline_paused) {
            if (realtimeRecording) {
                // g_recordingTicks was just advanced, so 0 is the opening frame.
                if (recordTick && g_recordingTicks > 0)
                    g_timelineState.currentTime_seconds += 1.0f / 60.0f;
            } else {
                g_timelineState.currentTime_seconds += deltaTime;
            }
        }

        // Loop timeline's current time if its UI controls are active or if it's the master time source.
        // This ensures that even if it's just being scrubbed (UI active) but not master, it still loops.
        // And if it IS master, it must loop.
        if (g_timelineControlActive || g_timelineState.isEnabled) {
             // Basic looping, ensure it stays within [0, totalDuration)
             if (g_timelineState.totalDuration_seconds > 0.0f) {
                 g_timelineState.currentTime_seconds = fmod(g_timelineState.currentTime_seconds, g_timelineState.totalDuration_seconds);
                 if (g_timelineState.currentTime_seconds < 0.0f) {
                     g_timelineState.currentTime_seconds += g_timelineState.totalDuration_seconds;
                 }
             } else {
                 g_timelineState.currentTime_seconds = 0.0f; // Avoid issues if totalDuration is zero or negative
             }
        }

        // Which nodes are inside their interval. Shader iTime is the per-node
        // clock below, not this value. The comparisons themselves are unchanged.
        float currentTimeForEffects;
        if (g_videoRecorder.is_recording() && g_recordingSession.active() && g_recordingSession.frozen().offline) {
             currentTimeForEffects = g_offlineTime;
        } else if (realtimeRecording) {
             currentTimeForEffects = g_timelineState.isEnabled
                 ? g_timelineState.currentTime_seconds
                 : static_cast<float>(recordingShownTime);
        } else {
             currentTimeForEffects = g_timelineState.isEnabled ? g_timelineState.currentTime_seconds : (float)glfwGetTime();
        }

        // One step for every shader, including nodes that are not drawing.
        // An inactive node's picture is left as it was; only its clock moves,
        // so it shows the playhead's time when its interval becomes active.
        // Held realtime refreshes produce no step and do not render.
        {
            const bool clockOffline = g_videoRecorder.is_recording() && g_recordingSession.active()
                && g_recordingSession.frozen().offline;
            const bool clockRealtime = g_videoRecorder.is_recording() && g_recordingSession.active()
                && !g_recordingSession.frozen().offline;
            ShaderClockFrame clockFrame;
            clockFrame.offlineTake = clockOffline;
            if (clockOffline && g_offlineClock.armed())
                clockFrame.offlineTick = g_offlineClock.current().tick;
            clockFrame.realtimeTake = clockRealtime;
            clockFrame.recordTick = recordTick;
            clockFrame.recordingTicks = g_recordingTicks;
            clockFrame.masterOn = g_timelineState.isEnabled;
            clockFrame.playheadSeconds = static_cast<double>(g_timelineState.currentTime_seconds);
            clockFrame.resetRequested = g_shaderClockResetPending;
            clockFrame.wallDeltaSeconds = static_cast<double>(deltaTime);
            clockFrame.sceneEpoch = g_sceneEpoch.current;
            const ShaderClockDecision clockDecision = g_shaderClockStepper.advance(clockFrame);
            if (clockDecision.resetConsumed)
                g_shaderClockResetPending = false;
            if (clockDecision.step.kind != ShaderClockStepKind::None) {
                for (const auto& effect_ptr : g_scene) {
                    if (auto* se = dynamic_cast<ShaderEffect*>(effect_ptr.get()))
                        se->AdvanceClock(clockDecision.step);
                }
            }
        }

        processInput(window, deltaTime);

        std::vector<Effect*> activeEffects;
        if (g_timelineState.isEnabled) {
            for(const auto& effect_ptr : g_scene) {
                if(effect_ptr && currentTimeForEffects >= effect_ptr->startTime && currentTimeForEffects < effect_ptr->endTime) {
                    activeEffects.push_back(effect_ptr.get());
                }
            }
        } else {
            // If timeline master control is not enabled, all effects are considered active
            for(const auto& effect_ptr : g_scene) {
                if(effect_ptr) {
                    activeEffects.push_back(effect_ptr.get());
                }
            }
        }
        g_sceneEpoch.BeginFrame();
        std::string orderError;
        std::vector<Effect*> renderQueue = GetRenderOrder(activeEffects, orderError);
        const bool cyclicSchedule = !orderError.empty();
        if (cyclicSchedule) {
            if (g_consoleLog.find(orderError) == std::string::npos)
                g_consoleLog = orderError;
            renderQueue.clear();
        }
        // Only render what can reach the screen: the shown node, everything wired into it,
        // and both sides of a running blend. Idle Graph nodes cost no GPU time (Nic, 2026-11-30).
        if (!renderQueue.empty()) {
            std::vector<Effect*> needed;
            Effect* shown = PresentedEffect(nullptr);
            needed.push_back(shown ? shown : renderQueue.back());
            if (g_transitions.IsActive()) {
                needed.push_back(g_transitions.Source());
                needed.push_back(g_transitions.Target());
            }
            std::unordered_set<Effect*> keep;
            while (!needed.empty()) {
                Effect* e = needed.back();
                needed.pop_back();
                if (!e || !keep.insert(e).second)
                    continue;
                for (int pin = 0; pin < e->GetInputPinCount(); ++pin)
                    needed.push_back(e->GetInputEffect(pin));
            }
            renderQueue.erase(std::remove_if(renderQueue.begin(), renderQueue.end(),
                [&keep](Effect* e) { return keep.count(e) == 0; }), renderQueue.end());
        }
        float audioAmp = g_enableAudioLink ? g_audioSystem.GetCurrentAmplitude() : 0.0f;
        const auto& audioBands = g_audioSystem.GetAudioBands();
        const auto& audioBandsAtt = g_audioSystem.GetAudioBandsAtt();

        // Spherical to Cartesian conversion for camera position
        glm::vec3 cameraPos;
        cameraPos.x = g_cameraTarget.x + g_cameraRadius * sin(g_cameraPolar) * cos(g_cameraAzimuth);
        cameraPos.y = g_cameraTarget.y + g_cameraRadius * cos(g_cameraPolar);
        cameraPos.z = g_cameraTarget.z + g_cameraRadius * sin(g_cameraPolar) * sin(g_cameraAzimuth);

        glm::mat4 viewMatrix = glm::lookAt(cameraPos, g_cameraTarget, glm::vec3(0.0f, 1.0f, 0.0f));
        glm::mat4 cameraMatrix = glm::inverse(viewMatrix);

        // Spherical to Cartesian conversion for light position
        glm::vec3 lightPos;
        lightPos.x = g_lightRadius * sin(g_lightPolar) * cos(g_lightAzimuth);
        lightPos.y = g_lightRadius * cos(g_lightPolar);
        lightPos.z = g_lightRadius * sin(g_lightPolar) * sin(g_lightAzimuth);

        checkGLError("Before Effect Render Loop");
        checkGLError("Before Effect Render Loop");
        checkGLError("Before Effect Render Loop");
        // Held refreshes during a recording repeat the last picture. Running the
        // shader again would advance feedback effects between saved frames.
        if (!realtimeRecording || recordTick) {
        ShaderEffect::SetGlidePercent(g_glidePercent);
        for (Effect* effect_ptr : renderQueue) {
            if(auto* se = dynamic_cast<ShaderEffect*>(effect_ptr)) {
                se->SetDisplayResolution(SCR_WIDTH, SCR_HEIGHT);
                se->SetMouseState(g_mouseState[0], g_mouseState[1], g_mouseState[2], g_mouseState[3]);
                se->SetDeltaTime(realtimeRecording ? (1.0f / 60.0f) : deltaTime);
                se->IncrementFrameCount();
                se->SetAudioAmplitude(audioAmp);
                se->SetAudioBands(audioBands);
                se->SetAudioBandsAtt(audioBandsAtt);
                se->SetCameraState(cameraPos, cameraMatrix);
                se->SetLightPosition(lightPos);
            }
            effect_ptr->Update(currentTimeForEffects); 
            effect_ptr->Render();
        }
        }
        checkGLError("After Effect Render Loop");
        checkGLError("After Effect Render Loop");
        checkGLError("After Effect Render Loop");

        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        checkGLError("After Unbinding FBOs (to default)");

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        RenderMenuBar();
        if (g_showGui) {
            if (g_showShaderEditorWindow) RenderShaderEditorWindow();
            if (g_showConsoleWindow) RenderConsoleWindow();
            if (g_showTimelineWindow) RenderTimelineWindow();
            if (g_performLayout.GraphVisible()) RenderGraphWindow();
            // After the graph and the timeline, so a click updates these sliders on the same frame.
            static bool performWasVisible = true;
            const bool performVisible = g_performLayout.PerformVisible();
            if (performVisible && !performWasVisible && g_sidebarOnPlaylistTab)
                g_forcePlaylistTab = true;
            performWasVisible = performVisible;
            if (performVisible) RenderPerformPanel();
            if (g_showAudioWindow) RenderAudioReactivityWindow();
            if (g_showMidiWindow) RenderMidiWindow();
            if (g_showShadertoyWindow) RenderShadertoyWindow();
            if (g_showFpsMeter) RenderFpsMeter();
            if (g_performLayout.HelpVisible()) RenderHelpWindow();
            RenderKeyboardMap();
            RenderCameraHelpText();
        }
        RenderHotReloadPrompt();

        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        checkGLError("Before Main Screen Clear");
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        checkGLError("After Main Screen Clear");
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        bool outputNodeDrives = false;
        Effect* finalOutputEffect = nullptr;
        // A scene swap or a rejected cycle must not present textures from nodes this frame no longer owns.
        if (!cyclicSchedule && g_sceneEpoch.QueueUsable()) {
            finalOutputEffect = PresentedEffect(&outputNodeDrives);
            if (!finalOutputEffect && !renderQueue.empty())
                finalOutputEffect = renderQueue.back();
        }

        UpdateDisplayFit(display_w, display_h);

        const bool offlineCapture = g_videoRecorder.is_recording() && g_recordingSession.active()
            && g_recordingSession.frozen().offline && g_offlineCapturePending;
        const bool captureThisFrame = g_videoRecorder.is_recording() && g_recordingSession.active()
            && (offlineCapture || (!g_recordingSession.frozen().offline && recordTick));

        GLuint displayTextureID = 0;
        if (finalOutputEffect) {
            checkGLError("Before Final RenderFullscreenTexture");
            GLuint finalTextureID = finalOutputEffect->GetOutputTexture();
            // A blend only replaces a selection-driven picture. A Scene Output pin still wins,
            // which is the Cut behaviour. Both nodes were already rendered into their own FBOs.
            if (g_transitions.IsActive()) {
                if (!outputNodeDrives && g_transitions.Target() == g_selectedEffect) {
                    float transitionStep = deltaTime;
                    if (realtimeRecording)
                        transitionStep = recordTick ? (1.0f / 60.0f) : 0.0f;
                    const GLuint blended = g_transitions.Compose(transitionStep);
                    if (blended != 0)
                        finalTextureID = blended;
                } else {
                    g_transitions.Cancel();
                }
            }
            g_lastShownEffect = (!outputNodeDrives && g_transitions.IsActive() && g_transitions.Target() != nullptr)
                ? g_transitions.Target()
                : finalOutputEffect;

            displayTextureID = finalTextureID;
            // add_video_frame_from_pbo reads the default framebuffer at the take's full
            // frame size. A letterboxed blit would crop or pad the file, so a capture
            // tick is always drawn into the whole window first, then fitted for display.
            if (captureThisFrame)
                glViewport(0, 0, display_w, display_h);
            else
                ApplyDisplayViewport(display_w, display_h);
            g_renderer.RenderFullscreenTexture(finalTextureID);
            checkGLError("After Final RenderFullscreenTexture");
        } else {
            if (!g_no_output_logged) {
                std::cout << "No finalOutputEffect determined for rendering." << std::endl;
                g_no_output_logged = true;
            }
        }

        if (captureThisFrame) {
            if (offlineCapture)
                g_videoRecorder.set_capture_tick(g_offlineClock.current().tick);
            g_videoRecorder.add_video_frame_from_pbo(1.0f / 60.0f);
            if (offlineCapture && g_videoRecorder.is_recording()) {
                g_offlineClock.advance();
                g_offlineCapturePending = false;
            }
            if (displayTextureID != 0 && DisplayFitIsLetterboxed(display_w, display_h)) {
                glViewport(0, 0, display_w, display_h);
                glClear(GL_COLOR_BUFFER_BIT);
                ApplyDisplayViewport(display_w, display_h);
                g_renderer.RenderFullscreenTexture(displayTextureID);
            }
        }
        if (g_recordingStopRequested || g_videoRecorder.has_terminal_error())
            finishRecordingTake();

        glDisable(GL_BLEND);
        checkGLError("After Disabling Blend, Before ImGui Render");
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
        // The output window copies the texture this frame already drew. The shader runs once.
        PresentOutputWindow(displayTextureID, display_w, display_h);
        glfwPollEvents();
    }

    glfwSetMonitorCallback(g_prevMonitorCallback);
    g_prevMonitorCallback = nullptr;
    LogOutputSettings(SaveOutputWindowSettings(g_output.settings));
    DestroyOutputWindow();
    ReleaseOutputBlitProgram();

#ifdef RAYMARCHVIBE_HAS_MIDI
    // Every lit LED goes dark before the port closes.
    ShutdownMidiLeds();
#endif
    g_scene.clear();
    g_transitions.Shutdown();
    finishRecordingTake();
    g_audioSystem.Shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImNodes::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}

namespace {

struct GlfwKeyQuery {
    GLFWwindow* window = nullptr;
};

bool GlfwKeyIsDown(int key, void* user) {
    const GlfwKeyQuery* query = static_cast<const GlfwKeyQuery*>(user);
    if (query == nullptr || query->window == nullptr || key < 0)
        return false;
    return glfwGetKey(query->window, key) == GLFW_PRESS;
}

void PollBindListen(GLFWwindow* window, bool textInput, bool& committedThisFrame) {
    static bool wasDown[GLFW_KEY_LAST + 1] = {};
    ShaderEffect* target = nullptr;
    if (g_bindSession.Listening()) {
        target = dynamic_cast<ShaderEffect*>(FindEffectById(g_bindSession.NodeId()));
        if (target == nullptr)
            g_performKeyStatus = g_bindSession.Cancel();
    }
    for (int key = GLFW_KEY_SPACE; key <= GLFW_KEY_LAST; ++key) {
        const bool down = glfwGetKey(window, key) == GLFW_PRESS;
        const bool pressed = down && !wasDown[key];
        wasDown[key] = down;
        if (!pressed || key == GLFW_KEY_ESCAPE || textInput || target == nullptr || !g_bindSession.Listening())
            continue;
        const BindOffer offer = g_bindSession.OnKeyPress(key, target->Keybinds());
        if (!offer.status.empty())
            g_performKeyStatus = offer.status;
        if (offer.committed)
            committedThisFrame = true;
    }
}

void RampActiveShader(GLFWwindow* window, float deltaTime, bool textInput) {
    auto* shader = dynamic_cast<ShaderEffect*>(FindEffectById(g_performLayout.ActiveNodeId()));
    if (shader == nullptr)
        return;
    const bool shift = glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS
        || glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
    const bool ctrl = glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS
        || glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
    GlfwKeyQuery query;
    query.window = window;
    shader->RampHeldKeys(deltaTime, shift, ctrl, textInput, GlfwKeyIsDown, &query, g_performKeyStatus);
}

} // namespace

// All callbacks and other helpers here
void processInput(GLFWwindow *window, float deltaTime) {
    const bool textInput = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput;
    // Escape still closes the window while a text field is focused.
    // During a bind it cancels the bind instead, including for the rest of that hold.
    // Escape on the output window only closes that window. Focus then returns here
    // while the key is still down, and that same hold must not quit the app.
    const bool escapeOnMain = glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS;
    const bool escapeOnOutput = g_output.window != nullptr
        && glfwGetKey(g_output.window, GLFW_KEY_ESCAPE) == GLFW_PRESS;
    if (g_output.ignoreEscapeUntilRelease && !escapeOnMain && !escapeOnOutput)
        g_output.ignoreEscapeUntilRelease = false;
    const bool escapeDown = escapeOnMain && !g_output.ignoreEscapeUntilRelease;
    if (!escapeDown)
        g_escapeConsumedByBind = false;
    else if (g_bindSession.Listening() || g_midiLearn.Listening() || g_playlistMidiLearn != PlaylistMidiListen::None) {
        const bool keyListen = g_bindSession.Listening();
        const bool midiListen = g_midiLearn.Listening();
        const bool playlistListen = g_playlistMidiLearn != PlaylistMidiListen::None;
        if (keyListen)
            g_performKeyStatus = g_bindSession.Cancel();
        if (midiListen)
            g_performKeyStatus = g_midiLearn.Cancel();
        if (playlistListen) {
            g_playlistMidiLearn = PlaylistMidiListen::None;
            if (!keyListen && !midiListen)
                g_performKeyStatus = "MIDI learn cancelled";
        }
        g_escapeConsumedByBind = true;
    } else if (!g_escapeConsumedByBind)
        glfwSetWindowShouldClose(window, true);

    if (g_bindSession.Listening() || g_midiLearn.Listening())
        g_playlistMidiLearn = PlaylistMidiListen::None;
    const bool playlistBindListening = g_bindSession.Listening() || g_midiLearn.Listening()
        || g_playlistMidiLearn != PlaylistMidiListen::None;

    static KeyLatch spaceLatch;
    if (spaceLatch.Poll(glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS,
                        ShortcutAllowed(ShortcutKey::Space, textInput, false)))
        g_showGui = !g_showGui;

    static KeyLatch f1Latch;
    if (f1Latch.Poll(glfwGetKey(window, GLFW_KEY_F1) == GLFW_PRESS,
                     ShortcutAllowed(ShortcutKey::F1, textInput, false))) {
        if (g_videoRecorder.is_recording())
            g_recordingStopRequested = true;
        else
            requestStartRecording();
    }

    static KeyLatch f2Latch;
    if (f2Latch.Poll(glfwGetKey(window, GLFW_KEY_F2) == GLFW_PRESS,
                     ShortcutAllowed(ShortcutKey::F2, textInput, false)))
        g_performLayout.ToggleGraph();

    static KeyLatch f3Latch;
    if (f3Latch.Poll(glfwGetKey(window, GLFW_KEY_F3) == GLFW_PRESS,
                     ShortcutAllowed(ShortcutKey::F3, textInput, false)))
        g_showAudioWindow = !g_showAudioWindow;

    static KeyLatch f4Latch;
    if (f4Latch.Poll(glfwGetKey(window, GLFW_KEY_F4) == GLFW_PRESS,
                     ShortcutAllowed(ShortcutKey::F4, textInput, false)))
        g_showFpsMeter = !g_showFpsMeter;

    static KeyLatch f6Latch;
    if (f6Latch.Poll(glfwGetKey(window, GLFW_KEY_F6) == GLFW_PRESS,
                     ShortcutAllowed(ShortcutKey::F6, textInput, false)))
        g_performLayout.ToggleHelp();

    static KeyLatch f7Latch;
    if (f7Latch.Poll(glfwGetKey(window, GLFW_KEY_F7) == GLFW_PRESS,
                     ShortcutAllowed(ShortcutKey::F7, textInput, false)))
        g_performLayout.ToggleKeyMap();

    auto liveShaderOwnsKey = [](int key) {
        auto* shader = dynamic_cast<ShaderEffect*>(FindEffectById(g_performLayout.ActiveNodeId()));
        if (shader == nullptr)
            return false;
        return !shader->Keybinds().OwnerDisplayName(shader->id, key, "").empty();
    };
    const bool playlistKeys = !textInput && !playlistBindListening;

    static KeyLatch f8Latch;
    if (f8Latch.Poll(glfwGetKey(window, GLFW_KEY_F8) == GLFW_PRESS,
                     ShortcutAllowed(ShortcutKey::F8, textInput, false)
                         && !playlistBindListening
                         && !liveShaderOwnsKey(GLFW_KEY_F8)))
        TogglePlaylistSidebar();

    const bool f9OnMain = glfwGetKey(window, GLFW_KEY_F9) == GLFW_PRESS;
    const bool f9OnOutput = g_output.window != nullptr
        && glfwGetKey(g_output.window, GLFW_KEY_F9) == GLFW_PRESS;
    if (g_output.ignoreF9UntilRelease && !f9OnMain && !f9OnOutput)
        g_output.ignoreF9UntilRelease = false;
    static KeyLatch f9Latch;
    if (f9Latch.Poll(f9OnMain,
                     !g_output.ignoreF9UntilRelease
                         && ShortcutAllowed(ShortcutKey::F9, textInput, false)
                         && !playlistBindListening
                         && !liveShaderOwnsKey(GLFW_KEY_F9)))
        SetOutputOpen(!g_output.settings.open);

    static KeyLatch playlistLeftLatch;
    static KeyLatch playlistRightLatch;
    static KeyLatch playlistPageUpLatch;
    static KeyLatch playlistPageDownLatch;
    if (playlistLeftLatch.Poll(glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS,
                               playlistKeys && !liveShaderOwnsKey(GLFW_KEY_LEFT)))
        PlaylistStep(-1);
    if (playlistRightLatch.Poll(glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS,
                                playlistKeys && !liveShaderOwnsKey(GLFW_KEY_RIGHT)))
        PlaylistStep(1);
    if (playlistPageUpLatch.Poll(glfwGetKey(window, GLFW_KEY_PAGE_UP) == GLFW_PRESS,
                                 playlistKeys && !liveShaderOwnsKey(GLFW_KEY_PAGE_UP)))
        PlaylistStep(-1);
    if (playlistPageDownLatch.Poll(glfwGetKey(window, GLFW_KEY_PAGE_DOWN) == GLFW_PRESS,
                                   playlistKeys && !liveShaderOwnsKey(GLFW_KEY_PAGE_DOWN)))
        PlaylistStep(1);

    bool committedThisFrame = false;
    PollBindListen(window, textInput, committedThisFrame);
    // A key that just finished a bind does not also ramp on that same frame.
    // Ramp stays off for the whole listen, so a refused key does not move another slider.
    if (!g_bindSession.Listening() && !committedThisFrame)
        RampActiveShader(window, deltaTime, textInput);
    // MIDI is not paused for a text field. A hardware fader should keep moving the target.
    DrainMidiInput();
    UpdatePlaylistAutoplay();
    UpdateMidiLeds();
}
void framebuffer_size_callback(GLFWwindow* window, int width, int height) {
    (void)window;
    glViewport(0, 0, width, height);
    // Cancel the blend before a node framebuffer is retired, so the blend
    // cannot keep a texture name this resize deletes. A non-positive size
    // leaves both the blend targets and the node targets alone.
    g_transitions.Resize(width, height);
    for (const auto& effect_ptr : g_scene) {
        if (auto* se = dynamic_cast<ShaderEffect*>(effect_ptr.get())) {
            se->ResizeFrameBuffer(width, height);
        }
    }
}
void mouse_cursor_position_callback(GLFWwindow* window, double xpos, double ypos) {
    (void)window;
    ImGuiIO& io = ImGui::GetIO();
    if (AppMayReadPointer(io.WantCaptureMouse)) {
        if (g_cameraControlsEnabled) {
            float xoffset = xpos - g_lastMouseX;
            float yoffset = g_lastMouseY - ypos; // reversed since y-coordinates go from top to bottom
            g_lastMouseX = xpos;
            g_lastMouseY = ypos;

            if (g_cameraGestures.Dragging()) { // Right-click drag to pan target
                float sensitivity = 0.005f;
                xoffset *= sensitivity;
                yoffset *= sensitivity;

                // Calculate camera position to get view-aligned axes
                glm::vec3 cameraPos;
                cameraPos.x = g_cameraTarget.x + g_cameraRadius * sin(g_cameraPolar) * cos(g_cameraAzimuth);
                cameraPos.y = g_cameraTarget.y + g_cameraRadius * cos(g_cameraPolar);
                cameraPos.z = g_cameraTarget.z + g_cameraRadius * sin(g_cameraPolar) * sin(g_cameraAzimuth);

                glm::vec3 viewDir = glm::normalize(g_cameraTarget - cameraPos);
                glm::vec3 right = glm::normalize(glm::cross(viewDir, glm::vec3(0.0f, 1.0f, 0.0f)));
                glm::vec3 up = glm::normalize(glm::cross(right, viewDir));

                g_cameraTarget -= right * xoffset;
                g_cameraTarget += up * yoffset;

            } else if (g_cameraGestures.Tilting()) { // Left-click drag to orbit
                float sensitivity = 0.005f;
                xoffset *= sensitivity;
                yoffset *= sensitivity;

                g_cameraAzimuth -= xoffset;
                g_cameraPolar += yoffset;

                // Clamp polar angle to avoid flipping
                g_cameraPolar = glm::clamp(g_cameraPolar, 0.1f, glm::pi<float>() - 0.1f);
            } else if (g_cameraGestures.RotatingLight()) { // Ctrl + Left-click drag to orbit light
                float sensitivity = 0.005f;
                xoffset *= sensitivity;
                yoffset *= sensitivity;

                g_lightAzimuth -= xoffset;
                g_lightPolar += yoffset;

                // Clamp polar angle to avoid flipping
                g_lightPolar = glm::clamp(g_lightPolar, 0.1f, glm::pi<float>() - 0.1f);
            }
        } else {
            int width = 0;
            int height = 0;
            glfwGetWindowSize(window, &width, &height);
            MapCursorToIMouse(static_cast<float>(xpos), static_cast<float>(ypos),
                              static_cast<float>(width), static_cast<float>(height),
                              g_displayFitWinX, g_displayFitWinY, g_displayFitWinW, g_displayFitWinH,
                              g_mouseState[0], g_mouseState[1]);
        }
    }
}
void mouse_button_callback(GLFWwindow* window, int button, int action, int mods) {
    ImGuiIO& io = ImGui::GetIO();
    if (action != GLFW_PRESS && action != GLFW_RELEASE)
        return;

    const bool shaderBefore = g_cameraGestures.ShaderMouse();
    GestureInput input;
    input.event = action == GLFW_PRESS ? GestureEvent::Press : GestureEvent::Release;
    input.button = button == GLFW_MOUSE_BUTTON_LEFT ? PointerButton::Left
        : button == GLFW_MOUSE_BUTTON_RIGHT ? PointerButton::Right
        : PointerButton::Other;
    input.controlDown = (mods & GLFW_MOD_CONTROL) != 0;
    input.imguiWantsMouse = io.WantCaptureMouse;
    input.cameraControlsEnabled = g_cameraControlsEnabled;
    g_cameraGestures.Apply(input);

    if (shaderBefore && !g_cameraGestures.ShaderMouse())
        ReleaseShaderMouse();
    if (!shaderBefore && g_cameraGestures.ShaderMouse()) {
        g_mouseState[2] = g_mouseState[0];
        g_mouseState[3] = g_mouseState[1];
    }
    if (action == GLFW_PRESS && (g_cameraGestures.Dragging() || g_cameraGestures.Tilting() || g_cameraGestures.RotatingLight()))
        glfwGetCursorPos(window, &g_lastMouseX, &g_lastMouseY);
}

void window_focus_callback(GLFWwindow* window, int focused) {
    (void)window;
    if (focused == GLFW_FALSE)
        EndCameraGestures(GestureEvent::FocusLost);
}

void scroll_callback(GLFWwindow* window, double xoffset, double yoffset)
{
    (void)window; (void)xoffset;
    ImGuiIO& io = ImGui::GetIO();
    if (AppMayReadPointer(io.WantCaptureMouse)) {
        if (g_cameraControlsEnabled) {
            float sensitivity = 0.5f;
            g_cameraRadius -= (float)yoffset * sensitivity;
            if (g_cameraRadius < 0.1f) {
                g_cameraRadius = 0.1f;
            }
        }
    }
}

TextEditor::ErrorMarkers ParseGlslErrorLog(const std::string& log) {
    TextEditor::ErrorMarkers markers;
    std::stringstream ss(log);
    std::string line;
    std::regex r(R"((\d+):(\d+)\s*:\s*(.*))");
    std::regex r2(R"(ERROR:\s*(\d+):(\d+)\s*:)");
    std::smatch m;
    auto trim_local = [](const std::string& s){ auto f=s.find_first_not_of(" \t\r\n"); return (f==std::string::npos)?"":s.substr(f, s.find_last_not_of(" \t\r\n")-f+1);};
    while(std::getline(ss, line)) {
        if(std::regex_search(line, m, r) && m.size() > 2) {
            try { markers[std::stoi(m[2].str())] = trim_local(m[3].str()); } 
            catch (const std::invalid_argument& ia) { /* g_consoleLog += "GLSL Parser: Invalid argument for stoi: " + std::string(ia.what()) + "\n"; */ }
            catch (const std::out_of_range& oor) { /* g_consoleLog += "GLSL Parser: Out of range for stoi: " + std::string(oor.what()) + "\n"; */ }
        } else if (std::regex_search(line, m, r2) && m.size() > 2) {
             try { markers[std::stoi(m[2].str())] = trim_local(line); } 
             catch (const std::invalid_argument& ia) { /* g_consoleLog += "GLSL Parser: Invalid argument for stoi: " + std::string(ia.what()) + "\n"; */ }
             catch (const std::out_of_range& oor) { /* g_consoleLog += "GLSL Parser: Out of range for stoi: " + std::string(oor.what()) + "\n"; */ }
        }
    }
    return markers;
}
void ClearErrorMarkers() {
    g_editor.SetErrorMarkers(TextEditor::ErrorMarkers());
}
std::vector<Effect*> GetRenderOrder(const std::vector<Effect*>& activeEffects, std::string& error) {
    return OrderScene(activeEffects, error);
}

static void RenderHotReloadPrompt() {
    if (g_hotReloadAskNode >= 0)
        ImGui::OpenPopup("Reload Shader?");
    if (!ImGui::BeginPopupModal("Reload Shader?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    ImGui::TextWrapped("The shader file changed on disk, and the editor has unsaved changes. Reload and discard those edits?");
    ImGui::Separator();
    if (ImGui::Button("Reload", ImVec2(120, 0))) {
        if (auto* se = dynamic_cast<ShaderEffect*>(FindEffectById(g_hotReloadAskNode))) {
            se->CheckForUpdatesAndReload();
            if (g_selectedEffect == se) {
                const std::string& compileLog = se->GetCompileErrorLog();
                const bool failed = !se->LastApplyCommitted()
                    || (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos);
                if (failed) {
                    if (!se->UnappliedDraft().empty())
                        g_editor.SetText(se->UnappliedDraft());
                    g_editor.SetErrorMarkers(ParseGlslErrorLog(compileLog));
                } else {
                    g_editor.SetText(se->GetShaderSource());
                    g_editorSession.ReplaceFromDisk(se->GetShaderSource());
                    ClearErrorMarkers();
                }
            }
        }
        g_hotReloadAskNode = -1;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep edits", ImVec2(120, 0))) {
        g_hotReloadDeclinedNode = g_hotReloadAskNode;
        g_hotReloadDeclinedStamp = g_hotReloadAskStamp;
        g_hotReloadAskNode = -1;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}
    
    void drop_callback(GLFWwindow* window, int count, const char** paths) {
        // Rate limiting: prevent rapid drag operations
        auto now = std::chrono::steady_clock::now();
        if (now - g_last_drop_time < g_drop_cooldown) {
            std::cout << "[DROP] Ignoring rapid consecutive drop - rate limited" << std::endl;
            return; // Ignore drops that are too close together
        }
        g_last_drop_time = now;

        std::lock_guard<std::mutex> lock(g_dropped_files_mutex);
        double xpos, ypos;
        glfwGetCursorPos(window, &xpos, &ypos);
        ImVec2 drop_pos = ImVec2((float)xpos, (float)ypos);

        for (int i = 0; i < count; i++) {
            std::filesystem::path p = paths[i];
            if (p.extension() == ".frag") {
                try {
                    // Validate file exists
                    if (!std::filesystem::exists(p)) {
                        std::cout << "[DROP ERROR] File does not exist: " << p.string() << std::endl;
                        g_consoleLog += "ERROR: Dropped file does not exist: " + p.string() + "\n";
                        continue;
                    }

                    // Validate file size (reasonable limit to prevent massive strings)
                    auto file_size = std::filesystem::file_size(p);
                    const size_t MAX_SHADER_SIZE = 10 * 1024 * 1024; // 10MB limit
                    if (file_size > MAX_SHADER_SIZE) {
                        std::cout << "[DROP ERROR] File too large (" << file_size << " bytes): " << p.string() << std::endl;
                        g_consoleLog += "ERROR: Shader file too large (" + std::to_string(file_size) + " bytes, max " + std::to_string(MAX_SHADER_SIZE) + "): " + p.filename().string() + "\n";
                        continue;
                    }

                    // Validate file is readable
                    std::ifstream test_file(p, std::ios::binary);
                    if (!test_file.is_open()) {
                        std::cout << "[DROP ERROR] Cannot read file: " << p.string() << std::endl;
                        g_consoleLog += "ERROR: Cannot read dropped file: " + p.filename().string() + "\n";
                        continue;
                    }
                    test_file.close();

                    std::cout << "[DROP] Validated shader file: " << p.string() << " (" << file_size << " bytes)" << std::endl;

                    g_dropped_files_queue.push_back({p.string(), drop_pos});
                }
                catch (const std::filesystem::filesystem_error& e) {
                    std::cout << "[DROP ERROR] Filesystem error for " << paths[i] << ": " << e.what() << std::endl;
                    g_consoleLog += "ERROR: Filesystem error checking dropped file '" + std::string(paths[i]) + "': " + std::string(e.what()) + "\n";
                }
                catch (const std::exception& e) {
                    std::cout << "[DROP ERROR] Unexpected error validating " << paths[i] << ": " << e.what() << std::endl;
                    g_consoleLog += "ERROR: Unexpected validation error for dropped file '" + std::string(paths[i]) + "': " + std::string(e.what()) + "\n";
                }
            }
        }
    }
    void SaveScene(const std::string& filePath) {
        nlohmann::json sceneJson;

        // Serialize TimelineState
    sceneJson["timelineState"] = g_timelineState; // Uses to_json for TimelineState
    WriteTransitionObject(sceneJson["transition"], g_transitions.Global(), false);
    WriteSceneGlide(sceneJson, g_glidePercent);
    WriteSceneMidiDevice(sceneJson, g_midiDeviceName);
    sceneJson["playlist"] = g_playlist.ToJson();

    SeedSceneTracks();
    // Serialize actual effects from g_scene
    sceneJson["effects"] = nlohmann::json::array();
    for(const auto& effect_ptr : g_scene) { // Changed variable name for clarity
        if(effect_ptr) {
            sceneJson["effects"].push_back(effect_ptr->Serialize());
        }
    }
    const std::string serialized = sceneJson.dump(4) + "\n";
    bool editorBound = false;
    std::string appliedSource;
    std::string editorText = g_editorSession.Text();
    if (auto* boundShader = dynamic_cast<ShaderEffect*>(FindEffectById(g_editorSession.BoundNodeId()))) {
        editorBound = true;
        appliedSource = boundShader->GetShaderSource();
        if (g_selectedEffect != nullptr && g_selectedEffect->id == boundShader->id)
            editorText = g_editor.GetText();
    }
    const SceneSavePlan plan = PlanSceneSave(filePath, editorBound, appliedSource, editorText);
    std::string writeError;
    if (!WritePlannedFiles(plan, serialized, writeError)) {
        g_consoleLog = "Error: " + writeError;
        return;
    }
    g_consoleLog = "Scene saved to: " + filePath;
    if (!plan.notice.empty())
        g_consoleLog += "\n" + plan.notice;
}
void LoadScene(const std::string& filePath) {
    std::ifstream input(filePath);
    if (!input.is_open()) {
        g_consoleLog = "Error: Could not open scene file: " + filePath;
        return;
    }
    std::stringstream buffer;
    buffer << input.rdbuf();

    nlohmann::json sceneJson;
    try {
        sceneJson = nlohmann::json::parse(buffer.str());
    } catch (const nlohmann::json::exception&) {
        sceneJson = nlohmann::json();
    }

    // A missing Image Loader file keeps the node. An empty path still fails inside the parser.
    const ParseResult parsed = ParseSceneText(buffer.str(), [](const std::string& path) {
        std::error_code ec;
        return std::filesystem::is_regular_file(path, ec);
    }, false);
    if (!parsed.ok) {
        g_consoleLog = parsed.error.empty() ? "The scene was not replaced." : parsed.error;
        return;
    }

    SceneDocument document = parsed.document;
    std::string locatorNotes;
    std::error_code cwdError;
    const std::string currentFolder = std::filesystem::current_path(cwdError).string();
    const std::string sceneFolder = std::filesystem::path(filePath).parent_path().string();
    for (NodeSpec& spec : document.nodes) {
        if (spec.type != "ShaderEffect" || !spec.raw.contains("sourceFilePath") || !spec.raw["sourceFilePath"].is_string())
            continue;
        LocateRequest request;
        request.locator = spec.raw["sourceFilePath"].get<std::string>();
        request.sceneFolder = sceneFolder;
        request.currentFolder = currentFolder;
        const LocateResult located = ResolveShaderLocator(request, [](const std::string& path) {
            std::error_code existsError;
            return std::filesystem::is_regular_file(path, existsError);
        });
        if (located.ok)
            spec.raw["sourceFilePath"] = located.path;
        if (!located.warning.empty())
            locatorNotes += located.warning + "\n";
        else if (!located.ok && !located.error.empty() && located.error != "Not a file locator.")
            locatorNotes += located.error + "\n";
    }

    std::vector<std::unique_ptr<Effect>> candidate;
    std::string buildError;
    if (!BuildSceneEffects(document, static_cast<int>(SCR_WIDTH), static_cast<int>(SCR_HEIGHT), candidate, buildError)) {
        g_consoleLog = buildError.empty() ? "The scene was not replaced." : buildError;
        return;
    }

    // Cancel the blend before the old nodes are destroyed. Do not touch g_scene until the candidate is complete.
    g_transitions.Cancel();
    g_lastShownEffect = nullptr;
    g_editorSession.CancelRequests("Scene was replaced.");
    g_nodes_to_delete.clear();
    g_sceneEpoch.NoteCommitted();
    g_selectedEffect = nullptr;
    g_performLayout.AssignActiveNode(kNoPerformNode);
    g_selectedTimelineKey = -1;
    g_timelineDrag.Cancel();
    g_scene.swap(candidate);
    SeedSceneTracks();

    std::unordered_map<int, int> fileToRuntime;
    const size_t playlistCount = std::min(document.nodes.size(), g_scene.size());
    for (size_t index = 0; index < playlistCount; ++index) {
        if (g_scene[index])
            fileToRuntime[document.nodes[index].fileId] = g_scene[index]->id;
    }
    g_playlist = PlaylistModel::FromJson(sceneJson.value("playlist", nlohmann::json()));
    g_playlist.RewriteEffectIds(fileToRuntime);
    PrunePlaylist();
    g_playlistMidiLearn = PlaylistMidiListen::None;
    g_transitions.ClearNextOverride();

    if (parsed.document.hasTimeline)
        g_timelineState = parsed.document.timeline;
    g_transitions.Global() = parsed.document.hasTransition ? parsed.document.transition : TransitionSettings{};
    g_glidePercent = ReadSceneGlidePercent(sceneJson);
    ShaderEffect::SetGlidePercent(g_glidePercent);
    const std::string midiDevice = ReadSceneMidiDevice(sceneJson);
#ifdef RAYMARCHVIBE_HAS_MIDI
    // A scene with no device stays on None and does not replace the status line.
    // A named port is opened, and a missing port falls back to None.
    g_ledMirror.Forget();
    if (midiDevice.empty()) {
        ShutdownMidiLeds();
        g_midiInput.Close();
        g_midiDeviceName.clear();
    } else {
        OpenMidiDevice(midiDevice);
    }
#else
    g_midiDeviceName = midiDevice;
#endif

    if (!SceneHasShader(parsed.document)) {
        g_editor.SetText("");
        ClearErrorMarkers();
        g_editorSession.ClearForEmptyScene();
    } else {
        for (const auto& effect : g_scene) {
            if (auto* se = dynamic_cast<ShaderEffect*>(effect.get())) {
                g_selectedEffect = se;
                g_performLayout.AssignActiveNode(se->id);
                const std::string shown = EditorTextForShader(*se);
                g_editor.SetText(shown);
                g_editorSession.BindShader(se->id, se->GetSourceFilePath(), shown);
                ClearErrorMarkers();
                const std::string& compileLog = se->GetCompileErrorLog();
                if (!compileLog.empty() && compileLog.find("Successfully") == std::string::npos && compileLog.find("applied successfully") == std::string::npos)
                    g_editor.SetErrorMarkers(ParseGlslErrorLog(compileLog));
                break;
            }
        }
    }

    int max_id = 0;
    for (const auto& effect_ptr : g_scene) {
        if (effect_ptr && effect_ptr->id > max_id)
            max_id = effect_ptr->id;
    }
    Effect::UpdateNextId(max_id + 1);
    g_consoleLog = "Scene loaded from: " + filePath;
    if (!locatorNotes.empty())
        g_consoleLog += "\n" + locatorNotes;
    for (const auto& effect_ptr : g_scene) {
        if (effect_ptr && !effect_ptr->LoadNotice().empty())
            g_consoleLog += effect_ptr->LoadNotice() + "\n";
    }
}
