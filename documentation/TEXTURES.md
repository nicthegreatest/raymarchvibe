# RaymarchVibe Textures (companion to SHADERS.md v3.0)

How to use images and procedural lookup tables (noise, blue noise, materials, volumes) in a RaymarchVibe shader: how a texture reaches a shader, the declaration syntax, the bundled library in `textures/`, and ready-to-paste GLSL recipes.

> **Status.** *Shipped (app Phase 1):* declared default textures on `iChannel0`–`iChannel3`, one pin per declared channel, a texture picker in **Perform ▸ Textures**, `iChannelResolution`, a written `iChannelN_active`, per-texture wrap and filter, a missing-texture warning, and `texture_overrides` in saved scenes. *Still not supported:* cubemaps (`samplerCube`), 3D textures (`sampler3D`), sRGB upload (shaders decode albedo themselves), feedback buffers. Those are marked **PLANNED** below.

| Document | Contents |
|---|---|
| `TEXTURES.md` (this file) | Texture workflow, declaration syntax, limits, the library index, colour space, recipes |
| `textures/README.md`, `textures/manifest.json` | The assets themselves: every id, size, channels, colour space, filter, Shadertoy equivalent, regeneration commands, licence |
| `SHADERS.md` | Format, uniforms (3), input channels (5.1), widgets (4) |
| `SHADER_TECHNIQUES.md` | Surface detail (9.14), performance (9.8) |
| `SHADER_WORKFLOW.md` | The four stages; where texture decisions are made (stage 1) |
| `shaders/templates/textured_starter.frag` | A compiling starter: noise LUT, optional triplanar material, blue-noise dither, with declared defaults and fallbacks |

## Quick rules

- **Declare the sampler and its default** (section 2): `uniform sampler2D iChannel0; // {"widget":"texture","default":"noise/rgba_256", ...}`. The shader then works with nothing wired.
- **Keep a procedural fallback anyway.** A user can clear the pick, a file can go missing, and the stand-in is black. Test for an image once per pixel (recipe 1) and branch.
- **`texelFetch` for lookup tables** (noise, blue noise, Bayer, atlases): exact texels, no filter or wrap dependence. It does **not** wrap, so wrap the integer coordinate yourself.
- **`textureLod` with a footprint LOD for materials**, and declare that sampler `"filter":"mipmap"` (the app only builds mip levels for that filter). Rays end at different depths, so screen-space derivatives from `texture()` are not usable at the hit.
- **Albedo is sRGB, data is linear, and the app uploads everything as linear.** Decode albedo in the shader; never decode noise, masks or heights (section 4). The `colorspace` key is stored but ignored.
- **1-channel PNGs are read with `.r`** (the loader expands them to RGBA: `r = g = b`, `a = 1`).
- **Only `iChannel0`–`iChannel3` are read.** Other sampler names (`u_*`) are ignored by the texture system.
- **Do not declare `samplerCube` or `sampler3D` yet**, and do not read `iChannel0` expecting the node's previous frame (5.1 in `SHADERS.md`).
- **Declare `iChannelResolution` and `iChannelN_active` yourself** if you read them: the app uploads them but does not inject the declarations (section 1.4).
- **Probe once per pixel in `main()`**, never inside `map()` or the march loop. Keep loop bounds constant.
- **Never multiply `iTime` by `u_speed`**, and never name a texture slider `u_speed` (`SHADERS.md` 4.4).
- **Texture detail is an `AUDIO_HOOK` like any other effect** (recipe 7): 0 in silence.

## 1. How a texture reaches a shader

### 1.1 The four sources, in order

For each channel the app picks the first of these that exists:

1. **A linked node.** Any node wired to input pin N (an **Image Loader**, or another effect's output) becomes `iChannelN`. A link always wins.
2. **A library pick** made in **Perform ▸ Textures**. Saved in the scene as `texture_overrides`.
3. **The declared default** on the sampler line (section 2). Standard (`void main()`) shaders only.
4. **A shared 1×1 black stand-in** (RGBA 0, 0, 0, 255, nearest). A declared sampler never reads an unbound unit.

A **missing default or picked file** logs a warning that names the shader and channel, shows an **orange** warning on that pin, and binds the stand-in.

### 1.2 Perform ▸ Textures

Select the shader node and open **Perform ▸ Textures**. Each pin shows `iChannelN` and where its texture comes from: **Default**, **Picked** or **Linked**, or Empty. For each pin:

- **Library** lists the manifest's 2D textures grouped by category (cubemaps and volumes are not offered). Choosing one is a pick: it overrides the default. If `textures/manifest.json` is not found, the list says so.
- **Clear pick** goes back to the declared default.
- **Unlink** removes the node link.
- **Load Texture** creates an Image Loader and links it (the file dialog shows `.png .jpg .jpeg .bmp .tga`).

To use your own image: right-click the node canvas ▸ **Add Effect ▸ Image ▸ Image Loader**, press **Load Image**, then link its output to the shader node's pin. The Image Loader has **Wrap** (Repeat, Clamp, Mirror) and **Filter** (Nearest, Linear, Mipmap) controls and saves them in the scene as `wrap` and `filter`; older scenes without them stay on repeat and mipmap. To see what a loader holds, wire it straight to the `Scene Output` node (`SHADERS.md` 8.4, "Isolate the chain").

**Pins.** A standard-mode shader gets enough pins to reach the highest `iChannelN` it declares (1 to 4; one pin if it declares none). A Shadertoy-mode shader always has four.

**Saved scenes** store a library pick as `texture_overrides` (a list of `{"pin", "texture", "wrap", "filter"}`) and an Image Loader's file as `imagePath` (as typed). Keep the repo as the working directory and use `textures/...` paths so a scene opens on another machine.

### 1.3 What the loader does to the picture

All pictures (default, pick and Image Loader) go through the same `stb_image` path (8 bits per channel; `.png .jpg .jpeg .bmp .tga`):

| Step | What happens | What you do about it |
|---|---|---|
| **Vertical flip** | Rows are flipped on load, so `v = 0` is the **bottom** row, as in Shadertoy | `uv = gl_FragCoord.xy / iResolution.xy` shows the image upright |
| **Channels** | 1, 2 and 3-channel files expand to **RGBA** (a gray file reads `r = g = b`, `a = 1`) | Read a 1-channel image with `.r`. Row alignment is no longer a concern |
| **Format** | Plain linear `GL_RGBA8`. No sRGB decode, ever | Decode albedo in the shader (section 4); keep `TEX_SRGB_DECODE = 1` in the template |
| **Wrap** | From the declaration (`repeat`, `clamp`, `mirror`; default `repeat`), or the Image Loader's Wrap | `texelFetch` ignores it: wrap integers yourself |
| **Filter** | `nearest`, `linear` or `mipmap` (default **mipmap**; mip levels are generated only for `mipmap`) | `texture()` filters a lookup table. Use `texelFetch`, or `textureLod(..., 0.0)` on a `mipmap` sampler, for exact values. `textureLod` with a LOD above 0 on a `nearest`/`linear` sampler returns the base level |

### 1.4 Companion uniforms and limits

| Area | Behaviour | Consequence |
|---|---|---|
| `iChannelResolution` | `uniform vec3 iChannelResolution[4];` uploaded every frame: `(w, h, 1.0)` per channel, `(0, 0, 0)` for the stand-in | Declare it to read sizes. A linked node reports its output size |
| `iChannelN_active` | `uniform int iChannelN_active;` (N = 0 to 3) uploaded every frame: 1 when a node, a pick or a default is bound, 0 for the stand-in | Declare it as `int`. Detect an empty channel with it (recipe 1) |
| Injected declarations | The app injects only `iResolution` and `iTime`; samplers, `iChannelResolution` and `iChannelN_active` are **not** injected | Declare every one you read |
| Mode detection | Shadertoy mode is chosen when the source **contains the text `mainImage` anywhere**, even in a comment, or by the **Shadertoy Mode** toggle (File menu, Shader Editor) | Do not write the word `mainImage` in a standard shader. Shadertoy mode makes `iResolution` a `vec3`, gives the node four pins and ignores declared defaults |
| Cubemaps, 3D textures | No `samplerCube` / `sampler3D`, no loaders | **PLANNED.** Do not declare them (an unbound `samplerCube` shares unit 0 with `iChannel0` and the draw fails). Volumes ship as **2D atlases** (recipe 6) |
| sRGB upload | Everything is linear `GL_RGBA8`; `colorspace` is ignored | Decode albedo yourself (section 4) |
| Feedback | No ping-pong buffer | `iChannel0` is the *upstream* node, never this node's previous frame |
| Shadertoy mode only | `texture(` is rewritten to `texture2D(`; `iFrame`, `iTimeDelta`, `iMouse` are uploaded | Standard mode has no `iFrame`: derive a frame count from `iTime` (recipe 4) |

## 2. Declaring a default texture

A shader states the texture it wants next to the sampler, in the same JSON comment style as the slider widgets (`SHADERS.md` 4.1):

```glsl
uniform sampler2D iChannel0; // {"widget":"texture","default":"noise/rgba_256","filter":"linear","wrap":"repeat","colorspace":"linear"}
uniform sampler2D iChannel1; // {"widget":"texture","default":"materials/rock_tiles_512","filter":"mipmap","wrap":"repeat","colorspace":"srgb"}
uniform sampler2D iChannel2; // {"widget":"texture","default":"noise/blue_256","filter":"nearest","wrap":"repeat","colorspace":"linear"}
```

This is the format of the `uniform_example` field in `textures/manifest.json`, so a declaration can be pasted from there (rename the uniform to `iChannelN`).

| Key | Values | Meaning |
|---|---|---|
| `widget` | `"texture"` | Marks the sampler as a texture slot. An alias for `default`: `"texture":"noise/rgba_256"` works too |
| `default` | a library id (`noise/rgba_256`), a path relative to `textures/`, a path relative to the repo, or an absolute path | What the app binds when nothing is linked or picked |
| `filter` | `nearest`, `linear`, `mipmap` (default `mipmap`) | `mipmap` = trilinear with generated mips; the other two build none |
| `wrap` | `repeat`, `clamp`, `mirror` (default `repeat`) | Edge behaviour |
| `colorspace` | `linear`, `srgb` | Stored, **ignored**: the upload is always linear `GL_RGBA8` |

**Rules.**
- Only `iChannel0`–`iChannel3` are read. `uniform sampler2D u_something` is ignored.
- A sampler line **without** a comment still gets a pin; it just has no default.
- Bad JSON gives a console warning and no default.
- Use a library id for anything bundled: it is stable across machines. Absolute paths only work on your machine.
- Defaults apply in standard mode only; Shadertoy-mode shaders (`mainImage`) get four pins and no defaults.

**Choosing the filter.**
- The white-noise tables ask for `linear`, not `nearest`: iq's one-fetch noise (recipe 3) needs the bilinear filter. Exact lookups still use `texelFetch`, which ignores the filter.
- A material read with `textureLod` needs `mipmap`.
- Blue noise and Bayer read with `texelFetch` can say `nearest`.

**sRGB.** The app never decodes sRGB, so keep the manual decode (`pow(c, vec3(2.2))`) for albedo. `textured_starter.frag` has one switch for it (`const int TEX_SRGB_DECODE = 1;`). Only set it to 0 if the app ever uploads textures as sRGB, or the albedo is decoded twice.

## 3. The library: `textures/`

`textures/` holds 61 generated textures (about 12 MB, CC0, `tools/gen_textures.py`) and `manifest.json`. Read `textures/README.md` for conventions and regeneration, and **`manifest.json` for the truth about a texture**: size, channels, colour space, recommended wrap/filter, Shadertoy equivalent, and for volumes the atlas layout. The photographic Shadertoy inputs are recreated procedurally; they read as the same kind of material, not as copies.

| Folder | Contents |
|---|---|
| `noise/` (11) | Gray and RGBA white noise (64, 256), blue noise (64–512, plus a 4-channel 128), Bayer 8 and 16 |
| `patterns/` (11) | fBm, ridged, warped fBm, Worley (F1, F2−F1, cell data), hex, brick height, PCB traces |
| `materials/` (29) | Rock tiles, pebbles, lichen, wood, rusty metal (+ height maps), bricks, stars, Abstract 1–3, Organic 1–4, ten palette-tinted brushed metals, scratches |
| `cubemaps/` (3 + 3 blurred) | Studio softbox, neon city night, sunset gradient (six-face PNGs). **PLANNED:** the app cannot load cubemaps yet, and the picker does not list them |
| `volumes/` (4) | 3D noise and a Perlin-Worley cloud base as 2D atlases (recipe 6) |

| I want... | Use | On | How |
|---|---|---|---|
| Value noise without hash maths, fake 3D noise | `noise/rgba_256` | `iChannel0` | Recipe 2 (`texelFetch`) or recipe 3 (iq's one fetch) |
| One random number per cell | `noise/gray_256` | `iChannel0` | `texelFetch(...).r` |
| Dither, ray-start jitter, stochastic sampling | `noise/blue_256` (`blue_128` for a smaller tile, `blue_512` for a larger one) | `iChannel2` | Recipe 4 |
| Ordered dither | `noise/bayer_8`, `bayer_16` | any | `texelFetch(...).r`, a permutation of 0..63 / 0..255 |
| Clouds, volumetric detail | `volumes/perlin_worley_64` | any | Recipe 6 |
| Cracks, cells, stone seams | `patterns/worley_f2mf1_256`, `worley_cells_rgba_256` | any | `textureLod`, `repeat` |
| Terrain or cloud shape | `patterns/fbm_perlin_512`, `ridged_256`, `warped_fbm_256` | any | `textureLod`, `repeat` |
| Stone, ground | `materials/rock_tiles_512` (+ `_height_512`), `pebbles_512`, `lichen_512` | `iChannel1` | Recipe 5, sRGB |
| Metal | `materials/brushed_<metal>_256`, `rusty_metal_512`, `scratches_512` | `iChannel1` | Recipe 5; `scratches` and `brushed_gray` are linear data |
| Wood, brick | `materials/wood_512`, `bricks_512` (+ `patterns/bricks_height_512`) | `iChannel1` | Recipe 5, sRGB |
| Sci-fi panels | `patterns/pcb_traces_512`, `patterns/hex_512` | any | Packed channels: see the manifest description |
| Backdrops | `materials/stars_1024x512`, `abstract_*`, `organic_*` | any | `texture()`; stars tile in x only |
| Reflections on metals | `cubemaps/*` | **PLANNED** | Needs the cubemap loader; keep the procedural `env()` |

## 4. Colour space and orientation

| Kind | Examples | Rule |
|---|---|---|
| **Albedo** (sRGB) | `materials/rock_tiles_512`, `wood_512`, `brushed_<metal>_*`, `stars`, `abstract_*`, `organic_*` | Decode before lighting: `pow(c, vec3(2.2))` (the app uploads plain linear RGBA8). Do the final `pow(col, vec3(1.0 / 2.2))` once, at the end, as the starters do |
| **Data** (linear) | `noise/*`, `patterns/*`, `*_height_512`, `scratches_512`, `brushed_gray_512`, `volumes/*` | Use as stored: no decode, ever |
| **Cubemaps** (sRGB, LDR) | `cubemaps/*` | **PLANNED.** Decode like albedo. Faces follow the OpenGL layout and are loaded with **no** vertical flip (every other PNG is flipped) |

- **Interpolating** an sRGB texture happens in sRGB space, because the app does not upload it as sRGB: blends and mips are slightly dark/contrasty. That is acceptable for materials; it is why data textures stay linear.
- **Orientation.** 2D and atlas PNGs: `v = 0` is the bottom row (the loader flips). Cubemaps: no flip.
- **Tiling.** Everything marked tileable in the manifest wraps seamlessly. With `texelFetch` you do the wrapping: `ivec2(mod(vec2(t), vec2(size)))` (the `%` operator is undefined for negative operands in GLSL 3.30), or `& (size - 1)` for power-of-two sizes.
- **Alpha.** Textures are not premultiplied. Library textures with 4 channels store data in `a` (see the manifest).

## 5. GLSL recipes

All of these use RaymarchVibe conventions: `#version 330 core`, `out vec4 FragColor`, `uniform vec2 iResolution`, `uniform float iTime`, and the audio uniforms `iAudioBands` / `iAudioBandsAtt` where audio is involved. They compile with `glslangValidator -S frag`; `shaders/templates/textured_starter.frag` uses 1, 2, 4 and 5 together. Probe the textures once at the top of `main()` (recipe 1):

```glsl
g_lutSize  = channelSize(0, iChannel0);  g_hasLUT  = iChannel0_active != 0 || channelHasImage(iChannel0);
g_blueSize = channelSize(2, iChannel2);  g_hasBlue = iChannel2_active != 0 || channelHasImage(iChannel2);
```

### Recipe 1: is a texture bound? (fallback detection)

```glsl
// Is a real texture bound? The app uploads, every frame, iChannelN_active (1 for a linked node, a library
// pick or a declared default; 0 for the 1x1 black stand-in) and iChannelResolution[N] = (w, h, 1)
// (zeros for the stand-in). Declare what you read; the type is int.
uniform int iChannel0_active;
uniform int iChannel1_active;
uniform int iChannel2_active;
uniform vec3 iChannelResolution[4];

// Fallback for builds that do not write the flag: the stand-in is 1x1 and black. Harmless when the app does.
bool channelHasImage(sampler2D s) {
    ivec2 sz = textureSize(s, 0);
    if (sz.x <= 1 || sz.y <= 1) return false;
    vec3 a = texelFetch(s, ivec2(1, 3) % sz, 0).rgb
           + texelFetch(s, ivec2(sz.x / 2 + 5, sz.y / 3), 0).rgb
           + texelFetch(s, ivec2(sz.x - 2, sz.y - 3), 0).rgb;
    return dot(a, vec3(1.0)) > 1e-4;
}
ivec2 channelSize(int ch, sampler2D s) {              // uploaded size when real, else textureSize
    vec2 r = iChannelResolution[ch].xy;
    return r.x > 0.0 ? ivec2(r + 0.5) : textureSize(s, 0);
}
// In main(), once per pixel:
//   g_hasLUT = iChannel0_active != 0 || channelHasImage(iChannel0);   g_lutSize = channelSize(0, iChannel0);
```

### Recipe 2: noise lookup table with a hash fallback

```glsl
// Noise LUT through texelFetch, with a hash fallback of the same statistics.
// Probe once per pixel in main() (recipe 1).
float hash13(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}
float latticeVal(ivec3 c) {
    if (g_hasLUT) {
        ivec2 t = c.xy + ivec2(37, 17) * c.z;               // slices offset like Shadertoy's noise
        t = ivec2(mod(vec2(t), vec2(g_lutSize)));           // texelFetch does not wrap; % on negatives is undefined
        return texelFetch(iChannel0, t, 0).r;
    }
    return hash13(vec3(c));
}
float lutNoise(vec3 x) {                                     // smooth 3D value noise, 8 fetches
    vec3 p = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    ivec3 i = ivec3(p);
    float n000 = latticeVal(i),                  n100 = latticeVal(i + ivec3(1, 0, 0));
    float n010 = latticeVal(i + ivec3(0, 1, 0)), n110 = latticeVal(i + ivec3(1, 1, 0));
    float n001 = latticeVal(i + ivec3(0, 0, 1)), n101 = latticeVal(i + ivec3(1, 0, 1));
    float n011 = latticeVal(i + ivec3(0, 1, 1)), n111 = latticeVal(i + ivec3(1, 1, 1));
    return mix(mix(mix(n000, n100, f.x), mix(n010, n110, f.x), f.y),
               mix(mix(n001, n101, f.x), mix(n011, n111, f.x), f.y), f.z);
}
```

With the library's `noise/rgba_256` (or any random-looking image) bound the noise comes from the texture; with nothing bound it comes from `hash13`. Both are uniform 0..1 white noise, so the two looks match closely (checked by rendering the template both ways). Call `lutNoise` a few times per pixel at shading time, not per ray step.

### Recipe 3: iq's one-fetch 3D value noise (`noise/rgba_256` only)

```glsl
// iq's one-fetch 3D value noise from noise/rgba_256 (G(p) = R(p-(37,17)), bilinear filter, REPEAT).
// Declare the sampler with "filter":"linear" (or "mipmap") and "wrap":"repeat": it needs the hardware bilinear filter.
float noiseRGBA(vec3 x) {
    vec3 p = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    vec2 uv = p.xy + vec2(37.0, 17.0) * p.z + f.xy;
    vec2 rg = textureLod(iChannel0, (uv + 0.5) / float(textureSize(iChannel0, 0).x), 0.0).yx;
    return mix(rg.x, rg.y, f.z);
}
```

This needs the **RGBA** layout (`G(p) = R(p - (37,17))`, so one fetch holds two z-slices), the bilinear filter and `GL_REPEAT`. Declare the sampler with `"filter":"linear"` (or `mipmap`) and `"wrap":"repeat"`, as in section 2; ported Shadertoy code using this function then works unchanged. With `noise/gray_*` it would be wrong; use recipe 2.

### Recipe 4: blue noise (jitter and dither)

```glsl
// Blue noise (noise/blue_128 on iChannel2): ray-start jitter and final-colour dither.
// Without a texture: interleaved gradient noise, which is blue-ish and costs nothing.
float blueNoise(vec2 fragCoord) {
    if (g_hasBlue) return texelFetch(iChannel2, ivec2(mod(fragCoord, vec2(g_blueSize))), 0).r;
    return fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
}
// Per-frame variation WITHOUT iFrame (it is not uploaded in standard mode): golden-ratio step on a frame count from iTime
float blueNoiseTemporal(vec2 fragCoord) {
    return fract(blueNoise(fragCoord) + 0.61803398875 * floor(iTime * 60.0));
}
//   ray start:   t = 0.02 + stepLen0 * blueNoise(gl_FragCoord.xy);        // hides step banding in glow and fog
//   final dither (after gamma):  col += (blueNoise(gl_FragCoord.xy) - 0.5) / 255.0;
```

### Recipe 5: triplanar material with footprint LOD

```glsl
// Triplanar mapping of an RGB material (iChannel1, albedo = sRGB). p and n must be in the SAME space.
// Declare the sampler with "filter":"mipmap": the app only builds mip levels for that filter, so textureLod
// with a LOD above 0 returns the base level on a nearest/linear texture.
// textureLod with a footprint LOD: rays end at different depths, so screen-space derivatives are not usable.
// pixelAngle = 1.0 / (iResolution.y * focal); lodScale = texture tiles per world unit.
vec3 triplanar(vec3 p, vec3 n, float t, float pixelAngle, float tilesPerUnit) {
    vec3 w = pow(abs(n), vec3(4.0));
    w /= (w.x + w.y + w.z + 1e-5);
    float footprint = t * pixelAngle;                                   // world size of a pixel at distance t
    float lod = max(log2(footprint * tilesPerUnit * float(textureSize(iChannel1, 0).x)), 0.0);
    vec3 sp = p * tilesPerUnit;
    vec3 c = textureLod(iChannel1, sp.yz, lod).rgb * w.x
           + textureLod(iChannel1, sp.zx, lod).rgb * w.y
           + textureLod(iChannel1, sp.xy, lod).rgb * w.z;
    return pow(c, vec3(2.2));                                           // sRGB -> linear (see "Colour space")
}
```

Compute `p` and `n` in the same space. If the scene is warped (twist, kaleido fold), take both after the warp, as `textured_starter.frag` does (`warp(pos)` and `sceneNormal(q)`), so the pattern stays on the surface. A pixel's angular size is `1.0 / (iResolution.y * focal)`.

### Recipe 6: 3D noise from a volume atlas

```glsl
// 3D noise from a volume atlas (volumes/*.png, bound as an ordinary 2D image, e.g. declared on iChannel3).
// S = slice size, COLS x ROWS = atlas grid (manifest "volume" block). Voxel (x,y,z) is atlas[(z/COLS)*S+y, (z%COLS)*S+x]
// counted in PNG rows (y = 0 is the top row of the slice as stored); the loader flips PNGs vertically,
// so file row R is GL row ROWS*S-1-R. Every volume is tileable: coordinates wrap with & (S - 1).
vec4 atlasTexel(ivec3 p, int S, int COLS, int ROWS) {
    p &= (S - 1);
    int col = p.z % COLS, row = p.z / COLS;
    return texelFetch(iChannel3, ivec2(col * S + p.x, ROWS * S - 1 - (row * S + p.y)), 0);
}
vec4 atlasTrilinear(vec3 q, int S, int COLS, int ROWS) {                 // q in voxels
    vec3 b = floor(q - 0.5), f = fract(q - 0.5);
    ivec3 i = ivec3(b);
    vec4 c00 = mix(atlasTexel(i,                S, COLS, ROWS), atlasTexel(i + ivec3(1, 0, 0), S, COLS, ROWS), f.x);
    vec4 c10 = mix(atlasTexel(i + ivec3(0, 1, 0), S, COLS, ROWS), atlasTexel(i + ivec3(1, 1, 0), S, COLS, ROWS), f.x);
    vec4 c01 = mix(atlasTexel(i + ivec3(0, 0, 1), S, COLS, ROWS), atlasTexel(i + ivec3(1, 0, 1), S, COLS, ROWS), f.x);
    vec4 c11 = mix(atlasTexel(i + ivec3(0, 1, 1), S, COLS, ROWS), atlasTexel(i + ivec3(1, 1, 1), S, COLS, ROWS), f.x);
    return mix(mix(c00, c10, f.y), mix(c01, c11, f.y), f.z);
}
// perlin_worley_64: S = 64, COLS = 8, ROWS = 8.   float cloud = atlasTrilinear(p * 64.0, 64, 8, 8).r;
```

Declare a default of `volumes/perlin_worley_64` (or pick it in Perform ▸ Textures) like any 2D image; the picker does not list volumes, so use a declared default or an Image Loader. The channel meanings are in the manifest description.

### Recipe 7: texture detail as an audio hook

```glsl
// A texture detail amount as an AUDIO_HOOK (SHADERS.md section 6): 0 in silence, so the silent look is the visual pass.
//   float gritBoost = A.treb;   // AUDIO_HOOK: gritBoost - surface grime contrast, 0..2 (treble)
//   alb *= 1.0 + (grime - 0.5) * 0.5 * (0.6 * gritBoost);
// Scrolling a texture with the music: advance a phase from a smooth band, never multiply iTime by a speed uniform.
//   vec2 uvScroll = uv + vec2(0.0, iTime * 0.05);              // constant drift; audio only adds to the amplitude, not the time base
```

### PLANNED: cubemap reflections on metals

```glsl
// PLANNED: needs the cubemap loader (not in the app). Do NOT declare a samplerCube yet.
uniform samplerCube iChannel3;
vec3 envReflect(vec3 rd, vec3 n, float rough) {
    return textureLod(iChannel3, reflect(rd, n), rough * 6.0).rgb;   // needs a mip chain for roughness
}
```

Until then keep the procedural `env()` sky. The library's `cubemaps/studio_softbox`, `neon_city_night` and `sunset_gradient` are made for the metallic palettes.

## 6. Pitfalls

- **The stand-in is black, not "missing".** `texture(iChannel1, uv)` on an empty channel (cleared pick, no default, missing file) returns black, so a shader that multiplies by it goes black. Detect first (recipe 1).
- **`texelFetch` does not wrap and `%` is undefined on negatives** (GLSL 3.30). Wrap with `mod` on floats or `& (size - 1)`.
- **`texture()` blurs lookup tables** when the sampler is `linear` or `mipmap` (the default is `mipmap`). Use `texelFetch` for exact values.
- **Derivatives at the hit** are unreliable in a raymarcher (neighbouring pixels end at different depths and the shading branch is not uniform). Use `textureLod` with the footprint LOD of recipe 5.
- **sRGB twice.** The app does not decode sRGB, so decode albedo once in the shader. If the app ever uploads sRGB, switch `TEX_SRGB_DECODE` off (section 2).
- **`textureLod` on a non-mipmap sampler.** Only `"filter":"mipmap"` builds mip levels; a footprint LOD on `nearest` or `linear` quietly reads level 0.
- **A texture that never loads.** Check the console for the warning, and look for the orange pin in Perform ▸ Textures. A typo in the id is the usual cause.
- **The word `mainImage`** anywhere in a standard shader switches it to Shadertoy mode (1.4).
- **`iChannelN_active` or `iChannelResolution` undeclared.** The app uploads them but only injects `iResolution` and `iTime`: declare what you read, as `int` and `vec3[4]`.
- **Texture fetches in loops.** Eight fetches per `lutNoise` call is fine a few times per pixel; do not call it inside `map()` or the 200-step march. Keep the loop bounds constant.
- **Large coordinates.** `p.z` grows with camera travel; integer lattice coordinates and `mod` stay exact below about 16 million, so fine for hours of flight, but float `uv` for `texture()` loses precision far from the origin. Wrap or `fract` it.
- **Cubemap faces are not flipped; every other PNG is.** Mixing them up gives mirrored reflections.

## 7. Starter template and workflow

`shaders/templates/textured_starter.frag` is `audio_reactive_starter.frag` with textures added (the audio pass, hooks block, Trip Intensity, Debug View, exposure/ACES/gamma and palette are unchanged):

| What | Where (declared default) | Fallback when empty |
|---|---|---|
| Noise lookup table | `iChannel0` = `noise/rgba_256` (linear), `texelFetch` | `hash13` (same statistics) |
| Material on the tunnel wall, triplanar | `iChannel1` = `materials/rock_tiles_512` (mipmap, sRGB), toggle **Material Texture**, **Texture Scale** | procedural mottled stone from the same noise |
| Blue-noise dither of the final colour | `iChannel2` = `noise/blue_256` (nearest), slider **Dither** | interleaved gradient noise |
| `AUDIO_HOOK: gritBoost` | treble raises surface grime contrast | 0 in silence |
| Debug View **2** | three squares: green = found, orange = fallback | |

**Nothing to wire.** The three declared defaults load by themselves, so the textured look is on from the first frame. Link an Image Loader to a pin, or pick another texture in **Perform ▸ Textures ▸ Library**, to override a default; **Clear pick** goes back. Empty detection uses `iChannelN_active` first, then a size and black-probe fallback that is harmless (the stand-in is 1×1). Set Debug View to 2 to see what was found: three green squares with the defaults, orange for a channel on its fallback.

**Workflow (`SHADER_WORKFLOW.md`).** Decide textures in **stage 1**: which textures, what the procedural fallback is, and which slot each uses (a checklist is in that file). Stage 3 wires any texture detail through the hooks block like every other effect, and silence must still look exactly like the approved visual pass.

## 8. Where this document is linked from

`README.md` (documentation table), `AGENTS.md` ("Where the rules live" table), `SHADERS.md` (section 3 sampler and companion-uniform rows, 5.1, 5.4 and the document table), `SHADER_TECHNIQUES.md` (surface detail, 9.14), `SHADER_WORKFLOW.md` (stage 1 checklist), `textures/README.md`, and `CHANGELOG.md`. The exact insertions are in `docs_patches.md`.
