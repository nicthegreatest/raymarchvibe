# TODO

## HIGH PRIORITY — Perform UI / live control (next after the bugfix plan is finished)

Approved by Nic 2026-11-28; moved here from BUGFIX_PLAN.md on 2026-11-30 (it is a feature, not a bug fix). Design detail is under "Hands-on slider control" below; mockups are in the Raymarch_Vibe chat.

- Visual-first default "Perform" layout with one slim panel for the active shader; node graph demoted to an optional Graph window (F2); Instructions into a Help popup; shader details collapsed. Build in small phases, each shippable:
  - **UI-1** Layout only: Perform panel, Graph window without the properties sidebar, same sliders relocated. Clicking a node still switches the active shader; multi-node and pins keep working.
  - **UI-2** Grouped roomier sliders (Colour/Motion/Audio/Quality), palette swatches, scroll-wheel nudge, lock and reset.
    - [ ] Later (low priority): the first mouse-wheel notch as the cursor enters a slider can still scroll the Perform panel as well as nudge the value (ImGui claims the wheel one frame late). Noted 2026-11-30.
  - **UI-3** Keybinds: Bind button, two keys per slider (down/up), hold-to-ramp, Shift fine / Ctrl coarse, status strip, keyboard map overlay, clash warnings (WASD camera, F1–F4); never steal keys while typing.
  - **UI-4** Value glide / smoothing.
  - **UI-5** MIDI learn (new dependency, e.g. RtMidi; device picker; CC badges). Pads fire presets/moments, knobs ride amounts, faders set levels. Presets save/load can land with UI-2 or UI-5.

## Recording bugs (review 2026-10-07)

Reviewed `src/VideoRecorder.cpp`, `src/VideoRecorder.h`, the menu and F1 call sites in `src/main.cpp`, the miniaudio feed in `src/AudioSystem.cpp`, and the FFmpeg 5.1.2 build. Fixed on 2026-10-07. The writeups below are the original findings. `AGENTS.md` (VideoRecorder reference) describes the recorder as it works now.

- [x] **Lossless is 192 kbps AAC.** The combo says "Lossless (ALAC)" (`src/main.cpp`, audio bitrate combo) and the pre-flight queries `AV_CODEC_ID_ALAC`, which MP4 and MOV tag tables allow. This build was configured with `--disable-everything` and only `--enable-encoder=libx264`, `mpeg4`, and `aac`. `avcodec_find_encoder(AV_CODEC_ID_ALAC)` is NULL, and `setup_encoder` logs a fallback and keeps the 192000 default. Enabling ALAC later is still not lossless of the captured signal: the context is hard-wired to 44100 Hz while the mic is `ma_format_f32` at 48000 Hz, and the ALAC branch forces `AV_SAMPLE_FMT_S16P` (16-bit). `alacenc.c` in this FFmpeg also accepts `S32P`.

- [x] **`mpg` cannot be muxed.** The format combo is `mp4`, `mov`, `mpg`. Configure was passed `--enable-muxer=mpg` and logged `WARNING: Option --enable-muxer=mpg did not match anything`. The program-stream muxer's short name is `mpeg`, and it is not compiled in. `avformat_alloc_output_context2` guesses from the format string only, so setup fails with "Could not create output context". The pre-flight calls `av_guess_format(format, filename, NULL)`, so the default name `output.mp4` scores as MP4, H.264/AAC pass the query, and the start is allowed anyway. A name ending in `.mpg` fails the pre-flight instead. MPEG-PS would still be the wrong container for H.264/AAC: its defaults are MPEG-1 video and MP2 audio.

- [x] **48 kHz to 44100 Hz resample drifts.** The mic requests 48000 Hz. The encoder always resamples to 44100. The encode loop treats one `swr_convert` as one 1024-sample AAC frame (`av_rescale_rnd(1024, 48000, 44100, AV_ROUND_UP)` is 1115 input samples, output cap 1024). The first call returns fewer than 1024 samples, `audio_frame->nb_samples` stays at `frame_size`, and those unwritten samples are encoded. PTS advances by `out_samples`, so packet duration and the timestamp step disagree. Unflushed resampler delay grows by about 1.4 seconds of input per hour. Stop flushes the codec only, not `swr` or the tail of `audio_input_buffer`. `swr_init`'s result is ignored. A source that is already 44100 Hz returns 1024 and does not hit this.

- [x] **Video clock is a frame counter, and video is discarded until audio arrives.** Each encoded frame does `next_video_pts++` in time base `{1, fps}`. `capture_time` is stored with the queued frame and never read. In real time, a render slower than 60 fps still captures every displayed frame and stamps it as 1/60 s, so one real second becomes half a second of video while the mic keeps a full second of audio. A full video queue (60 frames) drops the frame after the accumulator was already consumed, and PTS does not insert a gap. The audio queue has no cap. While audio is enabled, the encode thread pops and drops queued video until `first_audio_frame_ready`, before it drains audio in that wakeup. If no samples arrive (mic init failed, file not playing, Record Audio left on), every video frame is dropped and the trailer is an empty movie while the UI says "Recording". Offline audio is pulled only for an audio-file source. The default source is the microphone.

- [x] **Offline mode queues audio the encoder will not read.** The offline block pushes one chunk per frame for any loaded audio file and does not look at Record Audio. `add_audio_frame` does not check `m_recordAudio` either, and it sizes the copy with `input_audio_channels`, which is assigned only when audio recording is on. The encode loop drains `audio_queue` only when `m_recordAudio` is set. A video-only offline take of a loaded file therefore grows the queue for the whole render. `start_recording` does not clear either queue, so a later take encodes whatever was left.

- [x] **PBO ping-pong queues an unfilled buffer and drops the last frame.** `init_pbos` allocates both buffers with a null `glBufferData` pointer. The first `add_video_frame_from_pbo` reads into one PBO and maps the other, which no read has filled, and that buffer is queued. Later calls correctly queue the previous read (one frame of delay). `stop_recording` never maps the PBO that holds the last `glReadPixels`. The pixel path itself is right: tightly packed `GL_RGBA` / `GL_UNSIGNED_BYTE`, flipped with a negative stride into `AV_PIX_FMT_RGBA`, then to `yuv420p`.

- [x] **Failed starts are ignored, and F1 ignores the menu.** Menu start, overwrite confirm, and F1 all ignore `start_recording`'s bool. Nothing reads `get_last_error()`. On failure the status stays Idle, and if Offline Rendering is checked the audio file is still paused and seeked. `filename`, `format_idx`, and `g_recordAudio` are function-local statics inside the menu. F1 hardcodes `"output.mp4"`, `"mp4"`, and `record_audio=true`. Quality and bitrate are file-scope and are honored. Even dimensions (`fb_width &= ~1`, `fb_height &= ~1`) are honored at all three sites.

- [x] **The audio callback blocks, allocates, and can leak into the next file.** `IAudioListener::onAudioData` runs on the miniaudio device thread and must not block or allocate (`src/AudioSystem.h`). `onAudioData` takes `queue_mutex` and allocates a `std::vector<float>`. `m_recordAudio` is a plain `bool` written on the UI thread and read on the device thread. The `recording` check in `add_audio_frame` is outside the lock, so a callback that already observed `recording == true` can block through `stop_recording`'s join and push after the trailer is written. Those samples sit until the next start, which does not clear the queue, and are muxed into the next file. The encode thread is joined before FFmpeg contexts are released, so this is not a use-after-free of `AVFormatContext`. Normal shutdown (`main`) tears down audio and GL without `stop_recording`. The destructor then calls `glDeleteBuffers` with no current context.

- [x] **More than two channels are parsed as stereo.** `onAudioData` ignores the callback's `channels` and `sampleRate` and slices with the counts from start. The mic requests 1 channel, so the default microphone matches the mono layout. A file decoder is opened with `ma_decoder_config_init(ma_format_f32, 0, 0)`, which keeps the file's channel count. Anything other than 1 is declared stereo to `swr`, while the erase step still advances by `input_samples_needed * input_audio_channels`. A surround file is scrambled and samples are skipped. Stereo files match and are fine.

- [x] **Follow-up, not a codec bug.** Drop the ticket comments (`M6`, `M18`, `C2`) and the `<chrono>` comment that says PTS is time-based. When the format combo changes, rewrite the filename extension so a MOV recording is not named `output.mp4`. Delete the duplicate `pix_fmt = AV_PIX_FMT_YUV420P` assignment.

- [ ] **Add Voronoi Noise Generator Music Visualizer:** Create a new music visualizer based on the bezier curve shader, incorporating Voronoi noise generation.

- [ ] **Verify Audio Reactivity:** The new Circular Audio Visualizer appears static. Confirm that the user is enabling the global "Enable Audio Link" checkbox in the "Audio Reactivity" window. If the issue persists, investigate uniform passing.

- [ ] **Verify Compositing:** The user reported being unable to see the sphere behind the visualizer. The latest C++ fix should have resolved this, but it needs to be tested and confirmed.

- [ ] **Improve Build Process:** The current build requires a full `rm -rf build && cmake .. && make` to reliably copy new shader files. Investigate modifying the `CMakeLists.txt` to create a proper dependency between the shader files and the build target to allow `make` to detect shader changes automatically.

- [ ] **Implement WASD Camera Controls:** Add an alternative camera control scheme using WASD keys.

- [ ] **Hands-on slider control (keyboard, scroll wheel, MIDI):** Mouse dragging only moves one slider at a time and is rough for live visuals. Added 2026-11-28.
    - Assign keybinds to a shader's sliders from within the UI: keys to nudge up/down, toggle, or jump to a set value. Several held keys can move several sliders at once.
    - Hold a key to ramp smoothly (rate-based, not per-press jumps), with a fine/coarse modifier (e.g. Shift = slow, Ctrl = fast).
    - Scroll wheel over a slider adjusts it in small steps, with the same fine/coarse modifiers.
    - Optional smoothing so a value glides to its target instead of snapping.
    - Later: MIDI controller support (knobs/faders, "MIDI learn": wiggle a knob to bind it to a slider), so a cheap USB controller can drive many sliders at once.
    - Note for later (Nic, 2026-11-28), which control suits which gesture in a visual set:

      | Gesture | Best control | In a visual set |
      |---|---|---|
      | Fire a moment | Pads or buttons | Swap the clip, recall a whole look, trigger a freeze or a flash on the drop |
      | Ride an amount | Knobs | Glitch strength, kaleidoscope, zoom, colour shift: anything you want to push and pull through a track |
      | Set a level | Faders | A value you want to see at a glance: how much effect is in, how bright the picture is, a slow sweep across a breakdown |

- [ ] **Improve Performance with Complex Shaders:** Investigate performance bottlenecks when dealing with very large or complex shaders.

- [ ] **Improve macOS and Windows Compatibility:** Add specific build instructions and code paths where necessary to ensure the application runs smoothly on other operating systems.

- [ ] **Organise Shader Folders:** The `shaders/`, `shaders/templates/`, and `shaders/presets/` folders are disorganized. Many files are broken, unused, or outdated. A cleanup is needed. This involves:
    - Identifying and removing broken or redundant shaders.
    - Creating a list of outdated presets that should be reimagined using the modern `SHADERS.md` template format.
    - See **Shader library organization** below for the folder-layout and uniform-grouping plan (2026-12-06).

- [ ] **Implement Text Rendering Effect:** Create a new `TextEffect` node that allows rendering text onto the screen. This should include the following features:
    - Wavy text animation.
    - Color cycling with adjustable direction.
    - Font selection.
    - Text alignment (left, center, right).
    - Outline and shadow effects.
    - Independent scale and rotation controls.

- [ ] **Investigate AppImage Compilation:** Research and implement a process for compiling the application into an AppImage for Linux distribution. This will involve:
    - Analyzing and updating build scripts.
    - Ensuring all dependencies are correctly bundled.
    - Verifying cross-platform compatibility of the build process.
    - Thoroughly testing the resulting AppImage.
    
    # TODO addition: per-band audio conditioning in `AudioSystem` (proposal)

**Problem.** One fixed normalisation (`BAND_NORM = 1/32`, `src/AudioSystem.h:73–74`) is applied to three bands with very different natural levels. In practice (measured, see SHADERS.md 3.2):

- bass is pinned at 1.0 on 91–95 % of frames on loud masters;
- mids sit at ~0.01–0.35;
- treble sits at ~0.0005–0.04.

Every shader therefore has to re-implement per-band log windows, a sensitivity control and a stuck-bass fallback (SHADERS.md 3.3), or its effects are dead or saturated.

**Recommendations** (in order of value / risk):

1. **Apply a window before the FFT.** Today `ProcessAudio` copies the newest 1024 samples and transforms them unwindowed (`src/AudioSystem.cpp:548–564`). A Hann window cuts low-frequency leakage into the 4-bin bass band (part of why bass pins) and the DC-offset spill the bin-0 exclusion works around (`src/AudioSystem.cpp:571–573`). Re-measure `BAND_REFERENCE` afterwards; with a Hann window, magnitudes drop by about 2×.
2. **Per-band reference levels.** Replace the single `BAND_REFERENCE = 32` with one per band, chosen so typical music lands mid-range: on the current (unwindowed) scale, measured medians suggest roughly bass ≈ 64–128, mids ≈ 4–8, treble ≈ 0.5 (raw band means: mids 1–2.7, treble 0.04–0.22, quiet-track bass ~1.5, loud bass well above 32). No fixed set suits both quiet and loud tracks, which is why 3 and 4 matter more. Use `src/AudioSystem.h:73` and `src/AudioSystem.cpp:595–603`. Keep the clamp.
3. **Log-domain output (opt-in).** Expose conditioned levels, `clamp((log2(band) - log2(lo)) / (log2(hi) - log2(lo)), 0, 1)` with per-band `lo`/`hi`, as a **new** uniform (e.g. `vec4 iAudioLevels`). Do not change `iAudioBands`, because shipped shaders are tuned against it. A global "Audio Sensitivity" setting in the UI could shift all windows in octaves, replacing the per-shader slider.
4. **Adaptive reference (optional).** A slow per-band peak follower (a few seconds' attack, ~30 s release) to normalise across quiet and loud tracks. This would remove most of the need for the stuck-bass fallback. Expose it as a toggle, since some users want absolute levels.
5. **Sample-rate-correct bins.** Band edges are fixed bin indices assuming 48 kHz (`src/AudioSystem.h:54–59`), but files are decoded at their native rate (`src/AudioSystem.cpp:178`). Compute the bin edges from the active sample rate, or resample files to 48 kHz in the decoder config.
6. **A beat/onset uniform.** For example `vec4 iAudioBeat` (per-band onset strength, plus a time-since-onset in seconds), computed CPU-side from spectral flux. Shaders currently infer beats from the envelope decay (SHADERS.md 3.4). That works, but it can't tell a sustained loud passage from a fresh hit, and it depends on the threshold.

**Compatibility.** Items 1, 2 and 5 change existing `iAudioBands` values, so the in-repo shaders need retuning (as with the v2.3 contract change). Items 3, 4 and 6 are additive. Suggested order: 3 and 6 first (additive, immediate shader benefit), then 1, 2 and 5 together with a retune pass.

## Shader bugs (added 2026-12-06)

- [ ] **Debug View 1 shows no measurements.** Setting Debug View to 1 opens the debug overlay, but no meters or readings are drawn. This probably regressed with the recent changes: the slider-group retagging (int/float type changes), the smooth-recursion edits, or the drivesPhase switch (commits dbd8850, b0b1abe). Find which shader(s) Nic saw it in. Check the `u_debugView` branch in the shaders that have it (neon_truchet_city_v2, cathedral corridors, IFS temple, Mandelbox v3, moonlit forest v3/v4, tusi_couple, the starters). Compare against the pre-change backups in `backups/shaders-2026-12-06-*`. Possible causes: the int-to-float uniform type (an `== 1` comparison on a float slider), or audio bands not reaching the debug path.

## Shader testing backlog (added 2026-12-08, parked while creating)
- [ ] **Neon Truchet City v2: audio and Debug View check.** Confirm the audio reactivity in the app, then check Debug View once the Debug View bug above is fixed.
- [ ] **Neon Truchet City v2: Stage 4 EQ tuning.** Tune the audio response with the app EQ.
- [ ] **Smooth-recursion shaders: play-test.** Drag each control through whole numbers and check there is no snapping, ghosting or tearing: dna_helix_morph, RecursiveRubiksCube, apollonian_network_improved, infinite_cathedral_corridor_v2, kaleidoscopic_ifs_temple, mandelbox_dive_v3, organic_fractal_tree, recursive_dna_helix, tusi_couple.
- [ ] **drivesPhase speed sliders: play-test.** Move the speed/rate sliders mid-animation in the 16 shaders switched to `u_*Phase` and check there are no jumps. Known remaining jump: filter_movement `u_linear_velocity` (vec2, needs vec2 phase support in the app).
- [ ] **Shimmer filtering pass (SHADER_TECHNIQUES §9.17.2).** Apply `fwidth` filtering, in priority order: cathedral v2 checker floor and ornament lines; cathedral v1 checker, mortar and glass; IFS temple floor grooves and rings; neon truchet v1 ground seams and window grid; neon v2 sky panel grid; forest v3/v4 leaf cells.
- [ ] **Fog upgrades (§9.17.1).** Moonlit forest v3/v4: integrate each fog step analytically to cut banding and maybe fewer steps (the perf win). Elsewhere, analytic height fog is a looks upgrade only (cathedrals, neon truchet v1/v2).
- [ ] **Optional smoothing follow-ups:** bezier_fractal_visualizer complexity snapping (treble drives the count), moonlit forest `u_branchDetail`.

## Textures (still planned; Phase 1 shipped, see `documentation/TEXTURES.md`)

- [ ] **Cubemaps** (`samplerCube`, six-face PNG loader, no vertical flip) for metal reflections; the library's `cubemaps/` is ready.
- [ ] **3D textures** (`sampler3D`) so `volumes/` need not be 2D atlases.
- [ ] **sRGB upload** (`GL_SRGB8_ALPHA8` for `"colorspace":"srgb"`); today `colorspace` is ignored and shaders decode albedo themselves (`TEX_SRGB_DECODE` in `textured_starter.frag`).
- [ ] **Named samplers and extra slots** (`label` / `slot` keys, more than four channels).
- [ ] **Ping-pong feedback buffer** so a shader can read its own previous frame.
- [ ] **Picker polish:** thumbnails in the Perform ▸ Textures library list.

## Documentation / Inspiration (added 2026-10-24)

- [ ] Refresh `documentation/inspiration/` with stronger, more visually striking GLSL examples (ShaderToy and similar sites) for LLMs to study and adapt. Quality bar: `inspiration/quality_ref_cathedral_v2_ornament.png` (see SHADER_TECHNIQUES.md §9.14).

## Flatpak packaging (later, planned 2026-11-30)
For now a desktop launcher (`~/.local/share/applications/raymarchvibe.desktop`, icon `~/.local/share/icons/hicolor/256x256/apps/raymarchvibe.png`) starts `build/RaymarchVibe` from the repo folder.
- [ ] Install `flatpak-builder` (ask Nic first). Target runtime `org.freedesktop.Platform//25.08` (or newer), which is already installed.
- [ ] FFmpeg: the CMake ExternalProject builds FFmpeg n5.1.2 + libx264 from git. In a Flatpak both need building as manifest modules (one-time, offline after fetch) or switch to the runtime's FFmpeg + codecs-extra with a `RAYMARCHVIBE_SYSTEM_FFMPEG` option.
- [ ] Shader paths: the app loads `shaders/...` relative to the working folder. Look them up from an install data dir (`/app/share/raymarchvibe/shaders`) and keep user shaders in `~/.var/app/...` or a chosen folder.
- [ ] Permissions: `--device=dri` (GL), `--socket=pulseaudio` (audio), `--device=all` (ALSA MIDI), `--filesystem=home` (load/save shaders and recordings), `--socket=wayland/x11`.
- [ ] Set a GLFW Wayland app id / X11 class `dev.nic.RaymarchVibe` so the dock icon matches; ship the icon, `.desktop` and metainfo files.

## Shader library organization (plan, 2026-12-06)

Nic asked for a small plan: now that the playlist exists, put similar-looking shaders in folders, then group uniforms so the Perform panel and MIDI mapping are easier to scan. Plan only; nothing has been moved.

### Phase A — folders

Plain lowercase folders under `shaders/`, named for what the piece looks like. Keep the set small. New shaders go in the closest existing folder; add a folder only when a second piece needs it. Use `git mv` so history follows. Finished work should be saved in the style folder, not dumped in `templates/` (update `SHADER_WORKFLOW.md` when the move happens).

Leave in place:

- `shaders/templates/` — starters only: `visual_starter.frag`, `audio_reactive_starter.frag`, `textured_starter.frag`, plus the `ichannel_visualizer.frag` utility.
- `shaders/templates/post_processing/` — filters (already organised). `filter_vignette.frag` still lives in `templates/`; leave it until the Add Effect path is updated.
- `shaders/transitions/` — playlist transitions (already organised).
- Engine files at the `shaders/` root: `texture.frag`, `texture.vert`, `passthrough.vert`, and the default `raymarch_v2.frag` (hardcoded in `src/main.cpp` and the README).

Proposed style folders (current library shaders):

- `mandelbrot/` — Mandelbrot / Mandelbox family. `mandelbox_dive_v3.frag`
- `stylized/` — composed scenes and "looks". `infinite_cathedral_corridor.frag`, `infinite_cathedral_corridor_v2.frag`, `neon_truchet_city.frag`, `neon_truchet_city_v2.frag`, `moonlit_spooky_forest_v3.frag`, `moonlit_spooky_forest_v4.frag`
- `fractal/` — purely fractal / recursive geometry. `apollonian_network_improved.frag`, `bezier_fractal_visualizer.frag`, `organic_fractal_tree.frag`, `RecursiveRubiksCube.frag`, `recursive_dna_helix.frag`
- `kaleidoscope/` — kaleido / IFS / trippy folds. `kaleidoscopic_ifs_temple.frag`, `psychedelic_smiley.frag` (the smiley could equally live in stylized)
- `organic/` — soft / living forms. `dna_helix_morph.frag`, `gemini_bubble.frag`, `shape_soap_bubble_advanced.frag`, `organic_audio_viz.frag`, `morphing_particles.frag` (nebula weave; could get a `particles/` folder later)

Needs a home (do not invent a folder for one file yet): `tusi_couple.frag`.

App-side checklist for Raymarch_Vibe, before or with the move:

- [ ] `src/NodeTemplates.cpp` hardcodes `shaders/templates/` paths for Organic Audio Viz, Organic Fractal Tree, and Bezier Fractal Visualizer. Update those after the files move.
- [ ] File ▸ Load Shader and playlist Add Shader should browse subfolders (ImGuiFileDialog can already enter folders; confirm, and consider starting the dialog in `shaders/`).
- [ ] Saved scenes store the locator path (e.g. `shaders/templates/foo.frag`). `ResolveShaderLocator` has no filename fallback today — add one (or rewrite saved paths) so old scenes and playlists still load.
- [ ] Leave `shaders/raymarch_v2.frag`, `shaders/texture.*`, and `shaders/transitions/` alone. CMake `copy_directory` already copies subfolders, so the build copy is fine.

The older cleanup bullets above (remove broken files, reimagine outdated presets) can happen in the same pass, but they are separate from the move.

### Phase B — uniform grouping (after folders)

The Perform panel already groups sliders as Colour, Motion, Audio, Quality, Other (`include/SliderGroups.h`). A `"group"` key in the uniform JSON comment already overrides the name heuristic, for example `// {"widget":"slider", "group":"Motion", "min":0.0, "max":1.0}`. Recognised names: Colour/Color, Motion, Audio, Quality, Other. No library shader sets `"group"` yet, so placement is heuristic-only and size/shape controls often land in Other.

- [ ] Use consistent uniform names so the heuristic, the Perform list, and MIDI learn stay predictable: colours (`PrimaryColor`, `u_hue`, …), scale/size/shape (`u_scale`, `u_size`, …), warp/time/speed (`u_warp`, `u_twist`, … — never a global `u_speed` that multiplies `iTime`), audio (`u_audioSensitivity`, `u_tripIntensity`, …), camera (`u_camAngle`, `u_zoom`, …), debug (`u_debugView`).
- [ ] Set `"group"` explicitly where the heuristic would guess wrong (size/shape often → Other; camera usually → Motion, which is fine unless we split it out; Debug View → Other). That is enough to make MIDI mapping and the Perform UI easier to read.
- [ ] Optional later, with Raymarch_Vibe: add first-class Camera, Shape, and Debug groups if Other gets crowded. Not required to start.
- [ ] Pilot on one shader first (`textured_starter.frag` or `neon_truchet_city_v2.frag`), check the Perform panel and a MIDI bind, then roll the same comment style out in small batches.

Do not start Phase A or B until Nic is ready.
