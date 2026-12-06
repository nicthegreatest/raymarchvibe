## [Unreleased]

- The menu bar is now File, View, Recording, Audio, Bind. View holds every window (Perform, Playlist, Graph, Shader Editor, Console, Timeline, Shadertoy, MIDI, FPS Meter) plus Camera Controls and Toggle All GUI; Help and Keyboard Map moved into File. F-key shortcuts are shown inside the menus and all still work.
- File > Load Shader now switches straight to the loaded shader (with the normal blend) instead of only adding a Graph node.
- Only the shown node, the nodes wired into it, and both sides of a running blend render each frame; idle Graph nodes no longer use GPU time.

### Added
- **Smooth recursion, iteration and kaleidoscope controls:** those sliders must morph smoothly when dragged, not snap. The 3D pattern (a partial last fold) and the 2D pattern (sample at two integer counts and mix), and why mixing two finished SDFs fails, are in `SHADER_TECHNIQUES.md` 9.15. `SHADERS.md` 4.1 requires the uniforms to be floats with `"smooth":true`. `tools/tag_slider_groups.py --check` warns when one is still an `int` or used as `int(...)`.
- **Slider-driven phase (`drivesPhase`):** a float slider can drive an accumulated phase uniform, so changing the slider bends the speed of a motion and never makes it jump. Declare `uniform float u_camSpeed = 1.0; // {"widget":"slider","group":"Camera","min":0.0,"max":3.0,"smooth":true,"drivesPhase":"u_camPhase"}` and `uniform float u_camPhase;` (no JSON comment). The app writes `u_camPhase`, which grows by rate × the same step that moves `iTime`, where rate is `u_camSpeed` and also `u_speed`. At a steady rate it equals `iTime * rate`. It follows pause, scrub and loop (it can go backwards), Reset, scene changes and the 1/60 recorder tick exactly as `iTime` does, and survives a shader reload. A zero or negative rate is fine. The target gets no slider, group or bind. If the target is not declared or not used, nothing is uploaded and the Console and the slider warnings say so once. `u_speed` itself cannot use `drivesPhase` (warned, ignored), and neither can a non-float slider, a slider naming itself, another slider, or a target already taken. A node may have several. Shaders without the key are unaffected.
- **MIDI window:** The MIDI device picker has moved out of the Perform panel into a small MIDI window, opened from View. It shows the device list and Refresh, whether a port is connected, and the most recent CC or note, so a controller can be checked without opening Perform. Glide stays in Perform. The chosen device is still saved with the scene, and MIDI-learn works with the window closed. No new shortcut.
- **Perform slider controls:** The L, R, B and M buttons on each slider are hidden by default. Bind, a top-level item in the menu bar after Audio, shows them again, and the choice is remembered. A locked, key-bound or MIDI-bound slider keeps a small L, B or M mark. Right-click a slider for Lock, Reset, Bind key and MIDI bind.
- **Perform slider groups:** Look, Shape, Camera and Debug sit alongside Colour, Motion, Audio, Quality and Other. The panel shows them as Colour, Look, Shape, Motion, Camera, Audio, Quality, Debug, Other. A `"group"` tag with those names (any case) places a slider. Without a tag, only clear camera names (`cam`, `camera`, `fov`) and debug names (`debug`, `showNormals`) move; pan and zoom stay in Motion, and look or shape still need the tag. The old group numbers are unchanged.
- **Perform slider groups, tagged everywhere:** every slider and colour in all 35 shaders and templates now carries an explicit `"group"` in the nine-group panel order (Colour, Look, Shape, Motion, Camera, Audio, Quality, Debug, Other), so the panel files controls where you expect them instead of guessing from the name: camera height sits in Camera, fog/exposure/glow in Look, and counts/size/scale in Shape. The new `tools/tag_slider_groups.py` does it from a fixed rule table (dry run by default, `--apply` to write, `--check` to lint new shaders), and the starter templates and docs (`SHADERS.md` 4.1, `SHADER_WORKFLOW.md`, `AGENTS.md`) now require the tag. Only comments changed; no shader's look or behaviour is different.
- **Projector output:** View > Output Window (F9) opens a second window that shows only the rendered picture, with no panels. Windowed is a normal decorated window you can drag. Fullscreen stays borderless with the cursor hidden. A right-click on the output window offers Fullscreen Borderless and Windowed, and the cursor stays visible while that menu is open. Fullscreen Borderless from that menu covers the display the window is on, even if it is the same screen as the app; pick Windowed from the menu to restore the previous size, title bar, and cursor. View > Output Display still lists monitors and Windowed, and will not fullscreen the only display by itself. The choice is remembered for the next launch. If that monitor is unplugged, the output window becomes windowed.
- **Shader textures (Phase 1):** A standard-mode shader names a default picture on each sampler line, for example `uniform sampler2D iChannel0; // {"widget":"texture","default":"noise/rgba_256","filter":"linear","wrap":"repeat","colorspace":"linear"}`. The node has one pin for each declared `iChannelN`, at least one and at most four. A graph link on that pin supplies the picture, then a library pick saved as `texture_overrides`, then the declared default, then a shared 1×1 stand-in. The Textures section of the Perform panel names the source (Linked, Picked, Default, or Empty), lists the 2D library by category, and offers Clear pick. Load Texture still creates an Image Loader and links it. The Image Loader saves `wrap` and `filter`; scenes that leave them out stay on repeat and mipmap. Every frame uploads `iChannelResolution` (width, height, 1, or 0, 0, 0 for the stand-in) and `iChannel0_active` through `iChannel3_active`. Pictures upload as plain linear `GL_RGBA8`. Files with 1, 2, or 3 channels expand to RGBA so `.r` reads the texel, and shaders decode albedo themselves. A missing file warns once, names the shader and channel, shows that warning on the pin, and binds the stand-in. A missing Image Loader file on scene load keeps the node.
- **Textures guide:** new `documentation/TEXTURES.md` for shader authors, written against the shipped texture support. It explains where an `iChannelN` comes from (a linked node, then a Perform ▸ Textures library pick, then the declared default, then a 1×1 black stand-in), the declaration syntax (`uniform sampler2D iChannel0; // {"widget":"texture","default":"noise/rgba_256","filter":"linear","wrap":"repeat","colorspace":"linear"}`: `default` takes a library id or a path, `wrap` is repeat, clamp or mirror, `filter` is nearest, linear or mipmap, `colorspace` is stored but ignored), what the loader does to a picture (vertical flip, RGBA expansion, plain linear `GL_RGBA8` with no sRGB decode), the companion uniforms a shader must declare itself (`iChannelResolution`, `iChannelN_active`), the limits that remain (no cubemaps or 3D textures, no feedback buffer), the colour-space rules, an index of the `textures/` library, and compile-checked GLSL recipes: empty-channel detection, a noise lookup table with a hash fallback, iq's one-fetch 3D noise, blue-noise jitter and dither, triplanar mapping with a footprint LOD, 3D noise from a volume atlas, and texture detail as an `AUDIO_HOOK`.
- **Shader template:** `shaders/templates/textured_starter.frag`, `audio_reactive_starter.frag` plus textures. It declares default textures on `iChannel0`–`iChannel2` (`noise/rgba_256`, `materials/rock_tiles_512`, `noise/blue_256`), so it loads textured with nothing wired. `iChannel0` is a noise lookup table read with `texelFetch`, `iChannel1` an optional triplanar material on the tunnel wall (with a Material Texture toggle and Texture Scale), and `iChannel2` an optional blue-noise dither of the final colour (Dither slider). Each has a fallback (a hash, a procedural stone, interleaved gradient noise) for when the texture is missing or cleared, found through `iChannelN_active` with a harmless size/probe fallback. A new `gritBoost` hook lets treble raise surface grime contrast, and Debug View 2 shows which textures were found (green) or fell back (orange). Albedo is decoded in the shader (`TEX_SRGB_DECODE`), because the app uploads linear RGBA8. All audio behaviour, sliders and the Debug View meters are unchanged.
- **Docs:** `README.md`, `AGENTS.md`, `SHADERS.md` (uniform table, new 5.4 Textures, templates table), `SHADER_TECHNIQUES.md` (texture-lookup noise), `SHADER_WORKFLOW.md` (stage 1 texture checklist), `AUDIO_REACTIVITY.md` and `TODO.md` (what is still planned) link to the textures guide.
- **Texture library:** new `textures/` folder with 61 procedurally generated, CC0, power-of-two PNG textures (about 12 MB) and a machine-readable `textures/manifest.json` (path, size, channels, colour space, recommended wrap/filter, Shadertoy equivalent, description, sha256). Contents:
  - `noise/`: Shadertoy-compatible white noise (gray and RGBA 64/256, with Shadertoy's `G(p)=R(p-(37,17))` layout so iq's one-fetch 3D value noise works unchanged), void-and-cluster blue noise (64/128/256/512 and a 4-channel 128), Bayer 8x8 and 16x16.
  - `patterns/`: tileable Perlin fBm, ridged and domain-warped fBm, Worley, hex lattice, brick height map and circuit-board Truchet traces (traces / pads / glow channels).
  - `materials/`: procedural stand-ins for Shadertoy's photographic textures (Rock Tiles, Pebbles, Lichen, Wood, Rusty Metal, Stars, Abstract 1-3, Organic 1-4) plus bricks, ten palette-tinted brushed metals (graphite, titanium, aluminum, steel, silver, platinum, gold, brass, bronze, copper), a brushed-metal field and a scratches mask. Height maps ship alongside rock, pebbles, rust and bricks.
  - `cubemaps/`: six-face environment cubemaps for metal reflections (studio softbox, neon city night, sunset gradient) with blurred 32 px variants for diffuse lighting.
  - `volumes/`: 3D noise (white, Worley, Perlin-Worley cloud) as tiled 2D atlases, since the app has no 3D texture loader yet.
- **Texture tools:** `tools/gen_textures.py` regenerates the whole library deterministically (numpy + Pillow only; `--list`, `--only`, `--out`, `--jobs`, `--manifest-only`). `tools/verify_textures.py` checks seamless tiling, power-of-two sizes, the Shadertoy noise layout, blue-noise spectrum, Bayer matrices, cubemap edge continuity and the size budget.
- **Documentation:** `textures/README.md` covers the naming and colour-space conventions, how to use a texture today (Image Loader into `iChannelN`), how a shader declares a default texture on `iChannel0`–`iChannel3`, and compile-checked GLSL recipes (noise lookup, blue-noise jitter, volume atlas fetch, triplanar mapping, cubemap reflection).
- **Playlist:** The right sidebar has a Playlist tab next to Perform. Playlist (F8) and the F8 key open that tab, hide the sidebar when it is already showing, and switch to it from the Perform tab. View → Perform still opens the sidebar on whichever tab was last showing. + Add Shader uses the shader file picker and adds a graph node without switching to it. Each gap is a transition pill (default Crossfade, 1 s) that can be customised; Loop adds a wrap back to the first shader. Next is Right arrow or Page Down, previous is Left arrow or Page Up, and the buttons do the same. A slider bind on the live shader wins for those keys and for F8. Removing a row drops it from the playlist only. Next and Prev can learn a global MIDI note or CC; a CC fires once when it crosses 64. The playlist is saved on the scene as `playlist`. A scene without that key loads an empty playlist.
- **Perform MIDI learn:** The Perform header has a MIDI line: pick an input, or None, and Refresh looks again. Each slider has an M button beside B. Click M, then move a knob or fader. A badge such as 1:16 is the channel and the CC. Channels are numbered 1–16. Esc, or clicking M again, cancels and does not bind. Right-click M or the badge to unbind. CC 0 is the slider minimum and CC 127 is the maximum. A checkbox is off for 0–63 and on for 64–127. A note turns a checkbox on and off. A number follows a CC only. A colour or vector sets every channel to that value. A locked slider ignores MIDI. A fader still moves unlocked sliders while a text field is focused. MIDI sets the same target as the wheel, so Glide eases the picture. The binds are saved on the shader as `midiBindings`. Older scenes load with none. The chosen port is saved on the scene as `midiDevice`. If that port is missing, the choice stays on None. A build without ALSA shows "MIDI unavailable" and still starts. F7 lists MIDI binds for the active shader.
- **Perform Glide:** The Perform panel header has a Glide slider, 0–100%. 0% is instant, and that is the default, so a scene that does not mention it behaves as before. 100% eases the picture toward the sliders with a 2 second time constant. The handle stays on the value you set. The shader receives the eased value. Drag, the wheel, Reset, and held keys all set the target. Held keys still ramp that target at the same speed as before; Glide does not slow the ramp. A locked slider does not take a new target from a drag, the wheel, or its keys, and a glide already on the way can finish. Reset still returns the target to the shader default, including when the slider is locked, and the picture eases there when Glide is above 0. Checkboxes switch at once. Colours and other vectors ease one channel at a time. The amount is saved on the scene as `glide` (0–100). A missing or unusable value stays at 0. `u_speed` still drives the clock from the target, not the eased value. A float marked `"smooth":true` keeps its old per-frame ease while Glide is 0. While Glide is above 0, Glide replaces that ease so the two do not stack.
- **Perform slider keys:** Each slider has a B button beside Lock and Reset. Click B, press the down key, then the up key. Esc cancels the bind and does not close the window. Right-click B uses the next free pair of Q/E, R/F, T/G, Y/H, and U/J. Holding a bound key moves the slider across its range in about 3 seconds. Shift is 10 times slower. Ctrl is 4 times faster, and Ctrl wins if both are held. Integers move in whole steps, 10 at a time with Ctrl. A locked slider ignores its keys. Keys do nothing while a text field has the keyboard. A reserved key, or a key already used on that shader, is refused, and the reason shows on a line at the bottom of the Perform panel. F7, and Keyboard Map (F7) in the menu, lists the active shader's bindings. Help (F6) mentions the new keys. The pairs are saved on the shader in the scene file as `keybinds`. Older scenes load with no keys bound. W, A, S, and D stay free for the camera.
- **Perform slider groups:** Sliders in the Perform panel are grouped into Colour, Motion, Audio, Quality, and Other. A group with no sliders is hidden. An optional `"group"` word in the uniform's `// {...}` comment picks the group (`Colour` or `Color`, `Motion`, `Audio`, `Quality`, `Other`). Without that word, the panel guesses from the control's name and label.
- **Perform panel:** The picture fills the window. A slim Perform panel on the right shows the active shader's name and the same sliders as before. Source path and compile info are under Details, which starts closed. Help is F6, the ? button on that panel, and Help (F6) on the menu bar. It lists the graph controls and the shortcuts (F1 record, F2 Graph, F3 Audio, F4 FPS, Space hides the interface, Shift+click cuts). F6 stays quiet while a text field has the keyboard, the same rule as F1–F4.
- **Headless tests:** `RaymarchVibeTests` checks scene load, graph edits, safe file saves, editor ownership, and Shadertoy log redaction without opening a window.
- **Node transitions:** Selecting a node can blend the previous picture into the new one. A collapsible Transition section in Node Properties sets the type, the duration (0.1–5 s, default 0.5), and the easing (linear or smoothstep). Cut is the default and still switches instantly. Shift+click a node to cut. Crossfade, fade through black, luma dissolve, and zoom blur are `shaders/transitions/*.frag` files loaded by name, so another blend can be dropped in later. The blend uses the two nodes' own pictures, so both keep getting time and audio. It does not add nodes or change pins and links. A click during a blend starts again from the mixed frame. Each node stores a Transition In override (off by default) in the scene file; older scenes load with the defaults. Global settings are saved on the scene too. A playlist that steps through nodes on a timer or a beat is not included.
- **Graphic equalizer:** Winamp 2.x-style 10-band EQ (70 Hz to 16 kHz, plus preamp, -12 to +12 dB) in the Audio Reactivity window, with an On/Off toggle and Reset. Sliders are colour-graded by gain (green low, yellow at 0 dB, orange to red when boosted), and a live response-curve graph with glow sits above the bands. When on, the EQ shapes both what you hear (and record) and the spectrum that feeds the shaders' audio bands.
- **Spectrum analyser:** replaced the thin linear FFT line (which spanned 0 to 24 kHz, leaving most of the plot empty) with a log-frequency bar analyser from 20 Hz to 20 kHz in dB, with a fixed red-to-violet colour per frequency, peak caps, glow, a reflection, frequency gridlines and a hover readout.
- **Shader templates:** `visual_starter.frag` (stage 1, no audio, marked `AUDIO_HOOK`s) and `audio_reactive_starter.frag` (stage 3 reference).

### Changed
- **Perform Textures:** The Inputs section of the Perform panel is now called Textures. It still lists each `iChannel`, the source (Linked, Picked, Default, or Empty), the library picker, Clear pick, Unlink, and Load Texture.

### Removed
- **Perform Shader Defines and Global Constants:** Those two sections are no longer shown in the Perform panel. Shader `#define` and const parsing is unchanged, and no other editor uses those controls.
- **Missing node templates:** Removed Graph menu entries whose shader files are gone: Circular Audio Viz (`viz_circular_audio.frag`), Basic Plasma (`plasma_basic.frag`), Value Noise (`noise_value.frag`), Raymarch Sphere (`raymarch_sphere.frag`), Debug Color (`debug_color.frag`), and Simple Color (`simple_color.frag`, already deleted earlier).
- **Load Demo Shader:** File > Load Demo Shader is gone, and `shaders/samples/` is deleted with it (the nine example shaders that menu loaded).
- **MilkDrop support:** removed the unfinished MilkDrop preset work, none of which was built into the app: the empty `Milk-Converter/` submodule link, 416 `.milk` presets in `shaders/presets/`, the unused preset loader (`src/MilkdropPresetEffect.h`, `src/PresetFileParser.*`), the vendored `projectm-eval` library, a MilkDrop debug log line in `ShaderManager.cpp`, and `documentation/MILK_CONVERTER.md`. Copies of the docs and C++ files are in `backups/milkdrop-removal-2026-10-24/`.
- `GEMINI.md` (content moved into `AGENTS.md` and the shader docs) and `MORPHING_PARTICLES_PALETTE_FIX.md` (its palette rules are now in `SHADERS.md` 4.3). The originals are kept in `backups/docs-2026-10-24/`.

### Fixed
- **Camera, pulse, hue and other rate sliders no longer jump when dragged:** Sixteen shaders now use a `drivesPhase` uniform instead of `iTime * rate`, so changing Camera Speed, Pulse Speed, Hue Cycle, Pan Speed and similar controls changes how fast the motion goes without scrubbing through the animation. At a steady rate the picture matches what `iTime * rate` used to do. Names, ranges and groups of the sliders are unchanged. A vec2 Linear Velocity on the movement filter cannot use this yet and is unchanged. `tools/tag_slider_groups.py --check` warns if a float rate is still multiplied by `iTime`.
- **Animation Speed in Bezier Fractal, DNA Helix Morph, and Recursive DNA Helix:** These shaders multiplied `iTime` by `u_speed`, but the app already applies `u_speed` to the clock, so a small drag jumped the animation (even with Glide at maximum). They now use plain `iTime`. The defaults are lowered (0.5 to 0.25, and 0.6 to 0.36) so the starting pace stays the same. Names, ranges and groups are unchanged. `tools/tag_slider_groups.py --check` warns when a shader still multiplies `iTime` by `u_speed`, or by another rate slider (camera, pulse, hue, pan, and so on). Those other sliders still jump; leave the multiply until the app can integrate a phase (`drivesPhase`).
- **Perform scrollbar:** Sliders, group headers and colour rows in the Perform panel and the Playlist tab stop a little short of the scrollbar, with the same gap as the panel's left padding, so the bar is easier to grab.
- **Kaleidoscope filter:** Complexity is now a smooth float (same 2–24 range). Dragging from 5 to 6 segments crossfades the two integer patterns instead of snapping, and whole numbers still look the same as before.
- **DNA helix morph:** Recursion is now a smooth float (same 1–6 range, step 0.01). Between whole numbers the next fold eases in gradually (mirror, shift, scale and turn all grow together), so the helix grows into the deeper structure instead of snapping or cross-fading two shapes. Whole numbers look exactly the same as before.
- **Recursion, iteration and kaleidoscope sliders in eight more shaders:** These controls are now smooth floats (step 0.01) with the same ranges, defaults and names, so Perform, playlist and MIDI binds still work. Dragging between whole numbers morphs instead of snapping, and whole numbers look exactly the same as before. The controls are Recursive Rubik's Cube Recursion Depth, Apollonian Network Recursion, Infinite Cathedral Corridor v2 Kaleido Folds and Recursion, Kaleidoscopic IFS Temple Iterations, Mandelbox Dive v3 Iterations and Kaleido Segments, Organic Fractal Tree Iterations, Recursive DNA Helix Recursion, and Tusi Couple Kaleido Segments. In Recursive DNA Helix, the G/C strands now grow in between Recursion 3 and 4 instead of popping on above 3. In the Cathedral, the kaleidoscope fades in between Kaleido Folds 1 and 2. The Cathedral's kaleidoscope still snaps on beats, which is deliberate.
- **Failed framebuffer resize:** A window or node resize that cannot allocate a framebuffer keeps the last good picture. Minimizing the window to 0×0 leaves that picture in place. The objects from the failed attempt are deleted, so trying again does not leak and can succeed.
- **Resize during a blend:** The blend is cancelled before node framebuffers are replaced, so it cannot keep a texture that the resize deleted.
- **Recording size:** A take still captures at the size it started with. Resizing the window does not change that.
- **Edited transition shaders:** Once a transition shader has been compiled, editing the file and selecting a node again keeps the old blend. "Reload transition shaders" in the Transition panel picks up the edit. The next blend then uses the new shader.
- **Bad transition reload:** A reload that fails to compile keeps the last blend that worked. If there was none, the change cuts. Reloading again with a shader that compiles recovers.
- **Blend already on screen:** A blend that has already started keeps its program until it finishes or is cancelled. The next blend uses the reloaded shader. Renaming a custom transition file still does not follow the saved name, and that selection falls back to Cut. A transition vertex shader that failed at startup still needs a restart.
- **Controls in `#if` branches:** A uniform declared in both sides of a branch the app can follow gives one slider, the one the compiler uses, with that side's default. If the app cannot tell which side is live, that name has no slider. The controls panel says why. The shader still runs, and the uniform keeps the GLSL default.
- **Commented-out uniforms:** A uniform that exists only in a `//` comment or a `/* */` block is no longer a slider.
- **Define slider keeps its range and label:** Dragging a `#define` value leaves the `// {json}` comment in place, so the slider's range and label stay.
- **Define edits hit one line:** Changing or ticking a `#define` rewrites only that line. Toggling `SHADOWS` does not touch `SHADOWS_SOFT`, and a second `#define` of the same name in another branch is left alone. An edit aimed at an older copy of the text is refused, and the controls are read again.
- **Old saved values of the wrong type:** A saved number is applied only when it matches the control. A fraction saved for an `int`, or a single number saved for a colour, is ignored and the shader default stays. It is not truncated, and it does not fail the apply.
- **Timeline master clock:** With "Enable Timeline Master Control" on, shader time follows the playhead. Pause freezes it, scrubbing and looping move it by the playhead distance times that shader's speed, and Reset sets it to 0. With the master off, each shader keeps its own clock.
- **Speed changes:** Moving a shader's speed no longer makes the picture jump. Time continues from where it was, at the new rate. Scrubbing back to an earlier playhead after a speed change does not show the picture that was there before, because the time in between was counted at the speeds used then.
- **Recording, first saved frame:** The first frame of a realtime recording no longer moves shader time. It keeps the time the shader already had. Later saved frames step from there.
- **Offline recording clock:** A long offline take no longer drifts, and a take that starts away from zero keeps the shader time it started with. One hour at a steady speed lands on the exact second. The same rule is used whether or not the timeline master is on.
- **Failed audio load:** Choosing a missing, corrupt, empty, or zero-length file no longer throws away the track that is already loaded, and it does not move the playhead. The panel names the file and the reason. If nothing was loaded, the transport stays stopped and the panel does not claim a file.
- **Play:** The transport shows Playing only after the playback device has started. If it does not start, the file stays loaded, the transport stays Stopped, and the panel says the playback device did not start. Pressing Play again after that can start it.
- **End of a file:** The moment a file runs out can no longer undo a seek or a play that happened after that read. The rewind still happens when nothing newer has been asked for.
- **Now Playing:** The title is the file that is actually loaded. Typing another path without pressing Load keeps that title, and the draft line says it is not loaded.
- **Spectrum when the sound stops:** Pause, stop, the end of a file, or stopping the microphone clears the spectrum on the next frame. The audio bands fall toward silence on the release they already had (about 250 ms). They do not stay frozen on the last block, and they do not jump straight to zero. While a file is still playing, or a microphone is still running, a gap shorter than 100 ms keeps the last spectrum. New audio lights the spectrum again on the next analysis.
- **More than two channels:** A file or a microphone with more than two channels mixes the first two channels of each frame into the spectrum. Mono is unchanged. A stereo file is unchanged. A stereo microphone is now mixed the same way as a stereo file, one `(left + right) / 2` sample per frame, instead of feeding the raw left and right samples in as if they were mono.
- **Two inputs with the same name:** Each capture device is its own row. Choosing one opens that device. A repeated name is shown with a " (2)" suffix.
- **Recording path:** A recording name is kept in full. A name that cannot be stored is refused, and it is not cut down to 127 characters. Overwrite asks about one exact file. Changing the name, cancelling, starting again, or the file appearing later does not overwrite a file that was not approved. The encoder writes an unfinished file beside the destination and moves it into place only after the recording finishes. A failed take leaves the previous file as it was. The unfinished file is removed, or the status line names it if it could not be removed. On drives that cannot make hard links (such as FAT or exFAT USB sticks), the finished file is still moved into place without replacing an existing file, and a real failure is reported as it happened instead of as "already exists".
- **Recording errors:** An encoder, disk, or trailer failure stops the take and says `Recording failed`. It does not say the recording was saved. The capture and the audio push wake up instead of waiting on a dead encoder. Starting again after that works. Stop still writes the last captured picture once.
- **Offline recording:** The first picture and the first sound are the timeline moment where recording started, including when that moment is not zero. The file is seeked once at the start. Offline recording stays at 60 fps.
- **Shader apply:** a failed Apply, Refresh, or hot reload leaves the running shader alone: same code, same Shadertoy or standard mode, same input links, and the same control values. The error stays in the editor. A successful change from four inputs down to one disconnects the extra inputs through the normal unlink, instead of dropping those wires quietly.
- **Save Scene and Duplicate:** the scene stores the shader code that was actually running, including a shader opened from a file, plus each control's value (float, int, bool, vec2, vec3, vec4) and its palette choices. Opening that scene again uses the saved code. If the file on disk has changed or is missing, the saved code is kept and the console says so. Duplicate brings back that same code and those values. Reset Parameters still returns to the defaults written in the shader. Save Scene does not write a `.frag`. An editor draft that was not applied is not stored, and the console says so.
- **Shader file and Shadertoy origin:** Refresh keeps the file, so the next hot reload still sees it. Importing from Shadertoy keeps the shader id and the pass name. A missing absolute path is reported and does not load a different file that happens to look similar. A relative path in a scene is resolved next to the scene file first.
- **Shortcuts:** Space, F1, F2, F3, and F4 no longer fire while a text field has keyboard focus. Typing a space in the shader editor, a file path, a node name, or a search box no longer hides the GUI. F1 no longer starts or stops a recording while typing. Delete removes selected nodes only when the node canvas is focused or hovered and no text field wants the keyboard. A held key still toggles once.
- **Camera:** Releasing the mouse over a panel, the window losing focus, or turning Camera Controls off ends a pan, orbit, light orbit, or shader click. The view no longer keeps moving after the button is up.
- **Timeline:** Each clip follows its node. Deleting another node keeps the selected clip and the track it sits on. Dragging a clip's body or either edge moves only that clip. Tracks are saved on each node in the scene file. Older scenes without a track use the previous four-track order.
- **Properties:** Controls for one node no longer share open menus, drags, or the palette colour popup with another node that uses the same uniform names. The palette popup closes if its node, parameter, or palette changes, and it does not edit a segment that is gone. Each node's transition override is separate.
- **Recording session:** a take keeps the audio source, the file, the microphone, the sample rate, the channel count, Record Audio, and offline or realtime mode until Stop. Changing any of those during the take is refused, in the menu and in the audio controls, and the block written into the file is sized from that frozen shape. A block that does not match is dropped. If the audio-file reader for a realtime take disappears, the take stops instead of switching over to the microphone.
- **Offline microphone:** starting a recording with Offline Rendering, the microphone, and Record Audio is refused, with an explanation, before the microphone, the audio file, or the output file is opened. A realtime microphone take, an audio file (realtime or offline), and offline with Record Audio off still start. The source is not switched for you.
- **Unlink:** clearing an input no longer reads that pin. Unlink on a node, including Ctrl+click, also drops an output wire fed by that node.
- **Duplicate:** duplicating a node no longer grows the scene while it is being walked. A duplicated output node gets its own id, and deleting the copy leaves the original.
- **Load Scene:** the new scene is built before the current one is replaced. A disconnected pin stored as null loads. Image nodes load with the scene. A bad file, a missing image, a duplicate id, an unknown node, or a cycle keeps the scene you already have. An empty scene shows a blank frame instead of a freed node.
- **Save Scene and Save Shader:** the new text is written to a temporary file and replaces the destination only after that write finishes, so a failed save leaves the previous file in place.
- **Shader editor:** a changed shader file asks before it replaces unsaved edits. Choose Shader File adds a node and leaves the open document where it was. Save As and Load Texture keep the node they were opened for if the selection changes.
- **Shadertoy:** fetch messages name the shader and the status, and they no longer include the API key.
- **Load Shader dialog:** File > Load Shader remembers the last folder used in that dialog for the rest of the session. Choosing a shader, or cancelling after browsing, both update it, so the next Choose Shader File window opens there instead of the working directory. The first open after launch still starts in the working directory, and it falls back there if the remembered folder is gone. Other file dialogs are unchanged.
- **Shader editor:** a failed live-coding recompile no longer destroys a node. The new shader is compiled and linked into a separate program and only replaces the current one on success, so the node keeps rendering its last-good shader while the error is reported in the Console and the editor.
- **Video recording:** MP4 and MOV record H.264. High is the `veryfast` x264 preset at CRF 18, with one core left for the render thread. The faster preset writes a larger file so the live view does not have to wait on the encoder as often. Lossy audio is AAC at the source sample rate, using the encoder's `fast` coder. A channel never requests more than one AAC frame can store, so 320 kbps mono is capped and 320 kbps stereo stays 320. Lossless is ALAC, 24-bit samples of the float signal, not a bit-exact float32 copy. The `mpg` container is gone. Each captured picture is one output frame at a steady 1/fps. During a realtime recording, shader time on each saved frame steps by 1/60 times that shader's u_speed, so a 165 Hz display no longer records uneven 2-or-3-refresh gaps. The preview is not capped at 60 fps when recording is off. A realtime audio-file take records one 1/60 of the file per saved frame, from a second decoder started at the playback cursor, and the shader reacts to that same block. The speakers keep playing on their own clock. The microphone still uses the device callback. A full encode queue waits, so a slow encoder cannot drop the pictures at the end of a take while the audio keeps going. Offline rendering uses a frame counter, and it queues audio only when Record Audio is on. The device callback no longer allocates or waits; a full ring becomes silence so the clock does not slip. Start, overwrite, and F1 share one path. A failed start shows `get_last_error()` in the Recording menu and the console, and it does not pause or seek playback.
- **Audio system:** fixed the FFT feed and the audio-thread data races, and replaced the unbounded per-frame FFT buffers with a bounded ring buffer. Verified with a ThreadSanitizer harness over the real `AudioSystem` and a differential fuzz test against a reference model.
- **Shaders:** four templates could not compile at all and therefore rendered nothing — `recursive_rubiks_cube` and `gemini_bubble`, plus `generator_noise`, where the type error meant *Add Node ▸ Generators ▸ Noise Generator* silently created no node.
- **Build:** GLM is now a declared dependency (`find_package(glm)` with a pinned `FetchContent` fallback). Before this, a fresh clone failed on its first translation unit with `glm/glm.hpp: No such file`.

### Changed
- **Perform panel:** The panel is a built-in right sidebar: no title bar and no close button. It stays pinned to the right of the work area and is still shown or hidden from View > Perform. While it is open, the picture is letterboxed or pillarboxed into the space to its left (below the menu bar) so it keeps its aspect ratio and is not covered by the panel. Hide the panel, or hide the whole interface with Space, and the picture fills the window again. Video recording still captures the full framebuffer; the on-screen fit is applied only for display.
- **Perform sliders:** Each slider uses the full width of the panel, with the name above it, so a long name is not cut off. A palette's collapsed header shows a short row of colour swatches. Hovering an unlocked slider and rolling the wheel nudges it: a normal notch is 1% of the range, Shift is 0.1%, and Ctrl is 10%. Integers move by 1, or by 10 with Ctrl. The panel does not scroll during that nudge. Each slider has a lock (the L button). A locked slider ignores dragging and the wheel. The lock stays for that node while the app is open and is not written into the scene. Right-click a slider, or the R button, restores the default declared in the shader. Shader Defines starts closed, as Global Constants already did. Help mentions the wheel, the lock, and the reset.
- **Graph window:** Node Editor (F2) is now Graph (F2). It is hidden at launch, and it is the node canvas only: nodes, pins, links, pan, and zoom. The properties sidebar and the Instructions text are gone. Clicking a node still switches to it. Cut is still the default, and Shift+click still cuts. Closing the graph, or having no single node selected, leaves the Perform panel on the last shader. Transition settings, including Reload, are a section at the bottom of the Graph window. The Shader Editor and the Console start closed. Both stay in the View menu. Choose Shader File still adds a node without switching to it.
- **Audio Reactivity window layout:** regrouped into Now Playing (track name, status, file path, fixed-size transport buttons and a proper track timeline), Spectrum (full-width analyser plus a labelled level meter) and Equalizer cards. Adapts to window width: thin windows stack everything, and ultra-wide windows switch to two columns. The checkbox was renamed to "Audio Link", and the Microphone/Audio File choice is now a two-part toggle.
- **Documentation restructure (2026-10-24):** `SHADERS.md` v3.0 is now the lean core spec, with a four-stage shader workflow (visual pass, then reactivity plan, then audio pass, then tuning). New `SHADER_WORKFLOW.md`, `AUDIO_REACTIVITY.md` and `SHADER_TECHNIQUES.md` (including 9.14 Surface Ornament, the quality reference). The README was rewritten, and `AGENTS.md` replaces `GEMINI.md` as the general guide for coding agents.
- **Audio bands (breaking for shader gains):** `iAudioBands` is uploaded again — the uniform lookup for it had been missing entirely, so every shader that declared it read a permanent zero. Both it and `iAudioBandsAtt` now carry normalised values clamped to 0..1:
  - `.x` = bass (FFT bins 1–4; the DC bin is deliberately skipped, as the mic path has no DC blocking), `.y` = mids (bins 5–169 — the old low-mids and high-mids merged bin-weighted), `.z` = treble (bins 170–425, what `.w` used to hold), `.w` = overall energy: `(x + y + z) / 3` of the normalised bands, **not** a bin-weighted average over all bins (that split would be ~60 % treble by construction).
  - `iAudioBands` is the raw per-frame value; `iAudioBandsAtt` is the same four values through a snap-attack / ~250 ms-decay envelope advanced once per frame, and both are zeroed when audio stops or starves.
  - Gains tuned against the old raw values (typically 1–8, peak ~32) are now ~32× too weak; seven audio-reactive shaders were retuned accordingly.
- **Documentation:** `documentation/SHADERS.md` states the band contract once, in the new §3.1, and corrects the built-in uniform table — `iFps` and `iProgress` do not exist, `iFrame` is an `int` uploaded in Shadertoy mode only, and `iChannel0` is an input node's output texture rather than a feedback buffer.

---

## [0.4.0] - 2025-11-21

### Fixed
- **Build System:** Corrected a critical dynamic linking issue where the application required a specific shared library version (`libx264.so.164`) that was not guaranteed to be on the user's system. The build process for FFmpeg was simplified to correctly use the system-installed `x264` development library, improving portability and fixing runtime errors on Linux.
- **Rendering Pipeline:** Resolved a major rendering bug that caused a black screen or flashing colors instead of the correct shader output. The root cause was a vertex attribute mismatch in the final screen rendering step. Created `texture.vert` and `texture.frag` to correctly handle texture coordinates and restored core rendering functionality.

---

## [0.3.9] - 2025-11-18

### Added
- **Advanced Color Palette Sync System:** Implemented comprehensive color harmony synchronization for shader controls.
  - **Semantic Color Role Detection:** Automatically identifies primary, secondary, tertiary, and accent color controls using semantic naming patterns (e.g., "SecondaryColor", "AccentColor"). Primary controls generate palettes, secondary controls sync from primary gradients.
  - **Color Palette Generation:** Integrated ColorPaletteGenerator with support for Monochromatic, Complementary, Triadic, Analogous, Split-Complementary, and Square color harmonies.
  - **Gradient Mode:** Secondary controls can automatically sync to primary color gradients, sampling at semantic positions (e.g., "SecondaryColor" samples at 0.25 position, "AccentColor" at 0.75 position).
  - **Interactive Palette Preview:** Visual preview of generated palettes with clickable segments for real-time color editing.
  - **Demonstration Shader:** Added `palette_sync_demo.frag` as comprehensive test case showcasing all palette sync functionality.

### Changed
- **Professional Debugging:** Refined debug output to show clean shader load summaries without terminal flood. Moved from per-frame spam to once-per-shader-load logging.
- **Shader Parameter Controls:** Enhanced UI for color controls with palette mode switching (Individual, Palette, Sync options).

### Fixed
- **Palette Sync UI Bug:** Fixed critical type mismatch where `paletteMode` was declared as `bool` but used as `int` (0=Individual, 1=Palette, 2=Sync) throughout the codebase. Changed type from `bool` to `int` in `ShaderParser.h`, enabling proper Sync mode selection in UI dropdowns for secondary color controls.

---

## [0.3.8] - 2025-11-03

### Added
- **Drag-and-Drop Shader Loading:** Implemented the ability to drag and drop `.frag` shader files directly onto the application window. Dropped `.frag` files will automatically create a new `ShaderEffect` node in the Node Editor, loaded with the shader code, and placed at the mouse cursor's position. This feature uses a thread-safe queuing mechanism to ensure robust handling of file drop events.
- Implemented generic uniform smoothing for 'float' types, controlled by '{"smooth": true}' metadata in shader uniform comments.
- Added a 'Refresh' button with F5 keybinding to the Shader Editor for faster iteration.

### Fixed
- Resolved compilation errors caused by duplicate 'ShaderParser.h' files and incorrect header/source file synchronization.
- Corrected video recording errors related to non-even frame dimensions by ensuring framebuffer dimensions are divisible by 2.
- Improved video and audio recording quality by adjusting FFmpeg encoder settings (x264 preset from "fast" to "medium", CRF from 23 to 18, audio bitrate to 192kbps).
- Debugged and fixed the 'bezier_fractal_visualizer.frag' shader: corrected uniform types, adjusted UV source, changed 'iAudioBands' to 'vec4', and applied uniform smoothing to 'u_complexity'.

### Changed
- Updated 'documentation/SHADERS.md' to clarify shader structure and the implications of 'main()' vs. 'mainImage()' for "Shadertoy Mode" and uniform handling.

---

## [0.3.7] - 2025-10-30

### Added
- Introduced an advanced `shape_soap_bubble_advanced.frag` template with UI metadata for interactive parameter control.

### Changed
- Refined repository structure by moving ImGui theme logic into `src/themes.cpp` and cleaning up stale development artifacts.
- Updated `.gitignore` rules to prevent temporary shader backups from being committed.
- Clarified planned features in the README, pointing to the project TODO list for ongoing work.

---

## [0.3.6] - 2025-10-23

### Added
- **Shadertoy iChannels:** Expanded Shadertoy compatibility to support all four texture input channels (`iChannel0` to `iChannel3`).
- **Direct Texture Loading:** Added a "Load Texture" button to each iChannel input slot in the Node Properties panel, allowing for direct loading of an image file which automatically creates and connects an `Image Loader` node.
- **Input Thumbnails:** The Node Properties panel now displays a thumbnail preview of the connected texture for each iChannel, providing immediate visual feedback.
- **Input Unlinking:** Added an "Unlink" button next to each connected iChannel input for quick disconnection.

### Fixed
- **iChannel Loading Bug:** Fixed a critical bug where Shadertoy shaders would incorrectly load with only one input channel instead of the required four. The inputs now appear correctly on initial load.

### Changed
- Added a new `ichannel_visualizer.frag` shader for testing and visualizing all four iChannel inputs.

### Removed
- Deleted the old, incomplete `ichannel_test.frag` shader.

## [0.3.5] - 2025-10-19

### Added
- Command-line flags to improve debugging and startup workflows:
  - `-verbose=ON|OFF` (or `-v`, `--verbose`) to toggle verbose terminal logging.
  - `-load=PATH` (or `--load PATH`) to load a custom fragment shader at startup.
- Examples:
  - `./RaymarchVibe -verbose=ON -load=shaders/new_shader_test.frag`
  - `./RaymarchVibe -v --load /shaders/new_shader_test.frag`

### Notes
- When `-load` is provided, the app creates the initial effect from that file instead of the default `shaders/raymarch_v2.frag`.
- A path beginning with `/shaders/...` is treated as relative to the current working directory for convenience (e.g. `./shaders/...`).

## [0.3.4] - 2025-10-04

### Added
- **Lighting Control:** Added a new control to manipulate the light source position in a spherical manner. The light's position can be changed by holding `Ctrl` and dragging with the left mouse button.
- **Camera Control Help Text:** Added a text overlay that appears when camera controls are enabled, providing instructions for camera and light manipulation.

### Changed
- **Default Shader:** The default shader on application startup is now `raymarch_v2.frag`.
- **Default Colors:** The default object and light colors in `raymarch_v2.frag` are now white.

### Fixed
- **Default Color Bug:** Fixed a persistent bug where the default object and light colors were not being applied on startup. This was caused by ImGui's `imgui.ini` state-saving feature overriding the shader's default values. The fix involved disabling `imgui.ini` to ensure a clean state on every launch.

## [0.3.3] - 2025-10-03

### Changed
- **UI:** Main menu has been reorganized for a more intuitive workflow.
- **UI:** "Settings" menu has been removed and "Themes" moved to the "File" menu.
- **UI:** "Node Editor" and "Audio Reactivity" have been moved from the "View" menu to the main menu bar.
- **UI:** "Recording" menu is now "Recording (F1)".
- **UI:** "Node Editor" is now "Node Editor (F2)".
- **UI:** "Audio Reactivity" is now "Audio Reactivity (F3)".
- **Shortcuts:** F1 now starts/stops recording.
- **Shortcuts:** F2 now toggles the Node Editor window.
- **Shortcuts:** F3 now toggles the Audio Reactivity window.

### Removed
- **UI:** "Help" menu and its associated window and code have been removed.

# Changelog

## [0.3.2] - 2025-10-01

### Added
- **Node Context Menu:** Added "Duplicate" and "Unlink" options to the node context menu in the Node Editor.

### Changed
- **Node Placement:** New nodes are now created at the position of the right-click in the Node Editor.
- **Refactoring:** Refactored the node creation logic to use a helper function, improving code maintainability and simplifying the process of adding new nodes.

## [0.3.1] - 2025-10-01

### Added
- **Advanced Circular Audio Visualizer:** Replaced the old visualizer with a new, more advanced version (`viz_circular_audio.frag`).
  - Added individual color controls for each of the 4 frequency bands.
  - Added a "Band Color Mix" parameter to blend between a circular gradient and the individual band colors.
  - Added equalization controls (`u_bass_boost`, `u_low_mid_boost`, `u_high_mid_boost`, `u_treble_boost`) to fine-tune the sensitivity of each frequency band.

### Fixed
- **Audio Reactivity:** Fixed a bug that prevented the `iAudioBands` uniform from being updated correctly, causing shaders to not react to audio frequencies.
- **Video Recording (Slow Motion):** Fixed a major bug in the video recorder that caused videos to be recorded in slow motion. The frame submission rate is now correctly limited to the specified frame rate.
- **Video Recording (Audio Sync):** Fixed a slight audio sync issue in the recorded videos by synchronizing the start of the audio and video streams.

### Changed
- **Cleanup:** Removed old and unused shader templates:
  - `texture_passthrough.frag`
  - `shape_circle.frag`
  - the old `viz_circular_audio.frag`

## [0.3.0] - 2025-10-01

### Added
- **Raymarch Sphere Shader:** New node that renders a 3D sphere with advanced controls.
  - Phong lighting (ambient, diffuse, specular).
  - Controllable 3D rotation (axis, speed).
  - Full 2D texture mapping support (scale, offset, rotation).
- **Image Loader Node:** New node that can load JPG/PNG images from disk to provide textures to other effects.
  - Integrates `stb_image.h` for robust image loading.
- **Circular Audio Visualizer:** New audio-reactive shader that renders a circular bar-graph equalizer.
  - Reacts to 4 audio frequency bands.
  - Features customizable colors via a radial gradient.
  - Supports compositing over other shader effects.

### Fixed
- **Node Editor Crash:** Resolved a critical runtime crash when opening the Node Editor window.
- **Shader Loading:** Implemented a robust, engine-level fix for `GL_INVALID_OPERATION` errors that occurred when shaders with texture inputs were loaded without a connection.
- **Build System:** Corrected documentation and processes around the build system to ensure shader files are reliably updated.

### Changed
- Removed several old/broken shader experiments.
- Refactored `Renderer` and `ShaderEffect` classes to support new features and bug fixes.
