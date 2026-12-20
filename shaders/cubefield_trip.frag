#version 330 core
out vec4 FragColor;

// ============================================================================
// Cubefield Trip                                (Stage 1: visual pass, no audio)
//
// Homage to the Flash game Cubefield: a white sky over the top 55% of the frame
// with a hard horizon, a grey floor (mid grey near, light grey at the horizon),
// flat-shaded orange / red-orange / yellow cubes with thin black outlines and
// darker side faces, fading to pastel toward the sky, and a small dark wedge
// ship low and centred. The camera rushes forward and the cubes keep coming.
//
//  * Field: domain repetition on a 2.5-unit floor grid. One hash per cell sets
//    presence (a density threshold with a smoothstep, so cubes rise out of /
//    sink into the floor instead of popping), size, jitter and colour. The
//    jitter keeps each cube inside its cell, and map() checks the 2x2 cells
//    round the nearest grid vertex, plus a bound for everything else.
//  * Autopilot: every 14 units of forward travel a knot picks a lane by a soft
//    arg-min over the cube count a few cells around it (smooth in the density
//    slider, never a snap). The path is a quintic blend between knots, so the
//    ship flies S-curves and holds straight between them. Cells near the path
//    are kept clear, so the ship and the camera can never clip a cube. The ship
//    banks with the path's slope and the camera follows its roll and lateral
//    motion with a lag. Everything is a pure function of the forward phase.
//  * Speed: u_flySpeed drives the accumulated phase u_flyPhase (drivesPhase,
//    SHADERS.md 4.4). Plain iTime is used only for constant-rate animation.
//  * Look: 0 = the faithful Flash look (flat colours, outlines, cheap fade, no
//    shadows), 1 = soft shadows, AO, a glossy floor with one reflection bounce,
//    specular and rim light. The ray-traced work is skipped while Look is 0.
//  * Trip Intensity (0..1) blends in, in order: psychedelic truchet faces and an
//    op-art floor (filtered, SHADER_TECHNIQUES.md 9.17.2), then space warp
//    (twist, the floor bending up, breathing, finally a tube wrap), then
//    anomalies (portal rings, tesseract cubes, kaleidoscopic sky shards with a
//    smooth float segment count, chromatic splitting). The patterns only modulate
//    the palette colours (cubes stay orange, the floor stays grey); the tube's far
//    end is a soft tinted glow, never a white-out.
//
// Colour: every colour flows from the palette uniforms (Primary/Secondary/
// Accent/Highlight) plus the plain Sky and Floor colours, so the MIDI colour
// dials (hue knob, brightness fader) work on each. Palette Mode crossfades
// classic -> harmony (all from Primary) -> spectrum. Hue Shift and Hue Cycle
// rotate everything. Colours are display-space. A gentle shoulder (above 0.9, after
// Exposure) rolls highlights off instead of clipping them; the white sky stays ~white.
//
// Rules: no audio code (AUDIO_HOOKs only), no iTime * rate, exhausted rays are
// hits, constant loop bounds, atan(0,0) guarded, the camera path never reads a
// hook except the bounded forward surge, no reversed smoothstep edges.
// ============================================================================

uniform vec2 iResolution;
uniform float iTime;

// --- UI Controls ---
// Palette (SHADERS.md 4.3). Primary = orange cubes, Secondary = red-orange cubes
// (the ones that flash), Accent = yellow cubes, Highlight = trip glow, portal
// rings and the ray-traced rim light. Sky and Floor are plain colours.
uniform vec3 u_primaryColor = vec3(1.00, 0.56, 0.12);   // {"widget":"color", "group":"Colour", "palette":true, "label":"Primary Color (orange cubes)"}
uniform vec3 u_secondaryColor = vec3(0.96, 0.30, 0.10); // {"widget":"color", "group":"Colour", "palette":true, "label":"Secondary Color (red-orange cubes)"}
uniform vec3 u_accentColor = vec3(1.00, 0.84, 0.18);    // {"widget":"color", "group":"Colour", "palette":true, "label":"Accent Color (yellow cubes)"}
uniform vec3 u_highlightColor = vec3(0.55, 0.38, 1.00); // {"widget":"color", "group":"Colour", "palette":true, "label":"Highlight Color (trip glow, rim)"}
uniform vec3 u_skyColor = vec3(1.00, 1.00, 1.00);       // {"widget":"color", "group":"Colour", "label":"Sky Color"}
uniform vec3 u_floorColor = vec3(0.56, 0.56, 0.57);     // {"widget":"color", "group":"Colour", "label":"Floor Color (near)"}
uniform float u_paletteMode = 0.0;  // {"widget":"slider", "group":"Colour", "label":"Palette Mode (0 classic, 1 harmony, 2 spectrum)", "min":0.0, "max":2.0, "step":0.01, "smooth":true}
uniform float u_hueShift = 0.0;     // {"widget":"slider", "group":"Colour", "label":"Hue Shift", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_hueCycle = 0.0;     // {"widget":"slider", "group":"Colour", "label":"Hue Cycle Speed", "min":0.0, "max":1.0, "step":0.01, "smooth":true, "drivesPhase":"u_hueCyclePhase"}
uniform float u_hueCyclePhase;      // written by the app from u_hueCycle (not a slider)

uniform float u_look = 0.0;         // {"widget":"slider", "group":"Look", "label":"Look (0 Flash, 1 Ray-traced)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_outline = 1.0;      // {"widget":"slider", "group":"Look", "label":"Outline Width", "min":0.0, "max":2.0, "step":0.01, "smooth":true}
uniform float u_fog = 1.0;          // {"widget":"slider", "group":"Look", "label":"Distance Fade", "min":0.0, "max":3.0, "step":0.01, "smooth":true}
uniform float u_exposure = 1.0;     // {"widget":"slider", "group":"Look", "label":"Brightness (Exposure)", "min":0.3, "max":2.0, "step":0.01, "smooth":true}

uniform float u_density = 0.35;     // {"widget":"slider", "group":"Shape", "label":"Cube Density", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_cubeSize = 1.0;     // {"widget":"slider", "group":"Shape", "label":"Cube Size", "min":0.5, "max":1.5, "step":0.01, "smooth":true}
uniform float u_rise = 0.5;         // {"widget":"slider", "group":"Shape", "label":"Rise From Floor (far cubes)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_kaleidoSegments = 6.0; // {"widget":"slider", "group":"Shape", "label":"Sky Kaleido Segments", "min":3.0, "max":12.0, "step":0.01, "smooth":true}

uniform float u_flySpeed = 1.0;     // {"widget":"slider", "group":"Motion", "label":"Fly Speed", "min":0.0, "max":3.0, "step":0.01, "smooth":true, "drivesPhase":"u_flyPhase"}
uniform float u_flyPhase;           // written by the app from u_flySpeed (not a slider)
uniform float u_steer = 1.0;        // {"widget":"slider", "group":"Motion", "label":"Autopilot Steering", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_bank = 1.0;         // {"widget":"slider", "group":"Motion", "label":"Bank / Tilt", "min":0.0, "max":1.5, "step":0.01, "smooth":true}

uniform float u_camHeight = 1.0;    // {"widget":"slider", "group":"Camera", "label":"Camera Height", "min":0.6, "max":2.0, "step":0.01, "smooth":true}
uniform float u_camLag = 0.5;       // {"widget":"slider", "group":"Camera", "label":"Camera Lag", "min":0.0, "max":1.0, "step":0.01, "smooth":true}

uniform float u_trip = 0.0;         // {"widget":"slider", "group":"Audio", "label":"Trip Intensity", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_tripPattern = 1.0;  // {"widget":"slider", "group":"Audio", "label":"Trip: Patterns", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_tripWarp = 1.0;     // {"widget":"slider", "group":"Audio", "label":"Trip: Space Warp", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_tripAnomaly = 1.0;  // {"widget":"slider", "group":"Audio", "label":"Trip: Anomalies", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
// Preview-only: fakes a 0..1 music signal for the hooks below (stage 1).
uniform float u_previewPulse = 0.0; // {"widget":"slider", "group":"Audio", "label":"Preview Pulse", "min":0.0, "max":1.0, "step":0.01, "smooth":true}

uniform float u_quality = 0.6;      // {"widget":"slider", "group":"Quality", "label":"Quality (ray steps)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform int u_debugView = 0;        // {"widget":"slider", "group":"Debug", "label":"Debug View (0 off, 1 field map, 2 steps)", "min":0, "max":2}
// --- End UI Controls ---

const float PI  = 3.14159265359;
const float TAU = 6.28318530718;
const int   STEP_CAP = 200;
const int   SH_STEPS = 24;
const int   REFL_STEPS = 40;
const float MAX_DIST = 100.0;

const float C  = 2.5;            // floor cell size
const float PW = 0.05;           // presence smoothstep half-width (hash units)
const float KL = 14.0;           // autopilot knot spacing along z
const int   KN = 10;             // knots kept per frame (covers z from camZ-26 to camZ+100)
const int   ROWS = 6;            // cell rows a knot looks at
const float CARVE_IN  = 1.6 * C; // cells whose centre is closer than this to the path are cleared
const float CARVE_OUT = 2.0 * C; // ... and fully present beyond this (smooth in between)
const float CARVE_X   = 9.5;     // |x| beyond which no cell can be near the path (lanes are |x| <= 3.75)
const float SHIP_AHEAD = 3.0;
const float TWIST_Y = 1.0;
const float TUBE_R  = 7.0;
const float RING_SP = 70.0;
const float RING_R  = 2.6;
const float RING_Y  = 1.6;

// ---------------------------------------------------------------------------
// Per-frame globals (set once in main)
// ---------------------------------------------------------------------------
float g_camZ, g_camX;
float g_dens, g_densBase, g_burst, g_size, g_rise, g_steer, g_tess, g_spin, g_topMax;
bool  g_warpOn;
float g_twist, g_bend, g_tube, g_tint, g_breath, g_stepFac;
vec3  g_shipPos;
float g_shipYaw, g_shipRoll;
float g_kx[KN];
float g_k0;
float g_qy;                      // warped height of the last map() sample
vec3  g_P, g_S, g_A, g_H, g_sky, g_floor;
vec3  g_tunnel, g_haze;          // tube-mode tint of the far end, and the colour distant things fade to

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
vec4 hash42(vec2 p) {
    vec4 p4 = fract(vec4(p.xyxy) * vec4(0.1031, 0.1030, 0.0973, 0.1099));
    p4 += dot(p4, p4.wzxy + 33.33);
    return fract((p4.xxyz + p4.yzzw) * p4.zywx);
}
mat2 rot2(float a) { float c = cos(a), s = sin(a); return mat2(c, s, -s, c); }
vec3 hueRot(vec3 c, float a) {
    const vec3 k = vec3(0.57735027);
    float ca = cos(a);
    return c * ca + cross(k, c) * sin(a) + k * dot(k, c) * (1.0 - ca);
}
float sdBox(vec3 p, vec3 b) {
    vec3 q = abs(p) - b;
    return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0);
}
// iq box frame. With e == b it is exactly the solid box, so e is a morph parameter.
float sdBoxFrame(vec3 p, vec3 b, float e) {
    p = abs(p) - b;
    vec3 q = abs(p + e) - e;
    return min(min(
        length(max(vec3(p.x, q.y, q.z), 0.0)) + min(max(p.x, max(q.y, q.z)), 0.0),
        length(max(vec3(q.x, p.y, q.z), 0.0)) + min(max(q.x, max(p.y, q.z)), 0.0)),
        length(max(vec3(q.x, q.y, p.z), 0.0)) + min(max(q.x, max(q.y, p.z)), 0.0));
}
// Box-filtered checker / stripes (iq, SHADER_TECHNIQUES.md 9.17.2) with an explicit
// filter width w (pattern units). Used with a ray footprint or fwidth from uniform flow.
float checkerW(vec2 p, vec2 w) {
    w = max(w, vec2(1e-4));
    vec2 i = 2.0 * (abs(fract((p - 0.5 * w) * 0.5) - 0.5) - abs(fract((p + 0.5 * w) * 0.5) - 0.5)) / w;
    return 0.5 - 0.5 * i.x * i.y;
}
float stripesW(float x, float w) {
    w = max(w, 1e-4);
    return 0.5 - (abs(fract((x - 0.5 * w) * 0.5) - 0.5) - abs(fract((x + 0.5 * w) * 0.5) - 0.5)) / w;
}
float foldA(float a, float n) {
    float seg = TAU / n;
    return abs(mod(a + 0.5 * seg, seg) - 0.5 * seg);
}
float quintic(float f) { return f * f * f * (f * (f * 6.0 - 15.0) + 10.0); }

// ---------------------------------------------------------------------------
// Autopilot path: knots every KL units, quintic in between
// ---------------------------------------------------------------------------
float presBase(vec2 id) {
    float thr = hash42(id).x * (1.0 - 2.0 * PW) + PW;
    return smoothstep(thr - PW, thr + PW, g_densBase);
}
// Lane x at absolute knot k: soft arg-min over four lanes (column centres
// -3.75, -1.25, 1.25, 3.75) of the cubes in and next to each lane, plus a pull
// to the centre. Uses the slider density only (never a hook), so it is static.
float knotX(float k) {
    float r0 = floor((k * KL - 0.5 * KL) / C);
    float col[6];
    for (int c = 0; c < 6; c++) {
        float s = 0.0;
        for (int r = 0; r < ROWS; r++) s += presBase(vec2(float(c - 3), r0 + float(r)));
        col[c] = s;
    }
    float cost[4];
    float cmin = 1e9;
    for (int j = 0; j < 4; j++) {
        float x = (float(j - 2) + 0.5) * C;
        cost[j] = col[j + 1] + 0.5 * (col[j] + col[j + 2]) + 0.12 * x * x;
        cmin = min(cmin, cost[j]);
    }
    float ws = 0.0, xs = 0.0;
    for (int j = 0; j < 4; j++) {
        float x = (float(j - 2) + 0.5) * C;
        float w = exp(-2.5 * (cost[j] - cmin));
        ws += w; xs += w * x;
    }
    return g_steer * xs / ws;
}
float pathX(float z) {
    float u = clamp(z / KL - g_k0, 0.0, float(KN - 1) - 0.001);
    float fi = floor(u);
    int i = int(fi);
    return mix(g_kx[i], g_kx[i + 1], quintic(u - fi));
}
float pathSlope(float z) {
    float u = clamp(z / KL - g_k0, 0.0, float(KN - 1) - 0.001);
    float fi = floor(u);
    int i = int(fi);
    float f = u - fi;
    return (g_kx[i + 1] - g_kx[i]) * 30.0 * f * f * (f - 1.0) * (f - 1.0) / KL;
}

// ---------------------------------------------------------------------------
// Cube field
// ---------------------------------------------------------------------------
struct Cell { vec3 c; float b; float pres; float tess; vec4 h; };

Cell getCell(vec2 id) {
    Cell k;
    vec4 h = hash42(id);
    k.h = h;
    vec2 cc = (id + 0.5) * C;
    float dz = cc.y - g_camZ;
    float thr = h.x * (1.0 - 2.0 * PW) + PW;
    float dens = clamp(g_dens + g_burst * smoothstep(25.0, 40.0, dz), 0.0, 1.0);
    float pres = smoothstep(thr - PW, thr + PW, dens);
    if (abs(cc.x) < CARVE_X) pres *= smoothstep(CARVE_IN, CARVE_OUT, abs(cc.x - pathX(cc.y)));
    pres *= mix(1.0, 1.0 - smoothstep(55.0, 85.0, dz), g_rise);           // far cubes rise out of the floor
    if (g_tube > 0.0) pres *= 1.0 - g_tube * smoothstep(12.0, 16.0, abs(cc.x - g_camX)); // no cubes on the tube seam or the most stretched upper wall
    k.pres = pres;
    float b = clamp(g_size * (0.85 + 0.3 * h.y), 0.15, 0.95);
    k.b = b;
    float jr = max(0.5 * C - b - 0.03, 0.0);                             // jitter keeps the cube inside its cell
    vec2 j = (h.zw - 0.5) * 2.0 * jr;
    k.c = vec3(cc.x + j.x, b * (2.0 * pres - 1.0), cc.y + j.y);          // partial presence = partly sunk
    float ht = fract(h.y * 7.13 + h.z * 3.71);
    k.tess = smoothstep(0.0, 1.0, clamp((g_tess * 0.6 - ht) / 0.2, 0.0, 1.0));
    return k;
}
float hcOf(vec4 h) { return fract(dot(h, vec4(3.17, 5.31, 7.43, 2.19))); }

// Solid cube, or (anomaly) a box frame with a spinning cube inside. The frame
// thickness e runs from b (solid) down, so it is a parameter morph, not an SDF mix.
float cubeSD(vec3 p, float b, float f) {
    if (f < 0.001) return sdBox(p, vec3(b));
    float d = sdBoxFrame(p, vec3(b), b * mix(1.0, 0.12, f));
    vec3 r = p;
    r.xz = rot2(g_spin) * r.xz;
    r.xy = rot2(g_spin * 0.7) * r.xy;
    return min(d, sdBox(r, vec3(0.42 * b * f)));
}
float cubesSDF(vec3 q) {
    vec2 v = floor(q.xz / C + 0.5);
    float d = 1e5;
    for (int a = 0; a < 2; a++)
    for (int b = 0; b < 2; b++) {
        Cell k = getCell(v - 1.0 + vec2(float(a), float(b)));
        if (k.pres > 0.001) d = min(d, cubeSD(q - k.c, k.b, k.tess));
    }
    // cubes outside the 2x2 block are at least `edge` away in xz, and none is above g_topMax
    vec2 lp = q.xz - v * C;
    float edge = C - max(abs(lp.x), abs(lp.y));
    return min(d, max(edge, q.y - g_topMax));
}
float nearestCube(vec3 q, out Cell best) {
    vec2 v = floor(q.xz / C + 0.5);
    float d = 1e5;
    best = getCell(v);
    for (int a = 0; a < 2; a++)
    for (int b = 0; b < 2; b++) {
        Cell k = getCell(v - 1.0 + vec2(float(a), float(b)));
        if (k.pres > 0.001) {
            float dk = cubeSD(q - k.c, k.b, k.tess);
            if (dk < d) { d = dk; best = k; }
        }
    }
    return d;
}

// ---------------------------------------------------------------------------
// Space warp (camera-relative; identity near the camera and the ship)
// ---------------------------------------------------------------------------
vec3 warpP(vec3 p) {
    if (!g_warpOn) return p;
    vec3 r = p - vec3(g_camX, 0.0, g_camZ);
    float dz = max(r.z, 0.0);
    r.x *= 1.0 + g_breath * smoothstep(4.0, 24.0, dz);                   // breathing
    vec2 v = rot2(g_twist * smoothstep(6.0, 80.0, dz)) * vec2(r.x, r.y - TWIST_Y); // twist round the view axis (bounded angle)
    r.xy = v + vec2(0.0, TWIST_Y);
    float bz = max(dz - 8.0, 0.0);
    r.y -= g_bend * 0.0022 * bz * bz;                                    // floor bends up ahead
    float m = g_tube * smoothstep(10.0, 45.0, dz);                        // floor wraps into a tube
    if (m > 0.0) {
        vec2 tv = vec2(r.x, TUBE_R - r.y);
        float rad = length(tv);
        float ta = (rad > 1e-5) ? atan(tv.x, tv.y) : 0.0;
        r.xy = mix(r.xy, vec2(TUBE_R * ta, TUBE_R - rad), m);
    }
    return r + vec3(g_camX, 0.0, g_camZ);
}

// ---------------------------------------------------------------------------
// Ship: low triangular wedge, nose +z, two top facets meeting at a ridge
// ---------------------------------------------------------------------------
const float SW = 0.42;   // half width at the back
const float SH = 0.16;   // ridge height at the back
float shipSDF(vec3 p) {
    vec3 l = p - g_shipPos;
    float c = cos(g_shipYaw), s = sin(g_shipYaw);
    l.xz = vec2(c * l.x - s * l.z, s * l.x + c * l.z);                   // undo yaw
    l.y -= 0.08;
    float cr = cos(g_shipRoll), sr = sin(g_shipRoll);
    l.xy = vec2(cr * l.x - sr * l.y, sr * l.x + cr * l.y);               // undo roll
    l.y += 0.08;
    vec3 a = vec3(abs(l.x), l.y, l.z - 0.55);
    float dSide = (a.x * 1.1 + a.z * SW) / sqrt(1.21 + SW * SW);
    float dTop = dot(a, normalize(vec3(1.1 * SH, 1.1 * SW, SH * SW)));
    return max(max(dSide, dTop), max(-l.y, -(l.z + 0.55)));
}

// Scene without the floor (the floor is analytic, or found by crossing q.y = 0).
// .y: 1 cube, 2 ship.
vec2 map(vec3 p) {
    vec3 q = warpP(p);
    g_qy = q.y;
    vec2 res = vec2(cubesSDF(q) * g_stepFac, 1.0);
    float ds = length(p - g_shipPos - vec3(0.0, 0.08, 0.0)) - 0.75;
    if (ds < 0.25) ds = shipSDF(p);
    if (ds < res.x) res = vec2(ds, 2.0);
    return res;
}
vec3 calcNormal(vec3 p, float t) {
    float e = 0.0005 * clamp(t, 1.0, 20.0);
    vec2 k = vec2(1.0, -1.0);
    return normalize(k.xyy * map(p + k.xyy * e).x + k.yyx * map(p + k.yyx * e).x +
                     k.yxy * map(p + k.yxy * e).x + k.xxx * map(p + k.xxx * e).x);
}
float softShadow(vec3 ro, vec3 rd) {
    float res = 1.0, t = 0.04;
    for (int i = 0; i < SH_STEPS; i++) {
        vec3 p = ro + rd * t;
        float h = map(p).x;
        res = min(res, 8.0 * h / t);
        t += clamp(h, 0.05, 1.5);
        if (res < 0.005 || t > 18.0 || p.y > g_topMax + 0.3) break;
    }
    return clamp(res, 0.0, 1.0);
}
float calcAO(vec3 p, vec3 n) {
    float occ = 0.0, sca = 1.0;
    for (int i = 0; i < 4; i++) {
        float h = 0.04 + 0.18 * float(i);
        occ += (h - map(p + n * h).x) * sca;
        sca *= 0.7;
    }
    return clamp(1.0 - 1.6 * occ, 0.0, 1.0);
}

// ---------------------------------------------------------------------------
// Colour
// ---------------------------------------------------------------------------
// Palette Mode crossfades: 0 classic (P/S/A per cell), 1 harmony (all from
// Primary), 2 spectrum (Primary rotated round the wheel per cell).
vec3 cubeColour(float hc) {
    vec3 classic = (hc < 0.5) ? g_P : ((hc < 0.8) ? g_S : g_A);
    vec3 harmony = hueRot(g_P, (hc - 0.5) * 0.9) * (0.85 + 0.3 * fract(hc * 7.31));
    vec3 spectrum = hueRot(g_P, hc * TAU);
    spectrum = mix(vec3(dot(spectrum, vec3(0.3333))), spectrum, 1.25);
    float m = clamp(u_paletteMode, 0.0, 2.0);
    vec3 c = mix(classic, harmony, smoothstep(0.0, 1.0, clamp(m, 0.0, 1.0)));
    c = mix(c, spectrum, smoothstep(0.0, 1.0, clamp(m - 1.0, 0.0, 1.0)));
    return clamp(c, 0.0, 1.0);
}
float secondaryMask(float hc) {
    float m = 1.0 - smoothstep(0.0, 1.0, clamp(u_paletteMode, 0.0, 1.0));
    return step(0.5, hc) * step(hc, 0.8) * m;
}

// Psychedelic truchet on a cube face. It MODULATES the cube's palette colour (a
// slightly darker fill, thin lighter lines nudged toward Highlight), so the base
// colour stays dominant. nq is the cube-local face normal (the warp can rotate
// a cube, so the world normal would pick the wrong projection plane). fp = ray
// footprint in world units, so the line AA and the fade to the average need no
// derivatives (9.17.2).
vec3 facePattern(vec3 lp, vec3 nq, float b, vec3 base, float fp, float hc) {
    vec3 an = abs(nq);
    vec2 uv = (an.x > an.y && an.x > an.z) ? lp.yz : ((an.y > an.z) ? lp.xz : lp.xy);
    uv /= b;
    const float N = 3.0;
    vec2 g = (uv * 0.5 + 0.5) * N + hc * 7.0;
    vec2 id = floor(g);
    vec2 f = fract(g) - 0.5;
    float hh = hash12(id + hc * 31.0);
    if (hh < 0.5) f.x = -f.x;
    float dT = min(abs(length(f - 0.5) - 0.5), abs(length(f + 0.5) - 0.5));
    float wg = fp * N / (2.0 * b);
    const float tw = 0.13;
    float ln = 1.0 - smoothstep(tw - wg, tw + wg, dT);
    ln = mix(0.41, ln, 1.0 - smoothstep(0.15, 0.45, wg));                // fade to the average coverage
    vec3 fill = base * (0.86 + 0.10 * hh);                               // per-tile tone, constant per tile (no shimmer)
    vec3 lc = hueRot(base, 0.5 * sin(iTime * 0.4 + hh * 6.0));           // small hue nudge, never a different colour
    lc = mix(clamp(lc * 1.25 + 0.05, 0.0, 1.0), g_H, 0.2);
    return mix(fill, lc, ln * 0.8);
}

// Palette cycle H -> A -> P -> S -> H (continuous), for iridescent panes
vec3 palCycle(float f) {
    f = fract(f) * 4.0;
    float i = floor(f);
    float k = smoothstep(0.0, 1.0, f - i);
    vec3 a = (i < 1.0) ? g_H : ((i < 2.0) ? g_A : ((i < 3.0) ? g_P : g_S));
    vec3 b = (i < 1.0) ? g_A : ((i < 2.0) ? g_P : ((i < 3.0) ? g_S : g_H));
    return mix(a, b, k);
}
// Soft kaleido pane: .x = mask (edges at least a third of a pane wide), .y = smooth colour phase.
vec2 shardPane(vec2 p, float nSeg, float w, float sc, float spin) {
    p *= sc;
    float r = length(p);
    float a = (r > 1e-6) ? atan(p.y, p.x) : 0.0;
    a += spin;
    // smooth segment count (9.15, 2D angle blend): fold at floor(n) and floor(n)+1, mix the angle, keep r
    float n0 = floor(nSeg);
    float fb = smoothstep(0.0, 1.0, nSeg - n0);
    float af = mix(foldA(a, n0), foldA(a, n0 + 1.0), fb);
    vec2 fp = r * vec2(cos(af), sin(af));
    vec2 pc = fp * 3.2 + vec2(-iTime * 0.12, 0.0);
    float m = checkerW(pc, vec2(max(w * sc * 3.2 * 1.5, 0.35)));
    return vec2(m, dot(pc, vec2(0.17, 0.11)) + 0.35 * r);
}
vec3 skyColour(vec2 sq, float wsq, float Ta) {
    vec3 col = mix(g_sky, g_tunnel, g_tint * (0.35 + 0.65 * exp(-length(sq) * 2.2)));   // tube: the far end is a soft tunnel glow, not white
    if (Ta > 0.001) {
        vec2 p = sq - vec2(0.0, -0.04);
        float nSeg = clamp(u_kaleidoSegments, 3.0, 12.0);
        float ch = 0.012 * Ta;                                           // chromatic split
        float amt = Ta * 0.7 * smoothstep(0.0, 0.12, p.y) * (0.12 + 0.88 * smoothstep(0.05, 0.55, length(p)));   // above the horizon; calm at the vanishing point
        vec2 par = vec2(g_camX * 0.012, 0.0);                            // camera parallax (far layer moves less)
        // far layer: big slow panes, behind
        vec3 mF = vec3(shardPane(p + par * 0.4, nSeg, wsq, 0.55 - ch, -0.03 * iTime).x,
                       shardPane(p + par * 0.4, nSeg, wsq, 0.55, -0.03 * iTime).x,
                       shardPane(p + par * 0.4, nSeg, wsq, 0.55 + ch, -0.03 * iTime).x);
        float phF = shardPane(p + par * 0.4, nSeg, wsq, 0.55, -0.03 * iTime).y;
        vec3 cF = mix(palCycle(phF * 0.5 + 0.5 + iTime * 0.02), vec3(1.0), 0.2);
        col = mix(col, cF, mF * amt * 0.5);
        // near layer: finer panes, drifting the other way
        vec3 mN = vec3(shardPane(p + par, nSeg, wsq, 1.0 - ch, 0.04 * iTime).x,
                       shardPane(p + par, nSeg, wsq, 1.0, 0.04 * iTime).x,
                       shardPane(p + par, nSeg, wsq, 1.0 + ch, 0.04 * iTime).x);
        float phN = shardPane(p + par, nSeg, wsq, 1.0, 0.04 * iTime).y;
        vec3 cN = palCycle(phN + iTime * 0.03);
        cN = hueRot(cN, 0.6 * sin(phN * 5.0 + iTime * 0.25));            // iridescent shift across each pane
        cN = mix(cN, vec3(1.0), 0.15 + 0.2 * (1.0 - length(p)));
        col = mix(col, clamp(cN, 0.0, 1.0), mN * amt);
    }
    return col;
}

// One bounce, as (colour, weight): the weight fades with the reflected hit distance and is 0
// for the sky, so the floor reflects nearby cubes but never washes out to white.
vec4 traceRefl(vec3 ro, vec3 rd) {
    float t = 0.05;
    for (int i = 0; i < REFL_STEPS; i++) {
        vec3 p = ro + rd * t;
        vec2 h = map(p);
        if (h.x < 0.002 * t + 0.002) {
            vec3 c;
            if (h.y > 1.5) c = g_floor * 0.3;
            else { Cell k; nearestCube(warpP(p), k); c = cubeColour(hcOf(k.h)) * 0.9; }
            return vec4(mix(c, g_haze, 1.0 - exp(-t * 0.05)), exp(-t * 0.1));
        }
        t += h.x;
        if (t > 24.0 || (p.y > g_topMax && rd.y > 0.0)) break;
    }
    return vec4(g_haze, 0.0);
}

// Portal rings every RING_SP units, centred on the path (anomaly layer).
void portals(inout vec3 col, vec3 ro, vec3 rd, float tScene, float Ta, float pix) {
    if (Ta < 0.001 || rd.z < 0.05) return;
    for (int k = 0; k < 2; k++) {
        float zr = (floor(g_camZ / RING_SP) + 1.0 + float(k)) * RING_SP;
        float dzr = zr - ro.z;
        float fade = Ta * (1.0 - smoothstep(60.0, 100.0, dzr)) * smoothstep(0.0, 4.0, dzr);
        if (fade < 0.001) continue;
        float tr = dzr / rd.z;
        if (tr > tScene) continue;
        vec3 pr = ro + rd * tr;
        vec2 dv = pr.xy - vec2(pathX(zr), RING_Y);
        float rr = length(dv);
        float ang = (rr > 1e-5) ? atan(dv.y, dv.x) : 0.0;
        float fp = pix * tr / max(rd.z, 0.2);
        vec3 dd = vec3(rr - RING_R * (1.0 + 0.02 * Ta), rr - RING_R, rr - RING_R * (1.0 - 0.02 * Ta));
        vec3 core = 1.0 - smoothstep(vec3(0.07) - fp, vec3(0.07) + fp, abs(dd));
        vec3 halo = exp(-abs(dd) * 2.5) * 0.35;
        vec3 rc = clamp(hueRot(g_H, ang + iTime * 0.8) * 1.05, 0.0, 1.0);
        float inside = 1.0 - smoothstep(-0.5, 0.0, dd.y);
        col = mix(col, col.bgr * 0.6 + g_H * 0.3, inside * 0.35 * fade);   // the rift swaps the world's colours
        col = mix(col, rc, core * fade);
        col = mix(col, rc, clamp(halo.y * fade * 0.5, 0.0, 0.5));        // halo mixes, never adds (no white-out)
    }
}

// ---------------------------------------------------------------------------
void main() {
    vec2 frag = gl_FragCoord.xy;
    vec2 uv = (frag - 0.5 * iResolution.xy) / iResolution.y;

    // ======================= AUDIO HOOKS BLOCK =============================
    // 0.0 = approved silent look. Preview Pulse drives some of them for tests.
    float pv = clamp(u_previewPulse, 0.0, 1.0);
    float fieldIntensity = pv;       // AUDIO_HOOK: fieldIntensity - denser, slightly bigger cube field (+0.3 density, +12% size), 0..1 (smooth, overall/complexity)
    float speedBoost     = 0.0;      // AUDIO_HOOK: speedBoost - forward surge (+3 units, bounded, never reverses while it falls slower than the fly speed) and 10% wider FOV, 0..1 (smooth, bass)
    float spawnBurst     = pv * pv;  // AUDIO_HOOK: spawnBurst - burst of extra cubes rising out of the floor ahead (dz > 25 only, +0.3 density), 0..1 (snappy, beat)
    float cubeFlash      = pv * pv;  // AUDIO_HOOK: cubeFlash - red-orange (Secondary) cubes flash brighter, 0..1 (snappy, beat)
    float tripBoost      = 0.0;      // AUDIO_HOOK: tripBoost - adds up to +0.5 to Trip Intensity, 0..1 (slow, build-ups)
    float warpPulse      = pv;       // AUDIO_HOOK: warpPulse - breathing warp kick (field swells sideways ahead), 0..1 (snappy, bass)
    float bankJitter     = 0.0;      // AUDIO_HOOK: bankJitter - ship-only roll shimmy (camera unaffected), 0..1 (snappy, treble)
    // =======================================================================

    // ---- trip schedule: patterns, then warp, then anomalies
    float T  = clamp(u_trip + 0.5 * clamp(tripBoost, 0.0, 1.0), 0.0, 1.0);
    float Tp = smoothstep(0.05, 0.45, T) * clamp(u_tripPattern, 0.0, 1.0);
    float Tw = smoothstep(0.25, 0.80, T) * clamp(u_tripWarp, 0.0, 1.0);
    float Ta = smoothstep(0.45, 0.95, T) * clamp(u_tripAnomaly, 0.0, 1.0);
    float look = clamp(u_look, 0.0, 1.0);

    // ---- colour (every colour from the palette / sky / floor uniforms)
    float hue = TAU * (u_hueShift + 0.1 * u_hueCyclePhase);
    g_P = hueRot(u_primaryColor, hue);
    g_S = hueRot(u_secondaryColor, hue);
    g_A = hueRot(u_accentColor, hue);
    g_H = hueRot(u_highlightColor, hue);
    g_sky = clamp(hueRot(u_skyColor, hue), 0.0, 1.0);
    g_floor = clamp(hueRot(u_floorColor, hue), 0.0, 1.0);
    g_tunnel = mix(g_sky, g_H, 0.35) * 0.80;                             // the tube's far end: a soft tinted glow

    // ---- field
    float fi = clamp(fieldIntensity, 0.0, 1.0);
    g_densBase = clamp(u_density, 0.0, 1.0);
    g_dens = clamp(g_densBase + 0.3 * fi, 0.0, 1.0);
    g_burst = 0.3 * clamp(spawnBurst, 0.0, 1.0);
    g_size = 0.52 * clamp(u_cubeSize, 0.5, 1.5) * (1.0 + 0.12 * fi);
    g_rise = clamp(u_rise, 0.0, 1.0);
    g_steer = clamp(u_steer, 0.0, 1.0);
    g_tess = Ta;
    g_spin = iTime * 0.6;
    g_topMax = 1.95;                                                     // 2 * max half size (0.95) + margin

    // ---- warp
    float wp = clamp(warpPulse, 0.0, 1.0);
    g_twist  = 0.45 * Tw;                                                // max twist angle (rad), reached at dz 80
    g_bend   = Tw;
    g_tube   = smoothstep(0.65, 1.0, T) * clamp(u_tripWarp, 0.0, 1.0);
    g_breath = 0.05 * Tw * (0.5 + 0.5 * sin(iTime * 1.7)) + 0.07 * wp;
    g_warpOn = (g_twist + g_bend + g_tube + g_breath) > 1e-4;
    g_tint = clamp(1.4 * g_tube, 0.0, 1.0);                              // tube tint reaches full a bit before the tube does
    g_haze = mix(g_sky, g_tunnel, 0.85 * g_tint);                        // distant cubes fade to this (the sky colour outside the tube)
    // Lipschitz safety: 1 / (largest singular value of the warp Jacobian); checked numerically (sigma max <= 1/g_stepFac)
    g_stepFac = 0.97 / (1.0 + g_breath + 0.5 * g_twist + 0.4 * g_bend + 0.7 * g_tube);

    // ---- forward motion (drivesPhase; the surge is bounded and non-reversing by design)
    g_camZ = 14.0 * u_flyPhase + 3.0 * clamp(speedBoost, 0.0, 1.0);
    g_camX = 0.0;

    // ---- autopilot knots (pure functions of absolute knot index: deterministic)
    g_k0 = floor((g_camZ - 12.0) / KL);
    for (int j = 0; j < KN; j++) g_kx[j] = knotX(g_k0 + float(j));

    // ---- ship
    float bankAmt = clamp(u_bank, 0.0, 1.5);
    float zs = g_camZ + SHIP_AHEAD;
    float slope = pathSlope(zs);
    g_shipYaw = atan(slope) * 0.8;
    g_shipRoll = atan(slope * 1.3) * bankAmt + 0.12 * clamp(bankJitter, 0.0, 1.0) * sin(iTime * 21.0);
    g_shipPos = vec3(pathX(zs), 0.2 + 0.02 * sin(iTime * 2.3), zs);

    // ---- camera: follows the path at its own z, lagging by up to 2 units, and rolls with it
    float zl = g_camZ - 2.0 * clamp(u_camLag, 0.0, 1.0);
    g_camX = pathX(zl);
    float camSlope = pathSlope(zl);
    float camRoll = 0.55 * atan(camSlope * 1.3) * bankAmt;
    vec3 ro = vec3(g_camX, clamp(u_camHeight, 0.6, 2.0), g_camZ);
    vec3 fwd = normalize(vec3(0.6 * camSlope, 0.04, 1.0));               // pitch up 0.04: horizon at 45% height
    vec3 side = normalize(cross(vec3(0.0, 1.0, 0.0), fwd));
    vec3 up = cross(fwd, side);
    float cr = cos(camRoll), sr = sin(camRoll);
    vec3 sideR = side * cr - up * sr;
    vec3 upR = up * cr + side * sr;
    float focal = 1.25 * (1.0 - 0.1 * clamp(speedBoost, 0.0, 1.0));
    vec3 rd = normalize(fwd * focal + sideR * uv.x + upR * uv.y);
    float pix = 1.0 / (iResolution.y * focal);

    // sky coordinates and their derivatives, in uniform flow (9.17.2)
    vec2 sq = vec2(dot(rd, side), dot(rd, up)) / max(dot(rd, fwd), 0.05);
    vec2 sqw = fwidth(sq);
    float wsq = max(sqw.x, sqw.y);

    // ---- march
    float tFloor = (rd.y < -1e-5) ? -ro.y / rd.y : 1e9;
    float tEnd = g_warpOn ? MAX_DIST : min(tFloor, MAX_DIST);
    int maxSteps = int(mix(80.0, 160.0, clamp(u_quality, 0.0, 1.0)) * (g_warpOn ? 1.25 : 1.0));   // grazing wall rays need a few more
    float t = 0.05, tPrev = 0.05, prevY = ro.y, mat = 0.0;
    bool hit = false;
    int steps = 0;
    for (int i = 0; i < STEP_CAP; i++) {
        if (i >= maxSteps) break;
        steps = i;
        vec3 p = ro + rd * t;
        vec2 h = map(p);
        if (g_warpOn && g_qy < 0.0) {                                    // crossed the warped floor
            t = tPrev + (t - tPrev) * prevY / max(prevY - g_qy, 1e-5);
            mat = 3.0; hit = true; break;
        }
        if (h.x < (g_warpOn ? 0.0016 : 0.0006) * t + 0.001) { mat = h.y; hit = true; break; }
        prevY = g_qy; tPrev = t;
        float stepLen = g_warpOn ? min(h.x, 0.5 + 0.08 * t) : h.x;
        t += stepLen;
        if (t > tEnd) break;
        if (!g_warpOn && rd.y >= 0.0 && p.y > g_topMax) break;           // above every cube, going up: sky
    }
    if (!hit) {
        if (t < tEnd && t <= MAX_DIST && !(rd.y >= 0.0 && ro.y + rd.y * t > g_topMax)) {
            hit = true; mat = map(ro + rd * t).y;                        // step-exhausted: a hit, not a crack
        } else if (tFloor < 1e8) {
            hit = true; mat = 3.0; t = tFloor;                           // floor, analytic (to the horizon)
        }
    }

    // ---- shade
    vec3 col;
    float tScene = 1e9;
    vec3 L = normalize(vec3(-0.45, 0.8, -0.4));                           // ray-traced sun (behind left: lights the faces we look at)
    if (hit && mat < 1.5) {
        // ---------------- cube
        tScene = t;
        vec3 pos = ro + rd * t;
        vec3 q = warpP(pos);
        float qy = q.y;
        Cell kc;
        nearestCube(q, kc);
        vec3 lp = q - kc.c;
        vec3 n = calcNormal(pos, t);
        float hc = hcOf(kc.h);
        vec3 alb = cubeColour(hc);
        alb = clamp(hueRot(alb, Tp * (0.3 * (hc - 0.5) + 0.2 * sin(iTime * 0.4 + hc * TAU))), 0.0, 1.0);   // small hue drift: the palette stays recognisable
        alb = mix(alb, clamp(hueRot(g_H, iTime * 0.5 + hc * 3.0), 0.0, 1.0),
                  0.5 * kc.tess * (0.5 + 0.5 * sin(iTime * 2.0 + hc * 20.0)));      // phasing tesseracts
        float fpE = pix * t / max(abs(dot(n, rd)), 0.25);
        vec3 la = abs(lp);                                               // cube-local face (the warp may rotate the cube)
        vec3 an = (la.x >= la.y && la.x >= la.z) ? vec3(1.0, 0.0, 0.0) : ((la.y >= la.z) ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0));
        float faceF = mix(mix(1.0, 0.78, step(an.z, an.x)), 1.12, step(0.7, an.y)); // sides darker, top lighter
        if (Tp > 0.001) alb = mix(alb, facePattern(lp, an, kc.b, alb, fpE, hc), Tp);
        float flash = clamp(cubeFlash, 0.0, 1.0) * secondaryMask(hc);
        // thin black outlines on the cube's edges (distance to the nearest edge on the face)
        vec3 m3 = abs(lp);
        float mx = max(m3.x, max(m3.y, m3.z)), mn = min(m3.x, min(m3.y, m3.z));
        float eDist = kc.b - (m3.x + m3.y + m3.z - mx - mn);
        float ow = clamp(u_outline, 0.0, 2.0);
        float wO = ow * (1.2 * fpE + 0.006);
        float aa = 0.8 * fpE;
        float ca = Ta * 1.5 * fpE;                                       // chromatic split of the outline
        vec3 lineM = 1.0 - smoothstep(vec3(wO - aa), vec3(wO + aa), vec3(eDist + ca, eDist, eDist - ca));
        lineM *= clamp(ow * 4.0, 0.0, 1.0);
        vec3 cFlat = alb * faceF + g_S * 0.9 * flash;
        col = cFlat * (1.0 - lineM);
        if (look > 0.001) {
            float dif = max(dot(n, L), 0.0);
            float sh = softShadow(pos + n * 0.02, L);
            float ao = mix(1.0, calcAO(pos, n) * (0.6 + 0.4 * smoothstep(0.0, 0.7, qy)), 0.65);
            float fres = pow(1.0 - max(dot(n, -rd), 0.0), 3.0);
            float spec = pow(max(dot(n, normalize(L - rd)), 0.0), 40.0) * sh;
            vec3 cRT = alb * (0.58 + 0.75 * dif * sh) * ao * mix(1.0, faceF, 0.5)
                     + g_H * fres * 0.45 + mix(vec3(1.0), g_A, 0.3) * spec * 0.35 + g_S * 0.9 * flash;
            col = mix(col, cRT * (1.0 - 0.85 * lineM), look);
        }
        float fade = 1.0 - exp(-max(t - 6.0, 0.0) * 0.025 * u_fog);
        fade = max(fade, smoothstep(70.0, 96.0, t));                     // always gone before MAX_DIST
        col = mix(col, g_haze, fade);
    } else if (hit && mat < 2.5) {
        // ---------------- ship
        tScene = t;
        vec3 pos = ro + rd * t;
        vec3 n = calcNormal(pos, t);
        vec3 base = g_floor * 0.42;
        vec3 Ls = normalize(vec3(-0.55, 0.8, -0.25));                     // flat light from the upper left
        col = base * (0.55 + 0.75 * max(dot(n, Ls), 0.0));
        if (look > 0.001) {
            float sh = softShadow(pos + n * 0.02, L);
            float fres = pow(1.0 - max(dot(n, -rd), 0.0), 3.0);
            float spec = pow(max(dot(n, normalize(L - rd)), 0.0), 60.0) * sh;
            vec3 cRT = base * (0.4 + 0.9 * max(dot(n, L), 0.0) * sh) + g_H * fres * 0.15 + vec3(spec * 0.5);
            col = mix(col, cRT, look);
        }
    } else if (hit) {
        // ---------------- floor
        tScene = t;
        vec3 pos = ro + rd * t;
        vec3 nF = vec3(0.0, 1.0, 0.0);
        vec3 qF = pos;
        if (g_warpOn) {
            qF = warpP(pos);
            const float e = 0.05;
            nF = normalize(vec3(warpP(pos + vec3(e, 0.0, 0.0)).y, warpP(pos + vec3(0.0, e, 0.0)).y,
                                warpP(pos + vec3(0.0, 0.0, e)).y) - qF.y);
        }
        vec3 horizon = mix(g_floor, g_haze, 0.62);
        vec3 fcol = mix(g_floor, horizon, 1.0 - exp(-t * 0.03));          // mid grey near, light grey far
        if (Tp > 0.001) {
            // op-art pattern as a MODULATION of the neutral floor colour (a faint warm cast only)
            float fpF = pix * t / max(abs(dot(nF, rd)), 0.02);
            vec2 pc = qF.xz * 1.3;
            pc.y += 0.6 * sin(qF.x * 0.5 + iTime * 0.9);                  // op-art ripple (bounded stretch, hence the 1.4)
            float chk = checkerW(pc, vec2(fpF * 1.3 * 1.4));
            float rings = stripesW(length(qF.xz - g_shipPos.xz) * 0.6 - iTime * 1.2, fpF * 0.6);
            float pat = mix(chk, rings, 0.6 * smoothstep(0.55, 0.9, T));
            vec3 pa = clamp(fcol * mix(0.72, 1.18, pat) * mix(vec3(1.0), mix(vec3(1.0), g_P, 0.12), pat), 0.0, 1.0);
            float seam = 1.0 - g_tube * smoothstep(14.0, 20.0, abs(qF.x - g_camX));
            fcol = mix(fcol, pa, Tp * 0.8 * exp(-t * 0.02) * seam);
        }
        if (look > 0.001) {
            float sh = softShadow(pos + nF * 0.02, L);
            float ao = 0.45 + 0.55 * smoothstep(0.0, 1.1, map(pos + nF * 0.15).x);
            vec4 rf = traceRefl(pos + nF * 0.02, reflect(rd, nF));
            float fr = 0.06 + 0.94 * pow(1.0 - max(dot(nF, -rd), 0.0), 5.0);
            vec3 fRT = fcol * (0.62 + 0.38 * sh) * ao;
            float rw = rf.w * clamp(0.12 + 0.5 * fr, 0.0, 0.55) * (1.0 - 0.5 * g_tube);
            fRT = mix(fRT, rf.rgb, rw);
            fcol = mix(fcol, fRT, look);
        }
        col = fcol;
    } else {
        col = skyColour(sq, wsq, Ta);
    }

    portals(col, ro, rd, tScene, Ta, pix);

    if (look > 0.001) {
        vec2 q2 = frag / iResolution.xy;
        col *= mix(1.0, 0.6 + 0.4 * pow(16.0 * q2.x * q2.y * (1.0 - q2.x) * (1.0 - q2.y), 0.2), 0.6 * look);
    }
    col *= u_exposure;
    {   // gentle shoulder: values above 0.9 roll off smoothly instead of clipping flat (exposure still scales everything)
        const float K = 0.9;
        vec3 ov = max(col - K, 0.0);
        col = min(col, vec3(K)) + (1.0 - K) * tanh(ov / (1.0 - K));
    }

    // ---- debug views
    if (u_debugView == 1) {
        // top-down field map, bottom left: cubes (after carve and rise), path (green), ship (white), camera (blue)
        const float S = 300.0;
        if (frag.x < S && frag.y < S) {
            vec2 mp = frag / S;
            vec2 w = vec2(g_camX + (mp.x - 0.5) * 28.0, g_camZ - 6.0 + mp.y * 70.0);
            Cell k = getCell(floor(w / C));
            vec3 mc = vec3(0.12);
            vec2 dl = abs(w - k.c.xz) - vec2(k.b);
            if (max(dl.x, dl.y) < 0.0) mc = mix(vec3(0.25), cubeColour(hcOf(k.h)), k.pres);
            mc = mix(mc, vec3(0.2, 1.0, 0.4), 1.0 - smoothstep(0.08, 0.2, abs(w.x - pathX(w.y))));
            mc = mix(mc, vec3(1.0), 1.0 - smoothstep(0.3, 0.45, length(w - g_shipPos.xz)));
            mc = mix(mc, vec3(0.3, 0.6, 1.0), 1.0 - smoothstep(0.3, 0.45, length(w - vec2(g_camX, g_camZ))));
            col = mc;
        }
    } else if (u_debugView == 2) {
        float s = float(steps) / float(maxSteps);
        col = mix(vec3(0.0, 0.1, 0.4), vec3(1.0, 0.2, 0.0), s);
    }

    FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
