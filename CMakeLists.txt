cmake_minimum_required(VERSION 3.15)
project(RaymarchVibe LANGUAGES C CXX)



set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)

include(FetchContent)
include(ExternalProject)

# --- GLM (OpenGL Mathematics, header-only) --------------------------------
# GLM is used by src/main.cpp, src/ShaderEffect.cpp, include/ColorPaletteGenerator.h
# and include/ShaderParser.h. It is checked before the other dependencies so a
# missing GLM fails fast instead of after several minutes of downloading.
option(RAYMARCHVIBE_FETCH_GLM
       "Download GLM with FetchContent when no system GLM installation is found" ON)
set(RAYMARCHVIBE_GLM_TAG "1.0.1" CACHE STRING "g-truc/glm tag to fetch when no system GLM is found")

find_package(glm QUIET)
set(RAYMARCHVIBE_GLM_DESC "system install")

if(NOT glm_FOUND AND NOT TARGET glm::glm AND RAYMARCHVIBE_FETCH_GLM)
  set(RAYMARCHVIBE_GLM_DESC "fetched ${RAYMARCHVIBE_GLM_TAG} via FetchContent")
  message(STATUS "No system GLM found; fetching glm ${RAYMARCHVIBE_GLM_TAG} from GitHub.")
  FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG ${RAYMARCHVIBE_GLM_TAG}
  )
  FetchContent_MakeAvailable(glm)
  # Older GLM releases only define the `glm` target; provide the imported name
  # the rest of this file links against.
  if(NOT TARGET glm::glm AND DEFINED glm_SOURCE_DIR)
    add_library(glm::glm INTERFACE IMPORTED GLOBAL)
    set_target_properties(glm::glm PROPERTIES
      INTERFACE_INCLUDE_DIRECTORIES "${glm_SOURCE_DIR}")
  endif()
endif()

if(NOT TARGET glm::glm)
  message(FATAL_ERROR
    "GLM (OpenGL Mathematics) is required by RaymarchVibe but was not found.\n"
    "Install it, e.g.:\n"
    "  Debian/Ubuntu: sudo apt install libglm-dev\n"
    "  Fedora:        sudo dnf install glm-devel\n"
    "  Arch:          sudo pacman -S glm\n"
    "  macOS:         brew install glm\n"
    "Or re-run CMake with -DRAYMARCHVIBE_FETCH_GLM=ON (the default) to download it "
    "automatically, or point CMake at an existing install with -Dglm_DIR=<dir>.")
endif()

FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

# ImGuiColorTextEdit
FetchContent_Declare(
  ImGuiColorTextEdit
  GIT_REPOSITORY https://github.com/BalazsJako/ImGuiColorTextEdit.git
  GIT_TAG 0a88824f7de8d0bd11d8419066caa7d3469395c4 # Pinned to latest master commit as v2.1 tag not found
)
FetchContent_MakeAvailable(ImGuiColorTextEdit)

option(RAYMARCHVIBE_ENABLE_SSL "Enable SSL support for httplib (requires OpenSSL)" ON)

FetchContent_Declare(
  httplib_fetch
  GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
  GIT_TAG v0.15.3
)
# FetchContent_MakeAvailable should handle population for header-only libraries if set up correctly by the lib
FetchContent_MakeAvailable(httplib_fetch) # Simpler way if httplib's CMake supports it
# If httplib_fetch doesn't create a target, direct include is still needed.
# For now, assume FetchContent_MakeAvailable might not add include dirs for all header-only libs.
include_directories(${httplib_fetch_SOURCE_DIR})


FetchContent_Declare(
  glfw
  GIT_REPOSITORY https://github.com/glfw/glfw.git
  GIT_TAG 3.4 # GLFW 3.4 is fine, could update to 3.4 if desired, but 3.3 is often a baseline
)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE) # Don't build examples
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)  # Don't build tests
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)   # Don't build docs

set(CMAKE_POLICY_DEFAULT_CMP0077 NEW) # Policy for FetchContent with modern GLFW

FetchContent_GetProperties(glfw)
if(NOT glfw_POPULATED)
  FetchContent_Populate(glfw)

  set(GLFW_SRC_CMAKELIST_PATH "${glfw_SOURCE_DIR}/src/CMakeLists.txt")
  message(STATUS "Attempting to patch GLFW CMakeLists.txt at: ${GLFW_SRC_CMAKELIST_PATH}")

  if(EXISTS ${GLFW_SRC_CMAKELIST_PATH})
      message(STATUS "File exists. Reading content.")
      file(READ ${GLFW_SRC_CMAKELIST_PATH} GLFW_SRC_CMAKELIST_CONTENT)
      set(ORIGINAL_CONTENT "${GLFW_SRC_CMAKELIST_CONTENT}")

      # Match an already-commented line too, and write exactly one '#'. A plain string
      # replace also matches the text inside '#message', so every configure added another '#'.
      foreach(glfw_header_error
          "RandR headers not found; install libxrandr development package"
          "Xinerama headers not found; install libxinerama development package"
          "XKB headers not found; install X11 development package"
          "Xcursor headers not found; install libxcursor development package"
          "XInput headers not found; install libxi development package"
          "X Shape headers not found; install libxext development package")
        string(REGEX REPLACE
          "#*message\\(FATAL_ERROR \"${glfw_header_error}\"\\)"
          "#message(FATAL_ERROR \"${glfw_header_error}\")"
          GLFW_SRC_CMAKELIST_CONTENT "${GLFW_SRC_CMAKELIST_CONTENT}")
      endforeach()

      if(NOT "${GLFW_SRC_CMAKELIST_CONTENT}" STREQUAL "${ORIGINAL_CONTENT}")
          message(STATUS "Content was modified. Writing back to file.")
          file(WRITE ${GLFW_SRC_CMAKELIST_PATH} "${GLFW_SRC_CMAKELIST_CONTENT}")
          message(STATUS "File written.")
      elseif(NOT GLFW_SRC_CMAKELIST_CONTENT MATCHES "RandR headers not found")
          message(WARNING "Patching did not modify the content of glfw's CMakeLists.txt. The string to replace was likely not found.")
      else()
          message(STATUS "GLFW X11 header patch already applied.")
      endif()
  else()
      message(WARNING "Could not find glfw's CMakeLists.txt to patch at ${GLFW_SRC_CMAKELIST_PATH}")
  endif()
endif()
add_subdirectory(${glfw_SOURCE_DIR} ${glfw_BINARY_DIR})

FetchContent_Declare(
  imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.90.8 # Pinned to a specific tag
)
FetchContent_MakeAvailable(imgui)

# miniaudio
FetchContent_Declare(
  miniaudio
  GIT_REPOSITORY https://github.com/mackron/miniaudio.git
  
)
FetchContent_MakeAvailable(miniaudio) # This makes miniaudio_SOURCE_DIR available


# FFmpeg


# OpenH264 (BSD) replaces x264 (GPL) as the H.264 encoder.
# FFmpeg finds OpenH264 through pkg-config. A fresh checkout needs the OpenH264
# development package (headers in wels/, and the libopenh264.so linker name):
# Fedora openh264-devel, Debian/Ubuntu libopenh264-dev.
# This machine has the runtime library but not that package, so a local copy of
# the devel files can sit in <build>/openh264-dev (include/wels, lib64, pkgconfig).
find_path(OPENH264_INCLUDE_DIR NAMES wels/codec_api.h)
find_library(OPENH264_LIBRARY NAMES openh264)
set(OPENH264_PKG_CONFIG_PATH "$ENV{PKG_CONFIG_PATH}")
set(OPENH264_LINK_DIR "")
if(NOT OPENH264_INCLUDE_DIR OR NOT OPENH264_LIBRARY)
  # The test build uses its own build directory, so also look in <source>/build.
  set(_oh264_local "")
  foreach(_oh264_candidate "${CMAKE_CURRENT_BINARY_DIR}/openh264-dev" "${CMAKE_CURRENT_SOURCE_DIR}/build/openh264-dev")
    if(EXISTS "${_oh264_candidate}/include/wels/codec_api.h")
      set(_oh264_local "${_oh264_candidate}")
      break()
    endif()
  endforeach()
  if(_oh264_local)
    if(NOT OPENH264_INCLUDE_DIR)
      set(OPENH264_INCLUDE_DIR "${_oh264_local}/include")
    endif()
    foreach(_oh264_pc "${_oh264_local}/lib64/pkgconfig" "${_oh264_local}/lib/pkgconfig")
      if(EXISTS "${_oh264_pc}/openh264.pc")
        set(OPENH264_PKG_CONFIG_PATH "${_oh264_pc}")
        break()
      endif()
    endforeach()
    foreach(_oh264_lib "${_oh264_local}/lib64/libopenh264.so" "${_oh264_local}/lib/libopenh264.so")
      if(NOT OPENH264_LIBRARY AND EXISTS "${_oh264_lib}")
        set(OPENH264_LIBRARY "${_oh264_lib}")
        get_filename_component(OPENH264_LINK_DIR "${_oh264_lib}" DIRECTORY)
      endif()
    endforeach()
  endif()
endif()
if(NOT OPENH264_INCLUDE_DIR OR NOT OPENH264_LIBRARY)
  message(FATAL_ERROR "OpenH264 development files not found. Install the OpenH264 headers and linker library (Fedora: openh264-devel, Debian/Ubuntu: libopenh264-dev), or put a local copy in ${CMAKE_CURRENT_BINARY_DIR}/openh264-dev.")
endif()
message(STATUS "OpenH264: headers ${OPENH264_INCLUDE_DIR}, library ${OPENH264_LIBRARY}")

set(FFMPEG_INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg)





ExternalProject_Add(


    ffmpeg_project


    GIT_REPOSITORY https://github.com/FFmpeg/FFmpeg.git


    GIT_TAG n5.1.2


    UPDATE_COMMAND ""


    CONFIGURE_COMMAND ${CMAKE_COMMAND} -E env "PKG_CONFIG_PATH=${OPENH264_PKG_CONFIG_PATH}" <SOURCE_DIR>/configure 


        --prefix=${FFMPEG_INSTALL_DIR} 


        --disable-programs 


        --disable-doc 


        --disable-shared 


        --enable-static 


        --disable-everything 


        --enable-encoder=libopenh264


        --enable-libopenh264


        --enable-encoder=mpeg4 


        --enable-encoder=aac 


        --enable-encoder=alac 


        --enable-muxer=mp4 


        --enable-muxer=mov 


        --enable-protocol=file 


        --enable-avcodec 


        --enable-avformat 


        --enable-avutil 


        --enable-swresample 


        --enable-swscale 


        --extra-cflags="-fPIC" 


        --disable-x86asm 


        --disable-asm 


        --disable-vulkan 


        --disable-iconv 


        --disable-bzlib 


        --disable-lzma


    BUILD_COMMAND make -j4


    INSTALL_COMMAND make install


)





# Create imported target for FFmpeg


add_library(ffmpeg INTERFACE)


add_dependencies(ffmpeg ffmpeg_project)





target_include_directories(ffmpeg INTERFACE ${FFMPEG_INSTALL_DIR}/include)





# Find all the static libraries in the ffmpeg install lib dir


set(FFMPEG_LIBS


    ${FFMPEG_INSTALL_DIR}/lib/libavformat.a


    ${FFMPEG_INSTALL_DIR}/lib/libavcodec.a


    ${FFMPEG_INSTALL_DIR}/lib/libswscale.a


    ${FFMPEG_INSTALL_DIR}/lib/libswresample.a


    ${FFMPEG_INSTALL_DIR}/lib/libavutil.a


    ${OPENH264_LIBRARY}


    z


)

target_link_libraries(ffmpeg INTERFACE ${FFMPEG_LIBS})

add_library(glad_lib STATIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src/glad.c
)
target_include_directories(glad_lib PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)





find_package(OpenGL)
find_package(Threads REQUIRED)
find_package(ALSA)
if(ALSA_FOUND)
  message(STATUS "ALSA found: MIDI input enabled")
else()
  message(STATUS "ALSA not found: MIDI input disabled")
endif()

if(RAYMARCHVIBE_ENABLE_SSL)
  find_package(OpenSSL)
  if(OpenSSL_FOUND)
    message(STATUS "Found OpenSSL: ${OpenSSL_VERSION}")
    include_directories(SYSTEM ${OpenSSL_INCLUDE_DIR})
  else()
    message(WARNING "OpenSSL not found, but RAYMARCHVIBE_ENABLE_SSL is ON. Shadertoy fetching might fail for HTTPS or require disabling SSL in httplib.")
  endif()
endif()

add_executable(RaymarchVibe
  src/main.cpp
  src/InputOwnership.cpp
  src/PerformLayout.cpp
  src/OutputWindow.cpp
  src/PerformSliderControls.cpp
  src/SliderGroups.cpp
  src/SliderKeybinds.cpp
  src/SliderGlide.cpp
  src/ColourDial.cpp
  src/MidiMap.cpp
  src/Playlist.cpp
  src/TimelineModel.cpp
  src/PopupTarget.cpp
  src/ShaderEffect.cpp
  src/FramebufferAlloc.cpp
  src/ShaderClock.cpp
  src/ShaderPreprocess.cpp
  src/ShaderParser.cpp
  src/ColorPaletteGenerator.cpp
  src/Renderer.cpp          # <-- ADDED Renderer.cpp
  src/TransitionRenderer.cpp
  src/TransitionCache.cpp
  src/VideoRecorder.cpp
  src/RecordingSession.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp # Consider making this conditional for release builds
  ${imguicolortextedit_SOURCE_DIR}/TextEditor.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/vendor/imnodes/imnodes.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/vendor/ImGuiFileDialog/ImGuiFileDialog.cpp # Corrected path
  src/AudioSystem.cpp # Ensure this file defines MINIAUDIO_IMPLEMENTATION if using miniaudio header-only
  src/AudioDownmix.cpp
  src/AnalysisFreshness.cpp
  src/CaptureDeviceList.cpp
  src/LoadedMediaView.cpp
  src/Utils.cpp
  src/ShadertoyIntegration.cpp
  src/NodeTemplates.cpp
  src/OutputNode.cpp
  src/OutputNodeUi.cpp
  src/themes.cpp # Added themes.cpp
  src/stb_image.cpp
  src/ImageEffect.cpp
  src/GraphAlgo.cpp
  src/EffectGraph.cpp
  src/EditorSession.cpp
  src/SceneDocument.cpp
  src/SceneMaterialize.cpp
  src/ShadertoyLog.cpp
  src/ShaderOrigin.cpp
  src/ShaderStateIO.cpp
  src/ShaderCandidate.cpp
  src/TextureSpec.cpp
  src/TextureCache.cpp
  src/RecordingTarget.cpp
  src/OfflineClock.cpp
  src/RecorderErrorState.cpp
)

target_include_directories(RaymarchVibe PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/vendor/stb
  ${CMAKE_CURRENT_SOURCE_DIR}/vendor/imnodes
  ${CMAKE_CURRENT_SOURCE_DIR}/vendor/ImGuiFileDialog
  ${imgui_SOURCE_DIR}
  ${imgui_SOURCE_DIR}/backends
  ${httplib_fetch_SOURCE_DIR} # For cpp-httplib
  ${imguicolortextedit_SOURCE_DIR} # For ImGuiColorTextEdit
  ${miniaudio_SOURCE_DIR} # For miniaudio
  ${CMAKE_CURRENT_SOURCE_DIR}/vendor/dj_fft
)

target_link_libraries(RaymarchVibe PRIVATE
  glad_lib
  glm::glm # Header-only; provides the GLM include directory
  nlohmann_json::nlohmann_json
  glfw # Modern CMake target for GLFW, trying non-namespaced
  Threads::Threads
  ffmpeg
  # imgui::imgui or imgui if provided by FetchContent for ImGui
  # imnodes is compiled directly
)
# If imgui FetchContent provides a linkable target (e.g., imgui::imgui or imgui), link it:
# target_link_libraries(RaymarchVibe PRIVATE imgui)


if(RAYMARCHVIBE_ENABLE_SSL AND OpenSSL_FOUND)
  target_link_libraries(RaymarchVibe PRIVATE OpenSSL::SSL OpenSSL::Crypto)
  # Moved CPPHTTPLIB_OPENSSL_SUPPORT definition here for correctness
  target_compile_definitions(RaymarchVibe PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
endif()

target_compile_definitions(RaymarchVibe PRIVATE
  IMGUI_IMPL_OPENGL_LOADER_GLAD
  GLFW_INCLUDE_NONE
  RAYMARCHVIBE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

# RtMidi stays out of the test target. Without ALSA the app still builds, and MIDI is unavailable.
if(ALSA_FOUND)
  target_sources(RaymarchVibe PRIVATE
    src/MidiInput.cpp
    src/MidiOutput.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/vendor/rtmidi/RtMidi.cpp)
  set_property(SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/vendor/rtmidi/RtMidi.cpp
    APPEND PROPERTY COMPILE_DEFINITIONS __LINUX_ALSA__)
  target_include_directories(RaymarchVibe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/vendor/rtmidi)
  target_compile_definitions(RaymarchVibe PRIVATE RAYMARCHVIBE_HAS_MIDI)
  if(TARGET ALSA::ALSA)
    target_link_libraries(RaymarchVibe PRIVATE ALSA::ALSA)
  else()
    target_include_directories(RaymarchVibe PRIVATE ${ALSA_INCLUDE_DIRS})
    target_link_libraries(RaymarchVibe PRIVATE ${ALSA_LIBRARIES})
  endif()
endif()
# Removed CPPHTTPLIB_OPENSSL_SUPPORT from here, it's now conditional

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
  add_custom_command(
    TARGET RaymarchVibe POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "$<TARGET_FILE_DIR:RaymarchVibe>/shaders"
    COMMENT "Copying shaders to build directory"
  )
endif()

if(APPLE)
  target_link_libraries(RaymarchVibe PRIVATE "-framework Cocoa -framework IOKit -framework CoreVideo")
endif()

if(MSVC)
  target_compile_options(RaymarchVibe PRIVATE /W3)
else()
  target_compile_options(RaymarchVibe PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Headless checks. No Catch2/GoogleTest. Sanitizers stay off the app target.
option(RAYMARCHVIBE_TEST_SANITIZERS "Address and undefined-behavior sanitizers on RaymarchVibeTests only" OFF)

add_executable(RaymarchVibeTests
  tests/test_main.cpp
  tests/test_graph.cpp
  tests/test_scene.cpp
  tests/test_writer.cpp
  tests/test_editor.cpp
  tests/test_shadertoy.cpp
  tests/test_recording_session.cpp
  tests/test_input_ownership.cpp
  tests/test_timeline_model.cpp
  tests/test_popup_target.cpp
  tests/test_shader_phase4.cpp
  tests/test_recording_phase5.cpp
  tests/test_audio_phase6.cpp
  tests/test_shader_clock.cpp
  tests/test_shader_preprocess.cpp
  tests/test_transition_cache.cpp
  tests/test_framebuffer_alloc.cpp
  tests/test_perform_layout.cpp
  tests/test_output_window.cpp
  tests/test_perform_slider_controls.cpp
  tests/test_slider_groups.cpp
  tests/test_slider_keybinds.cpp
  tests/test_slider_glide.cpp
  tests/test_midi_map.cpp
  tests/test_colour_dial.cpp
  tests/test_playlist.cpp
  tests/test_textures.cpp
  tests/output_node_ui_stub.cpp
  src/InputOwnership.cpp
  src/PerformLayout.cpp
  src/OutputWindow.cpp
  src/PerformSliderControls.cpp
  src/SliderGroups.cpp
  src/SliderKeybinds.cpp
  src/SliderGlide.cpp
  src/ColourDial.cpp
  src/MidiMap.cpp
  src/Playlist.cpp
  src/TimelineModel.cpp
  src/PopupTarget.cpp
  src/Utils.cpp
  src/GraphAlgo.cpp
  src/EffectGraph.cpp
  src/SceneDocument.cpp
  src/ShaderOrigin.cpp
  src/ShaderPreprocess.cpp
  src/ShaderStateIO.cpp
  src/ShaderCandidate.cpp
  src/TextureSpec.cpp
  src/EditorSession.cpp
  src/ShadertoyLog.cpp
  src/OutputNode.cpp
  src/RecordingSession.cpp
  src/AudioSystem.cpp
  src/AudioDownmix.cpp
  src/AnalysisFreshness.cpp
  src/CaptureDeviceList.cpp
  src/LoadedMediaView.cpp
  src/RecordingTarget.cpp
  src/OfflineClock.cpp
  src/ShaderClock.cpp
  src/TransitionCache.cpp
  src/FramebufferAlloc.cpp
  src/RecorderErrorState.cpp
)

target_include_directories(RaymarchVibeTests PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/tests
  ${miniaudio_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/vendor/dj_fft
)

target_link_libraries(RaymarchVibeTests PRIVATE nlohmann_json::nlohmann_json Threads::Threads ${CMAKE_DL_LIBS})

target_compile_definitions(RaymarchVibeTests PRIVATE
  RAYMARCHVIBE_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
)

if(MSVC)
  target_compile_options(RaymarchVibeTests PRIVATE /W3)
else()
  target_compile_options(RaymarchVibeTests PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(RAYMARCHVIBE_TEST_SANITIZERS)
  target_compile_options(RaymarchVibeTests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(RaymarchVibeTests PRIVATE -fsanitize=address,undefined)
endif()

# Opt-in encoder smoke check. Not part of RaymarchVibeTests and not built by default.
# Links the FFmpeg static libraries already installed in this build tree. It does not
# build FFmpeg, and it does not open a window.
set(RAYMARCHVIBE_PREBUILT_AVFORMAT "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg/lib/libavformat.a")
if(EXISTS "${RAYMARCHVIBE_PREBUILT_AVFORMAT}")
  add_executable(RecordingEncoderSmoke EXCLUDE_FROM_ALL
    tools/recording_encoder_smoke.cpp
    src/VideoRecorder.cpp
    src/RecordingSession.cpp
    src/RecordingTarget.cpp
    src/OfflineClock.cpp
    src/RecorderErrorState.cpp
  )
  target_include_directories(RecordingEncoderSmoke PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg/include
  )
  target_compile_definitions(RecordingEncoderSmoke PRIVATE GLFW_INCLUDE_NONE)
  target_link_libraries(RecordingEncoderSmoke PRIVATE
    glad_lib
    glfw
    Threads::Threads
    ${CMAKE_DL_LIBS}
    m
    ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg/lib/libavformat.a
    ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg/lib/libavcodec.a
    ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg/lib/libswscale.a
    ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg/lib/libswresample.a
    ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg/lib/libavutil.a
    ${OPENH264_LIBRARY}
    z
  )
endif()

enable_testing()
add_test(NAME RaymarchVibeTests COMMAND RaymarchVibeTests)
set_tests_properties(RaymarchVibeTests PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")

message(STATUS "RaymarchVibe configured.")
message(STATUS "  Source directory: ${CMAKE_CURRENT_SOURCE_DIR}")
message(STATUS "  Build directory:  ${CMAKE_CURRENT_BINARY_DIR}")
message(STATUS "  SSL for httplib: ${RAYMARCHVIBE_ENABLE_SSL} (OpenSSL Found: ${OpenSSL_FOUND})")
message(STATUS "  GLM: ${RAYMARCHVIBE_GLM_DESC}")