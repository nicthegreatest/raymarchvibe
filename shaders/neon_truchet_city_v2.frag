#version 330 core
out vec4 FragColor;

// ============================================================================
// Neon Truchet City v2 - "Circuit City"            (Stage 3: audio wired)
//
// A raymarched metallic city that is also a circuit board:
//  * PCB deck: graphite/steel substrate etched with a 4-level quadtree
//    (multi-scale) Truchet pattern of gold & copper traces, solder vias and
//    flowing micro-pulses. Coarse traces end on vias at scale changes.
//  * Macro 3D Truchet conduits: brushed titanium / aluminium quarter-torus bus
//    pipes with gold junction collars, recessed neon data channels and
//    continuous (junction-crossing, jitter-free) data pulse fronts.
//  * IC towers: QFP-style graphite package with gold gull-wing pins and
//    conduit sockets, steel shaft with cooling fins or quadtree logic bays,
//    aluminium/titanium crown with recursive rooftop pads and a beacon.
//  * Look: metallic GGX dual-lobe speculars with F0 and tone taken from the
//    @aecyydesign metal gradient library (linear stops), soft shadows, AO,
//    one glossy reflection bounce, neon up-bounce, height fog,
//    step-length-weighted neon haze.
//  * Camera Angle: 0 = low skyline glide down a tower-free avenue,
//    1 = steep overhead macro PCB view. The avenue is carved out of the tower
//    field, so the camera can never clip a building at any angle/height.
//
// Audio (Stage 3): standard getAudio() helper (log windows, sensitivity,
// stuck-bass -> mids fallback, beatAge). Bass = conduit pulse boost + lens
// breath; mids = channel/haze glow + tower bays; treble = trace sparkle +
// recursion-depth lighting; beats = pulse flash, beacon flash, hue nudge.
// Silence (or Audio Reactivity 0) = every hook 0 = the exact Stage 1 look.
// Trip Intensity scales every hook (0 calm, 1 designed, 2 punchy).
// Never multiplies iTime by a global speed uniform (the app owns global speed).
// ============================================================================

uniform vec2 iResolution;
uniform float iTime;
uniform vec4 iAudioBands;      // raw bands (bass, mids, treble, level)
uniform vec4 iAudioBandsAtt;   // enveloped bands (attack/decay smoothed)

// --- UI Controls ---
uniform float u_camAngle = 0.48;     // {"widget":"slider", "group":"Camera", "label":"Camera Angle (0 skyline, 1 overhead PCB)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_camSpeed = 1.0;      // {"widget":"slider", "group":"Camera", "label":"Camera Speed", "min":0.0, "max":3.0, "step":0.01, "smooth":true, "drivesPhase":"u_camPhase"}
uniform float u_camPhase; // written by the app from u_camSpeed (not a slider)
uniform float u_camHeight = 1.0;     // {"widget":"slider", "group":"Camera", "label":"Camera Height", "min":0.5, "max":2.0, "step":0.01, "smooth":true}
uniform float u_recursion = 2.5;     // {"widget":"slider", "group":"Quality", "label":"Recursion Detail", "min":0.0, "max":3.0, "step":0.01, "smooth":true}
uniform float u_pulseSpeed = 1.0;    // {"widget":"slider", "group":"Motion", "label":"Pulse Speed", "min":0.0, "max":3.0, "step":0.01, "smooth":true, "drivesPhase":"u_pulsePhase"}
uniform float u_pulsePhase; // written by the app from u_pulseSpeed (not a slider)
uniform float u_glow = 1.0;          // {"widget":"slider", "group":"Look", "label":"Glow", "min":0.0, "max":3.0, "step":0.01, "smooth":true}
uniform float u_metalSheen = 1.0;    // {"widget":"slider", "group":"Look", "label":"Metal Sheen", "min":0.0, "max":2.0, "step":0.01, "smooth":true}
uniform float u_fog = 1.0;           // {"widget":"slider", "group":"Look", "label":"Fog", "min":0.0, "max":3.0, "step":0.01, "smooth":true}
uniform float u_hueCycle = 0.05;     // {"widget":"slider", "group":"Colour", "label":"Hue Cycle", "min":0.0, "max":1.0, "step":0.01, "smooth":true, "drivesPhase":"u_hueCyclePhase"}
uniform float u_hueCyclePhase; // written by the app from u_hueCycle (not a slider)
uniform float u_exposure = 1.0;      // {"widget":"slider", "group":"Look", "label":"Exposure", "min":0.3, "max":3.0, "step":0.01, "smooth":true}
uniform int u_maxSteps = 170;        // {"widget":"slider", "group":"Quality", "label":"Max Steps", "min":64, "max":260}
uniform float u_trip = 1.0;           // {"widget":"slider", "group":"Audio", "label":"Trip Intensity", "min":0.0, "max":2.0, "step":0.01, "smooth":true}
uniform float u_audioReact = 1.0;     // {"widget":"slider", "group":"Audio", "label":"Audio Reactivity", "min":0.0, "max":2.0, "step":0.01, "smooth":true}
uniform float u_audioSens = 0.0;      // {"widget":"slider", "group":"Audio", "label":"Audio Sensitivity (octaves)", "min":-3.0, "max":3.0, "step":0.01, "smooth":true}
uniform float u_beatThreshold = 0.45; // {"widget":"slider", "group":"Audio", "label":"Beat Threshold", "min":0.1, "max":0.9, "step":0.01}
uniform int u_debugView = 0;          // {"widget":"slider", "group":"Debug", "label":"Debug View (0 off, 1 meters)", "min":0, "max":1}

// Palette (neon data pulses, LEDs, logic bays, atmospheric bounce)
uniform vec3 u_primaryColor = vec3(0.10, 0.78, 1.00);   // {"widget":"color", "group":"Colour", "palette":true, "label":"Primary Color"}
uniform vec3 u_secondaryColor = vec3(1.00, 0.24, 0.62); // {"widget":"color", "group":"Colour", "palette":true, "label":"Secondary Color"}
uniform vec3 u_accentColor = vec3(0.62, 1.00, 0.38);    // {"widget":"color", "group":"Colour", "palette":true, "label":"Accent Color"}
// --- End UI Controls ---

const float PI = 3.14159265359;
const float TAU = 6.28318530718;
const int STEP_CAP = 260;
const int REFL_STEPS = 72;
const int SHADOW_STEPS = 28;
const float MAX_DIST = 60.0;

// ---------------------------------------------------------------------------
// Audio helper (standard block, AUDIO_REACTIVITY.md 3.3)
// ---------------------------------------------------------------------------
float bandLevel(float v, float lo, float hi, float sens) {
    float a = log2(lo) - sens;
    float b = log2(hi) - sens;
    return clamp((log2(max(v, 1e-6)) - a) / (b - a), 0.0, 1.0);
}
const vec2 WIN_BASS = vec2(0.01, 0.5);
const vec2 WIN_MID  = vec2(0.005, 0.5);
const vec2 WIN_TREB = vec2(0.0005, 0.2);

struct Audio {
    float bass, mids, treb, level;   // conditioned 0..2 (x Audio Reactivity)
    float Lb, Lm, Lt, pinned, LbEff; // un-scaled levels, stuck-bass amount, effective bass
};

Audio getAudio() {
    Audio A;
    float react = clamp(u_audioReact, 0.0, 2.0);
    float sens = clamp(u_audioSens, -3.0, 3.0);
    // loud masters pin bass at 1.0 -> fall back to mids (pushed up 1.5 octaves)
    A.pinned = smoothstep(0.85, 0.98, iAudioBandsAtt.x);
    A.Lb = bandLevel(iAudioBandsAtt.x, WIN_BASS.x, WIN_BASS.y, sens);
    A.Lm = bandLevel(iAudioBandsAtt.y, WIN_MID.x,  WIN_MID.y,  sens - 1.5 * A.pinned);
    A.Lt = bandLevel(iAudioBandsAtt.z, WIN_TREB.x, WIN_TREB.y, sens - 0.75 * A.pinned);
    float LtRaw = bandLevel(iAudioBands.z, WIN_TREB.x, WIN_TREB.y, sens - 0.75 * A.pinned);
    A.LbEff = mix(A.Lb, A.Lm, A.pinned);
    A.bass  = A.LbEff * react;
    A.mids  = A.Lm * react;
    A.treb  = max(A.Lt, 0.8 * LtRaw) * react;   // raw treble keeps the sparkle crisp
    A.level = (A.LbEff + A.Lm + A.Lt) / 3.0 * react;
    return A;
}

// Beat freshness: 1 just after a hit, falling to 0 as the envelope decays through [thr, thr+span]
float beatAge(float L, float thr, float span) {
    return clamp((L - thr) / span, 0.0, 1.0);
}

float meterBar(vec2 px, float x0, float v) {
    return step(x0, px.x) * step(px.x, x0 + 14.0) *
           step(20.0, px.y) * step(px.y, 20.0 + 160.0 * clamp(v, 0.0, 1.0));
}
const float SLAB_TOP = 1.0;      // conduit slab occupies y in [0, 1]
const float TOWER_TOP = 6.0;     // nothing in the scene is higher than this
const float CORRIDOR = 1.9;      // tower-free half width of the camera avenue (cell units)

// Material IDs (map().y)
const float MAT_DECK = 0.0;
const float MAT_TUBE = 1.0;
const float MAT_COLLAR = 2.0;
const float MAT_CAP = 3.0;
const float MAT_LED = 4.0;
const float MAT_TOWER = 5.0;
const float MAT_PIN = 6.0;
const float MAT_BEACON = 7.0;

// ---------------------------------------------------------------------------
// Metal gradient library (@aecyydesign), linear stops 0% (bright) .. 100% (dark)
// ---------------------------------------------------------------------------
#define GRAPHITE vec3(0.6514,0.6654,0.6867), vec3(0.2542,0.2705,0.2918), vec3(0.0423,0.0482,0.0561), vec3(0.0012,0.0015,0.0021)
#define STEEL    vec3(0.6724,0.7305,0.7913), vec3(0.2705,0.3325,0.4072), vec3(0.0742,0.1022,0.1384), vec3(0.0091,0.0144,0.0232)
#define TITANIUM vec3(0.7682,0.7529,0.7231), vec3(0.4072,0.3864,0.3564), vec3(0.1470,0.1384,0.1248), vec3(0.0242,0.0222,0.0194)
#define ALUMINUM vec3(0.7913,0.8469,0.9047), vec3(0.4287,0.5089,0.5972), vec3(0.1559,0.2086,0.2747), vec3(0.0232,0.0343,0.0529)
#define GOLD     vec3(0.9216,0.7991,0.4793), vec3(0.7231,0.4793,0.1329), vec3(0.3916,0.1981,0.0252), vec3(0.0685,0.0319,0.0052)
#define BRASS    vec3(0.8388,0.7605,0.4678), vec3(0.5841,0.4452,0.1441), vec3(0.2623,0.1779,0.0356), vec3(0.0437,0.0296,0.0070)
#define COPPER   vec3(0.9047,0.6105,0.4678), vec3(0.6939,0.2582,0.1221), vec3(0.3325,0.0782,0.0273), vec3(0.0482,0.0103,0.0040)

const int M_GRAPHITE = 0;
const int M_STEEL = 1;
const int M_TITANIUM = 2;
const int M_ALUMINUM = 3;
const int M_GOLD = 4;
const int M_BRASS = 5;
const int M_COPPER = 6;

vec3 ramp4(vec3 a, vec3 b, vec3 c, vec3 d, float x) {
    x = clamp(x, 0.0, 1.0) * 3.0;
    if (x < 1.0) return mix(a, b, x);
    if (x < 2.0) return mix(b, c, x - 1.0);
    return mix(c, d, x - 2.0);
}
vec3 metalRamp(int m, float x) {
    if (m == M_GRAPHITE) return ramp4(GRAPHITE, x);
    if (m == M_STEEL)    return ramp4(STEEL, x);
    if (m == M_TITANIUM) return ramp4(TITANIUM, x);
    if (m == M_ALUMINUM) return ramp4(ALUMINUM, x);
    if (m == M_GOLD)     return ramp4(GOLD, x);
    if (m == M_BRASS)    return ramp4(BRASS, x);
    return ramp4(COPPER, x);
}
// Lighting energy -> metal colour along its 4-stop ramp (dark stop in shadow,
// bright stop in highlight, past the bright stop toward a hot glint).
vec3 metalTone(int m, float e) {
    float k = 1.0 - exp(-e * 1.5);
    vec3 c = metalRamp(m, 1.0 - k) * (0.18 + 0.82 * k);
    c += metalRamp(m, 0.0) * (1.0 - exp(-max(e - 1.1, 0.0))) * 0.6;
    return c;
}

// ---------------------------------------------------------------------------
// Per-frame globals (set once in main)
// ---------------------------------------------------------------------------
float g_R = 0.062;        // conduit radius
float g_time;             // pulse clock
float g_rec;              // recursion detail
vec3 g_pal0, g_pal1, g_pal2;
vec3 g_L1 = vec3(0.0);    // key light dir
float g_hBoost, g_hFlash, g_hGlow, g_hSparkle, g_hTower, g_hRec, g_hBeacon;

// Written by map() for the closest surface
float g_id;     // per-element hash
float g_s;      // conduit arc parameter 0..1
float g_phi;    // conduit cross-section angle
float g_part;   // tower part: 1 IC body, 2 shaft, 3 fins, 4 crown, 5 antenna, 6 socket
float g_neonD;  // distance to nearest neon emitter
float g_neonT;  // 0 conduit channel, 1 LED
float g_specWiden = 0.0;
float g_envSun = 1.0;      // sun-disc weight in env() (faded in rough/thin reflections)   // set by getSurf(): distance-based specular widening

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float hash31(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}
vec3 hash32(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yxz + 33.33);
    return fract((p3.xxy + p3.yzz) * p3.zyx);
}
float lum(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
vec3 hueRot(vec3 c, float a) {
    const vec3 k = vec3(0.57735);
    float ca = cos(a);
    return c * ca + cross(k, c) * sin(a) + k * dot(k, c) * (1.0 - ca);
}
vec3 palette3(float x) {
    x = fract(x) * 3.0;
    if (x < 1.0) return mix(g_pal0, g_pal1, smoothstep(0.0, 1.0, x));
    if (x < 2.0) return mix(g_pal1, g_pal2, smoothstep(0.0, 1.0, x - 1.0));
    return mix(g_pal2, g_pal0, smoothstep(0.0, 1.0, x - 2.0));
}
float sdBox(vec3 p, vec3 b) {
    vec3 q = abs(p) - b;
    return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0);
}
float sdRoundBox(vec3 p, vec3 b, float r) {
    vec3 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0) - r;
}
float corridorZ(float x) { return 2.2 * sin(x * 0.06) + 1.1 * sin(x * 0.023 + 1.3); }

// ---------------------------------------------------------------------------
// Towers (one optional tower per 1x1 column; never inside the camera avenue)
// ---------------------------------------------------------------------------
struct Tower { float has; float r; float r2; float H; float y1; float y2; float w1; float w2; float w3; float fins; };

Tower towerAt(vec2 col) {
    Tower T;
    vec2 c = col + 0.5;
    float h = hash21(col * 1.13 + 17.3);
    float clear = abs(c.y - corridorZ(c.x));
    float prob = (clear > CORRIDOR) ? (0.14 + 0.32 * smoothstep(3.8, 2.2, clear)) : 0.0;
    T.has = step(h, prob);
    T.r = hash21(col * 0.71 + 91.7);
    T.r2 = hash21(col * 1.91 + 3.3);
    T.H = 2.2 + 3.4 * T.r * T.r;                  // 2.2 .. 5.6
    T.y1 = 1.15 + 0.3 * T.r2;                     // IC package top
    T.y2 = T.y1 + (T.H - T.y1) * mix(0.55, 0.78, T.r2);
    T.w1 = 0.43;
    T.w2 = mix(0.30, 0.355, T.r);
    T.w3 = T.w2 * mix(0.62, 0.8, T.r2);
    T.fins = step(0.45, T.r2);
    return T;
}

// Bus plaza: a column left as open recursive PCB deck (no conduits). Much
// more common inside the camera avenue so it never reads as a uniform row.
float plazaRaw(vec2 col) {      // ignores towers (caller already knows there is none)
    vec2 c = col + 0.5;
    float clear = abs(c.y - corridorZ(c.x));
    float hc = hash21(col * 0.913 + vec2(41.7, 7.3));
    return step(hc, (clear < CORRIDOR) ? 0.36 : 0.06);
}
float plazaAt(vec2 col) { return plazaRaw(col) * (1.0 - towerAt(col).has); }

// Quarter torus (radius 0.5) around the cell edge at (+.5,+.5) in (u,v), w out of plane
float qTorus(vec2 uv, float w, out float s, out float phi) {
    vec2 pp = uv - 0.5;
    s = clamp(atan(-pp.y, -pp.x + 1e-7) / (0.5 * PI), 0.0, 1.0);
    vec2 cs = vec2(length(pp) - 0.5, w);
    phi = atan(cs.y, cs.x + 1e-7);
    return length(cs) - g_R;
}

// ---------------------------------------------------------------------------
// Scene SDF - vec2(distance, material). All geometry of a column lies inside
// that column, so the marcher clamps steps to column boundaries.
// ---------------------------------------------------------------------------
vec2 map(vec3 p) {
    vec2 col = floor(p.xz);
    vec3 q = vec3(p.x - col.x - 0.5, p.y, p.z - col.y - 0.5);
    vec2 res = vec2(p.y, MAT_DECK);
    g_neonD = 1e3; g_neonT = 0.0;
    g_id = hash21(col); g_s = 0.0; g_phi = 0.0; g_part = 0.0;

    Tower T = towerAt(col);
    if (T.has > 0.5) {
        if (p.y > T.H + 0.6) return vec2(min(res.x, p.y - T.H - 0.4), res.y);
        float d1 = sdRoundBox(q - vec3(0.0, T.y1 * 0.5, 0.0), vec3(T.w1, T.y1 * 0.5, T.w1), 0.03);
        float d2 = sdBox(q - vec3(0.0, (T.y1 + T.y2) * 0.5, 0.0), vec3(T.w2, (T.y2 - T.y1) * 0.5, T.w2));
        float dF = 1e3;
        if (T.fins > 0.5) {
            float fz = (fract(q.z * 9.0) - 0.5) / 9.0;
            dF = max(sdBox(q - vec3(0.0, (T.y1 + T.y2) * 0.5, 0.0), vec3(T.w2 + 0.035, (T.y2 - T.y1) * 0.5 - 0.05, T.w2 - 0.03)),
                     abs(fz) - 0.009) - 0.004;   // rounded fin edges: smooth highlights, no 1px rims
        }
        float d3 = sdRoundBox(q - vec3(0.0, (T.y2 + T.H) * 0.5, 0.0), vec3(T.w3, (T.H - T.y2) * 0.5, T.w3), 0.012);
        float dA = max(length(q.xz) - 0.012, abs(q.y - (T.H + 0.13)) - 0.13);
        // gull-wing pins along all four sides of the IC package
        vec2 a = abs(q.xz);
        float lz = (fract(q.z * 14.0 + 0.5) - 0.5) / 14.0;
        float lx = (fract(q.x * 14.0 + 0.5) - 0.5) / 14.0;
        float legX = max(sdBox(vec3(a.x - (T.w1 + 0.022), q.y - 0.03, lz), vec3(0.024, 0.03, 0.011)), a.y - (T.w1 - 0.06));
        float legZ = max(sdBox(vec3(lx, q.y - 0.03, a.y - (T.w1 + 0.022)), vec3(0.011, 0.03, 0.024)), a.x - (T.w1 - 0.06));
        float dPin = min(legX, legZ);
        // conduit sockets where the neighbours' conduits arrive (side face centres, y = .5)
        float sx = max(length(vec2(q.y - 0.5, q.z)) - g_R * 1.3, abs(a.x - 0.4675) - 0.0325);
        float sz = max(length(vec2(q.y - 0.5, q.x)) - g_R * 1.3, abs(a.y - 0.4675) - 0.0325);
        float dS = min(sx, sz);
        float dB = length(q - vec3(0.0, T.H + 0.28, 0.0)) - 0.045;

        float dT = d1; g_part = 1.0;
        if (d2 < dT) { dT = d2; g_part = 2.0; }
        if (dF < dT) { dT = dF; g_part = 3.0; }
        if (d3 < dT) { dT = d3; g_part = 4.0; }
        if (dA < dT) { dT = dA; g_part = 5.0; }
        if (dS < dT) { dT = dS; g_part = 6.0; }
        if (dT < res.x) res = vec2(dT, MAT_TOWER);
        if (dPin < res.x) res = vec2(dPin, MAT_PIN);
        if (dB < res.x) res = vec2(dB, MAT_BEACON);
        g_neonD = dB; g_neonT = 1.0;
        g_id = hash21(col + 3.7);
        return res;
    }

    // ---- Bus plaza: open deck, neighbours' conduits terminate on capped stubs ----
    if (plazaRaw(col) > 0.5) {
        if (p.y > 0.75) return vec2(min(res.x, p.y - 0.62), res.y);
        // Each neighbour conduit arriving at a plaza face (y = .5) dives down a
        // quarter arc into the gold floor via at the plaza centre: tangent is
        // horizontal at the face and vertical at the deck - nothing floats.
        float dBoxP = sdBox(q - vec3(0.0, 0.5, 0.0), vec3(0.5));
        float dSt = 1e3, dEnd = 1e3, sSt = 0.0, fSt = 0.0;
        for (int e = 0; e < 4; e++) {
            vec2 dir = (e == 0) ? vec2(1.0, 0.0) : ((e == 1) ? vec2(-1.0, 0.0) : ((e == 2) ? vec2(0.0, 1.0) : vec2(0.0, -1.0)));
            vec2 nc = col + dir;
            if (plazaRaw(nc) > 0.5 || towerAt(nc).has > 0.5) continue;
            float al = dot(q.xz, dir);
            float pr = dot(q.xz, vec2(-dir.y, dir.x));
            vec2 uv2 = vec2(al - 0.5, q.y);                 // arc centre on the face edge at deck level
            vec2 cs = vec2(length(uv2) - 0.5, pr);
            float d = max(length(cs) - g_R, dBoxP);
            float sa = clamp(atan(-uv2.x, uv2.y + 1e-7) / (0.5 * PI), 0.0, 1.0);   // 0 at face, 1 at floor
            float dc = max(d - g_R * 0.32, (1.0 - sa) * 0.785 - 0.035);           // brass collar at the via
            if (d < dSt) { dSt = d; sSt = sa; fSt = atan(cs.y, cs.x + 1e-7); }
            dEnd = min(dEnd, dc);
        }
        g_neonD = dSt; g_neonT = 0.0;
        if (dSt < res.x) { res = vec2(dSt, MAT_TUBE); g_id = hash21(col + 2.2); g_s = sSt; g_phi = fSt; }
        if (dEnd < res.x) { res = vec2(dEnd, MAT_COLLAR); g_id = hash21(col + 2.2); g_s = sSt; g_phi = fSt; }
        return res;
    }

    // ---- Truchet conduit slab ----
    if (p.y > SLAB_TOP + 0.3) return vec2(min(res.x, p.y - SLAB_TOP - 0.17), res.y);   // tallest cap stack tops out at 1.16
    vec3 cell = vec3(col.x, 0.0, col.y);
    vec3 c3 = p - cell - 0.5;
    // independent hashes per decision (no correlated flip/permutation patterns)
    float h = hash31(cell + vec3(0.37, 0.0, 0.71));
    vec3 hv = hash32(col * 1.731 + 3.17);
    vec3 fl = step(0.5, hv) * 2.0 - 1.0;   // always +-1 (sign() can return 0 -> extruded slabs)
    c3 *= fl;
    float perm = fract(hv.x * 7.31 + hv.y * 3.17 + h * 1.93);
    if (perm < 0.333) c3 = c3.yzx; else if (perm < 0.666) c3 = c3.zxy;

    float s1, s2, s3, f1, f2, f3;
    float d1 = qTorus(c3.xy, c3.z, s1, f1);
    float d2 = qTorus(vec2(-c3.y, c3.z), c3.x, s2, f2);
    float d3 = qTorus(vec2(-c3.x, -c3.z), c3.y, s3, f3);
    float dBoxC = sdBox(c3, vec3(0.5));      // clip ring remnants to the cell
    d1 = max(d1, dBoxC); d2 = max(d2, dBoxC); d3 = max(d3, dBoxC);
    float dT = d1, sT = s1, fT = f1, k = 0.0;
    if (d2 < dT) { dT = d2; sT = s2; fT = f2; k = 1.0; }
    if (d3 < dT) { dT = d3; sT = s3; fT = f3; k = 2.0; }
    // gold junction collars at both ends of every segment (arc length from end)
    float e1 = min(s1, 1.0 - s1), e2 = min(s2, 1.0 - s2), e3 = min(s3, 1.0 - s3);
    float dC = min(max(d1 - g_R * 0.32, e1 * 0.785 - 0.04),
               min(max(d2 - g_R * 0.32, e2 * 0.785 - 0.04),
                   max(d3 - g_R * 0.32, e3 * 0.785 - 0.04)));
    g_neonD = dT; g_neonT = 0.0;
    if (dT < res.x) { res = vec2(dT, MAT_TUBE); g_id = fract(h * 91.7 + k * 0.371); g_s = sT; g_phi = fT; }
    if (dC < res.x) { res = vec2(dC, MAT_COLLAR); g_id = fract(h * 91.7 + k * 0.371); g_s = sT; g_phi = fT; }

    // Varied terminations where the column's top conduit leaves the slab:
    // gold via disc / tall copper-brass stack / flush LED / square heat pad
    vec3 vq = q - vec3(0.0, SLAB_TOP, 0.0);
    // bounding cylinder early-out (exact lower bound for every cap style)
    float dCapB = max(length(vq.xz) - g_R * 2.1 * 1.42, abs(vq.y - 0.04) - 0.13);
    if (dCapB > res.x) return res;
    float ct = hash21(col * 1.37 + 5.9);
    float cr = mix(1.45, 2.1, hash21(col * 0.61 + 8.8));
    float dCap, dLed;
    if (ct < 0.40) {
        dCap = max(max(length(vq.xz) - g_R * cr, abs(vq.y) - 0.02), -(length(vq.xz) - g_R * 0.95));
        dLed = length(vq - vec3(0.0, -0.01, 0.0)) - g_R * 0.75;
    } else if (ct < 0.62) {
        float hh = mix(0.03, 0.075, fract(ct * 13.7));
        dCap = max(max(length(vq.xz) - g_R * 1.3, abs(vq.y - hh) - hh), -(length(vq.xz) - g_R * 0.8));
        dCap = min(dCap, max(length(vq.xz) - g_R * 1.6, abs(vq.y - hh * 2.0) - 0.008));
        dLed = length(vq - vec3(0.0, hh * 2.0 - 0.012, 0.0)) - g_R * 0.62;
    } else if (ct < 0.84) {
        dCap = max(max(length(vq.xz) - g_R * 1.12, abs(vq.y) - 0.012), -(length(vq.xz) - g_R * 0.9));
        dLed = length(vq - vec3(0.0, -0.025, 0.0)) - g_R * 0.85;
    } else {
        dCap = max(sdRoundBox(vq, vec3(g_R * cr, 0.014, g_R * cr), 0.006), -(length(vq.xz) - g_R * 0.9));
        dLed = length(vq - vec3(0.0, -0.012, 0.0)) - g_R * 0.7;
    }
    if (dCap < res.x) { res = vec2(dCap, MAT_CAP); g_id = hash21(col + 5.1); g_s = ct; }
    if (dLed < res.x) { res = vec2(dLed, MAT_LED); g_id = hash21(col + 5.1); }
    if (dLed < g_neonD) { g_neonD = dLed; g_neonT = 1.0; }
    return res;
}

vec3 calcNormal(vec3 p, float eps) {
    vec2 k = vec2(1.0, -1.0);
    return normalize(k.xyy * map(p + k.xyy * eps).x +
                     k.yyx * map(p + k.yyx * eps).x +
                     k.yxy * map(p + k.yxy * eps).x +
                     k.xxx * map(p + k.xxx * eps).x);
}

// ---------------------------------------------------------------------------
// Neon emission
// ---------------------------------------------------------------------------
vec3 neonCol(vec3 p) {
    float f = 0.5 + 0.5 * sin(p.x * 0.21 + 1.3 * sin(p.z * 0.17) + 0.7);
    return mix(g_pal0, g_pal1, smoothstep(0.3, 0.7, f));
}
// Data pulse fronts: phase is a continuous world-space field, so trains run
// smoothly through every junction; clock is linear in time (no jitter).
float pulseField(vec3 p) {
    float ph = dot(p.xz, vec2(0.92, 0.39)) * 0.55 + p.y * 0.35;
    float x = fract(ph - g_time * 0.45);
    float tr = smoothstep(0.62, 0.995, x) * smoothstep(1.0, 0.993, x);
    tr = tr * tr * tr;
    float car = smoothstep(0.35, 0.8, 0.5 + 0.5 * sin(p.x * 0.37 + 2.1 * sin(p.z * 0.29) + p.z * 0.11));
    float x2 = fract(ph * 1.7 - g_time * 1.15 + 0.37);    // fast train (hook)
    float tr2 = smoothstep(0.85, 0.995, x2) * smoothstep(1.0, 0.993, x2);
    return (tr * (0.25 + 0.75 * car) + g_hBoost * tr2 * tr2 * 1.2) * (1.0 + 1.5 * g_hFlash);
}
vec3 conduitEmission(vec3 p) {
    float pf = pulseField(p);
    return neonCol(p) * (0.30 * (1.0 + 0.8 * g_hGlow) + 4.5 * pf) + vec3(1.0, 0.97, 0.92) * min(pf * pf, 1.0) * 2.0;   // white core capped at its silent peak: audio adds colour, not white
}
vec3 ledColor(float id) {
    float throb = 0.65 + 0.35 * sin(iTime * 1.7 + id * TAU);
    return mix(g_pal2, palette3(id), 0.25) * throb * (1.0 + 2.0 * g_hBeacon);
}

// ---------------------------------------------------------------------------
// Raymarcher: column-boundary clamping below TOWER_TOP (no overshoot into a
// neighbour's tower/conduits), analytic skip above it, step-weighted haze.
// ---------------------------------------------------------------------------
float march(vec3 ro, vec3 rd, int maxSteps, float pixel, out vec3 glow, out bool hit) {
    glow = vec3(0.0);
    hit = false;
    float t = 0.0;
    if (ro.y > TOWER_TOP) {
        if (rd.y >= -1e-4) return MAX_DIST;
        t = (ro.y - TOWER_TOP) / (-rd.y);
    }
    vec3 inv = 1.0 / max(abs(rd), vec3(1e-4));
    vec2 dirStep = step(0.0, rd.xz);
    int i;
    for (i = 0; i < STEP_CAP; i++) {
        if (i >= maxSteps) break;
        vec3 p = ro + rd * t;
        if (p.y > TOWER_TOP + 0.01) {
            if (rd.y >= -1e-4) return MAX_DIST;
            t += (p.y - TOWER_TOP) / (-rd.y);
            continue;
        }
        vec2 m = map(p);
        float d = m.x;
        float eps = max(0.0005, pixel * t);
        float nd = g_neonD, nt = g_neonT;
        if (d < eps) { hit = true; break; }
        vec2 f = fract(p.xz);
        vec2 tb = mix(f, 1.0 - f, dirStep) * inv.xz;
        float stepLen = min(d * 0.85, min(tb.x, tb.y) + 0.002);
        if (nd < 0.4) {
            vec3 ec = (nt > 0.5) ? ledColor(g_id) * 0.6 : conduitEmission(p);
            glow += ec * exp(-nd * 28.0) * stepLen;
        }
        t += stepLen;
        if (t > MAX_DIST) break;
    }
    if (!hit && t < MAX_DIST && i >= maxSteps) hit = true;   // step-exhausted = hit
    return t;
}

float softShadow(vec3 ro, vec3 rd, float k) {
    float res = 1.0, t = 0.02;
    vec3 inv = 1.0 / max(abs(rd), vec3(1e-4));
    vec2 dirStep = step(0.0, rd.xz);
    for (int i = 0; i < SHADOW_STEPS; i++) {
        vec3 p = ro + rd * t;
        if (p.y > TOWER_TOP) break;
        float d = map(p).x;
        res = min(res, k * d / t);
        if (res < 0.01) break;
        vec2 f = fract(p.xz);
        vec2 tb = mix(f, 1.0 - f, dirStep) * inv.xz;
        t += clamp(min(d, min(tb.x, tb.y) + 0.002), 0.008, 0.45);
        if (t > 7.0) break;
    }
    return clamp(res, 0.0, 1.0);
}

float calcAO(vec3 p, vec3 n) {
    float o = 0.0, sc = 1.0;
    for (int i = 0; i < 5; i++) {
        float h = 0.015 + 0.075 * float(i);
        o += (h - map(p + n * h).x) * sc;
        sc *= 0.72;
    }
    return clamp(1.0 - 2.4 * o, 0.0, 1.0);
}

// ---------------------------------------------------------------------------
// Environment (night sky with neon-lit horizon & key light halo)
// ---------------------------------------------------------------------------
const vec3 L1COL = vec3(0.80, 0.88, 1.00) * 1.6;   // cool key (moon / sky panel)
const vec3 L2COL = vec3(1.00, 0.62, 0.36) * 0.55;  // warm fill
vec3 env(vec3 rd) {
    float y = rd.y;
    float yc = max(y, 0.0);
    vec3 horizon = mix(g_pal1, g_pal0, 0.55) * 0.045;
    vec3 c = mix(horizon, vec3(0.003, 0.004, 0.011), smoothstep(0.0, 0.35, yc));
    // layered neon city glow: tight hot band, mid haze, broad upward gradient
    c += g_pal1 * 0.05 * exp(-yc * 30.0);
    c += mix(g_pal1, g_pal0, 0.35) * 0.045 * exp(-yc * 9.0);
    c += mix(g_pal0, vec3(1.0, 0.55, 0.35), 0.35) * 0.018 * exp(-yc * 3.0);
    float sk = 0.5 + 0.5 * sin(rd.x * 37.0 + 3.0 * sin(rd.z * 23.0)) * sin(rd.z * 31.0 - rd.x * 11.0);
    c += mix(g_pal0, g_pal2, sk) * 0.012 * exp(-yc * 45.0) * sk;   // far-off light clusters
    // night sky lit by the city + overhead light-panel grid (gives metals a sheen)
    c += vec3(0.012, 0.015, 0.024) * smoothstep(-0.05, 0.3, y);
    vec2 pg = rd.xz / max(y, 0.05);
    vec2 pgf = abs(fract(pg * 0.6) - 0.5);
    float panel = smoothstep(0.42, 0.47, max(pgf.x, pgf.y));
    c += vec3(0.11, 0.13, 0.17) * smoothstep(0.55, 0.9, y) * (0.15 + 0.85 * panel);
    // faint neon-lit cloud deck
    float cl = 0.5 + 0.5 * sin(rd.x * 5.0 + 2.0 * sin(rd.z * 3.0)) * sin(rd.z * 4.0 + rd.x * 2.0);
    c += mix(g_pal0, g_pal1, cl) * 0.025 * smoothstep(0.02, 0.25, y) * smoothstep(0.9, 0.3, y) * cl;
    if (y < 0.0) c *= mix(1.0, 0.25, smoothstep(0.0, -0.3, y));   // haze continues below the horizon
    float k = max(dot(rd, g_L1), 0.0);
    c += L1COL * (pow(k, 350.0) * 1.5 * g_envSun + pow(k, 24.0) * 0.04);
    return c;
}

// ---------------------------------------------------------------------------
// Multi-scale (quadtree) recursive Truchet PCB pattern
// ---------------------------------------------------------------------------
// Quadtree leaf level at a point (same decisions as pcbPattern)
float leafLevel(vec2 p, float base, float seed, float fp) {
    vec2 q = p / base;
    float s = base, lvl = 0.0;
    vec2 id = floor(q);
    for (int i = 0; i < 3; i++) {
        float h = hash21(id + seed + float(i) * 17.31);
        float prob = 0.62 * clamp(g_rec - float(i), 0.0, 1.0);
        if (h >= prob || s * 0.07 < fp) break;
        q *= 2.0; s *= 0.5; lvl += 1.0;
        id = floor(q);
    }
    return lvl;
}

struct Pcb { float trace; float groove; float via; float hole; float pulse; float lvl; float cu; float bay; float frame; float h; };

Pcb pcbPattern(vec2 p, float base, float seed, float fp, float bays) {
    Pcb r;
    r.trace = 0.0; r.groove = 0.0; r.via = 0.0; r.hole = 0.0; r.pulse = 0.0;
    r.lvl = 0.0; r.cu = 0.0; r.bay = 0.0; r.frame = 0.0; r.h = 0.0;
    vec2 q = p / base;
    float s = base;
    vec2 id = floor(q);
    vec2 f = q - id - 0.5;
    for (int i = 0; i < 3; i++) {
        float h = hash21(id + seed + float(i) * 17.31);
        float prob = 0.62 * clamp(g_rec - float(i), 0.0, 1.0);
        if (h >= prob || s * 0.07 < fp) break;       // stop below pixel footprint (AA)
        q *= 2.0; s *= 0.5; r.lvl += 1.0;
        id = floor(q); f = q - id - 0.5;
    }
    float fpl = max(fp / s, 1e-4);
    float h2 = hash21(id * 1.37 + seed * 1.91 + r.lvl * 5.1);
    float h3 = fract(h2 * 47.31);
    float h4 = fract(h2 * 113.7);
    r.h = h2;
    r.cu = step(0.5, h4) * step(r.lvl, 0.5);   // coarse power buses: copper
    float tw = 0.075 + 0.03 * step(r.lvl, 0.5);  // coarse buses slightly wider
    vec2 g = f;
    if (h2 < 0.5) g.x = -g.x;
    float dT = 1e3, sp = 0.0;
    if (bays > 0.5 && h3 > 0.58 && r.lvl >= 1.0) {
        float bx = max(abs(f.x), abs(f.y)) - 0.34;
        r.bay = smoothstep(fpl, -fpl, bx);
        r.frame = smoothstep(fpl, -fpl, abs(bx - 0.05) - 0.035);
    } else if (h3 < 0.74) {
        vec2 a = g - 0.5, b = g + 0.5;
        float da = abs(length(a) - 0.5), db = abs(length(b) - 0.5);
        if (da < db) { dT = da; sp = atan(-a.y, -a.x + 1e-7) / (0.5 * PI); }
        else         { dT = db; sp = 1.0 + atan(b.y, b.x + 1e-7) / (0.5 * PI); }
    } else {
        // straight bus through the tile with a centre via (PCB 'T' / crossing)
        float dh = abs(g.y), dv = abs(g.x);
        if (h3 < 0.87) { dT = dh; sp = g.x + 0.5; } else { dT = min(dh, dv); sp = (dh < dv) ? g.x + 0.5 : g.y + 1.5; }
        float cv = length(f);
        r.via = max(r.via, smoothstep(0.15 + fpl, 0.15 - fpl, cv));
        r.hole = max(r.hole, smoothstep(0.065 + fpl, 0.065 - fpl, cv));
    }
    // Scale-boundary terminations: where the neighbour tile has a different
    // level the trace stops on a via pad inside this tile (no broken seams).
    if (dT < 1e2 && r.bay < 0.5) {
        vec2 cc = (id + 0.5) * s;
        for (int e = 0; e < 4; e++) {
            vec2 dir = (e == 0) ? vec2(1.0, 0.0) : ((e == 1) ? vec2(-1.0, 0.0) : ((e == 2) ? vec2(0.0, 1.0) : vec2(0.0, -1.0)));
            bool usesEdge = (h3 < 0.74) || (h3 >= 0.87) || (abs(dir.x) > 0.5);
            if (!usesEdge) continue;
            float nl = leafLevel(cc + dir * s * 0.52, base, seed, fp);
            if (nl != r.lvl) {
                vec2 pc = dir * 0.33;
                float dpad = length(f - pc);
                float along = dot(f, dir);
                if (along > 0.33 && abs(dot(f, vec2(-dir.y, dir.x))) < 0.2) dT = 1e3;   // cut stub
                r.via = max(r.via, smoothstep(0.145 + fpl, 0.145 - fpl, dpad));
                r.hole = max(r.hole, smoothstep(0.06 + fpl, 0.06 - fpl, dpad));
            }
        }
    }
    r.trace = smoothstep(tw + fpl, tw - fpl, dT);
    r.groove = smoothstep(tw + 0.07 + fpl, tw + 0.07 - fpl, dT) - r.trace;
    float core = smoothstep(tw * 0.55 + fpl, 0.0, dT);
    // corner vias: world-keyed so neighbours agree; coarse traces land on them
    vec2 cn = abs(f) - 0.5;
    float dv2 = length(cn);
    vec2 key = (id + step(0.0, f)) * s;
    if (hash21(floor(key * 64.0 + 0.5) + seed) < 0.5) {
        r.via = max(r.via, smoothstep(0.17 + fpl, 0.17 - fpl, dv2));
        r.hole = max(r.hole, smoothstep(0.07 + fpl, 0.07 - fpl, dv2));
    }
    // micro data pulses riding the traces
    float dir = (h4 < 0.5) ? 1.0 : -1.0;
    float x = fract(sp * 0.5 * dir - g_time * (0.35 + 0.2 * r.lvl) + h2 * 7.0);
    float pl = smoothstep(0.70, 0.99, x) * smoothstep(1.0, 0.985, x);
    r.pulse = core * pl * pl * step(bays > 0.5 ? 0.85 : 0.45, fract(h2 * 7.7)) * (1.0 + 1.5 * g_hFlash);
    // fade sub-pixel detail toward its average (anti-aliasing)
    float fade = smoothstep(0.3, 0.08, fpl);
    r.trace *= fade; r.groove *= fade; r.via *= fade; r.hole *= fade; r.pulse *= fade;
    return r;
}

// ---------------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------------
struct Surf { int mA; int mB; float mixB; float rough; vec3 emit; float occl; };

Surf deckSurf(vec3 p, float fp) {
    Surf s;
    vec2 dcol = floor(p.xz);
    bool plaza = plazaAt(dcol) > 0.5;
    Pcb c = plaza ? pcbPattern(p.xz + 0.25, 0.5, 9.1 + hash21(dcol) * 30.0, fp, 0.0)
                  : pcbPattern(p.xz + 0.5, 1.0, 3.7, fp, 0.0);
    // conduit landing pads at column centres
    float dp = length(fract(p.xz) - 0.5);
    float fpw = max(fp, 1e-4);
    float pad = smoothstep(0.125 + fpw, 0.125 - fpw, dp);
    float padHole = smoothstep(0.07 + fpw, 0.07 - fpw, dp);
    if (plaza) {   // larger floor via where the plaza's dive pipes land
        pad = smoothstep(0.17 + fpw, 0.17 - fpw, dp);
        padHole = smoothstep(0.075 + fpw, 0.075 - fpw, dp) * 0.0;
    }
    float metal = max(max(c.trace, c.via), pad);
    float frame = 0.0;
    if (plaza) {
        float bx = max(abs(fract(p.x) - 0.5), abs(fract(p.z) - 0.5));
        frame = smoothstep(0.012 + fp, 0.012 - fp, abs(bx - 0.44));
    }
    s.mA = M_GRAPHITE;
    s.mB = (c.cu > 0.5 && c.via < 0.5 && pad < 0.5) ? M_COPPER : M_GOLD;
    s.mixB = metal * (1.0 - max(c.hole, padHole) * 0.9);
    if (frame > 0.0) { s.mB = M_BRASS; s.mixB = max(s.mixB, frame); }
    // brushed substrate variation
    float br = 0.5 + 0.5 * sin(p.x * 90.0 + 3.0 * sin(p.z * 3.0));
    s.rough = mix(0.18 + 0.06 * br * smoothstep(0.02, 0.005, fp), 0.3, metal);
    s.occl = 1.0 - 0.6 * c.groove - 0.9 * max(c.hole, padHole);
    vec3 pc = mix(g_pal0, g_pal1, step(0.5, fract(c.h * 3.3)));
    s.emit = pc * c.pulse * 2.6 * u_glow;
    s.emit += g_pal2 * max(c.hole, padHole) * 0.04 * u_glow;
    // AUDIO_HOOK consumers
    s.emit += palette3(c.h) * c.trace * g_hRec * (c.lvl / 3.0) * 0.6 * u_glow;
    float sp = step(0.985, hash21(floor(p.xz * 60.0) + floor(iTime * 18.0)));
    s.emit += vec3(1.0, 0.95, 0.85) * sp * c.trace * g_hSparkle * 2.0;
    return s;
}

Surf towerSurf(vec3 p, vec3 n, float part, float fp) {
    Surf s;
    vec2 col = floor(p.xz);
    vec3 q = vec3(p.x - col.x - 0.5, p.y, p.z - col.y - 0.5);
    Tower T = towerAt(col);
    float seed = hash21(col + 11.0) * 50.0;
    bool vert = abs(n.y) < 0.5;
    bool xFace = abs(n.x) > abs(n.z);
    vec2 fuv = vert ? vec2(xFace ? q.z : q.x, p.y) : q.xz;
    float fseed = seed + (vert ? (xFace ? 7.0 : 13.0) * sign(xFace ? n.x : n.z) : 21.0);
    s.mA = M_GRAPHITE; s.mB = M_GOLD; s.mixB = 0.0; s.rough = 0.3; s.emit = vec3(0.0); s.occl = 1.0;

    if (part > 5.5) {                       // conduit socket
        s.mA = M_BRASS; s.mB = M_GOLD; s.mixB = 0.5; s.rough = 0.16;
        return s;
    }
    if (part > 4.5) {                       // antenna
        s.mA = M_TITANIUM; s.rough = 0.2;
        return s;
    }
    float wTier = (part < 1.5) ? T.w1 : ((part < 3.5) ? T.w2 : T.w3);
    float edgeD = wTier - max(abs(q.x), abs(q.z));
    if (!vert && n.y > 0.5) {
        // setback ledge / roof: recursive pad field + brass rim
        Pcb c = pcbPattern(q.xz + 7.3 * col, (part > 3.5) ? 0.16 : 0.22, fseed, fp, 0.0);
        s.mA = (part > 3.5) ? M_TITANIUM : M_GRAPHITE;
        s.mB = (c.cu > 0.5) ? M_COPPER : M_GOLD;
        s.mixB = max(c.trace, c.via) * (1.0 - 0.9 * c.hole);
        float rim = smoothstep(0.035 + fp, 0.035 - fp, edgeD);
        if (rim > 0.0) { s.mB = M_BRASS; s.mixB = max(s.mixB, rim); }
        s.rough = mix((part > 3.5) ? 0.58 : 0.3, (part > 3.5) ? 0.3 : 0.16, s.mixB);   // brushed crown roofs
        s.occl = (1.0 - 0.5 * c.groove) * ((part > 3.5) ? 0.42 : 1.0);   // tame titanium roofs vs the zenith panels
        s.emit = mix(g_pal0, g_pal1, step(0.5, c.h)) * c.pulse * 2.2 * u_glow;
        s.emit += g_pal2 * c.hole * 0.25 * u_glow;
        return s;
    }
    if (part < 1.5) {
        // IC package body: graphite, gold lead-frame line, laser-etched die ring
        s.mA = M_GRAPHITE; s.rough = 0.38;
        float lf = smoothstep(0.012 + fp, 0.012 - fp, abs(p.y - 0.085));
        float die = smoothstep(0.008 + fp, 0.008 - fp, abs(max(abs(fuv.x), abs(p.y - T.y1 * 0.55) * 1.2) - 0.22));
        s.mB = M_GOLD; s.mixB = max(lf, die * 0.8);
        float led = smoothstep(0.02 + fp, 0.02 - fp, length(vec2(abs(fuv.x) - 0.33, p.y - T.y1 + 0.12)));
        s.emit = g_pal2 * led * 1.5 * u_glow * (0.6 + 0.4 * sin(iTime * 2.3 + seed));
        return s;
    }
    if (part > 2.5 && part < 3.5) {
        // cooling fins: brushed steel
        s.mA = M_STEEL; s.mB = M_ALUMINUM; s.mixB = 0.35; s.rough = 0.32;
        return s;
    }
    if (part < 2.5 && T.fins > 0.5 && xFace && abs(q.z) < T.w2 - 0.03 && abs(p.y - (T.y1 + T.y2) * 0.5) < (T.y2 - T.y1) * 0.5 - 0.05) {
        // hot slot between fins
        s.mA = M_GRAPHITE; s.rough = 0.4;
        float hy = 0.5 + 0.5 * sin(p.y * 6.0 - iTime * 0.8 + seed);
        s.emit = mix(g_pal1, g_pal0, 0.5) * (0.02 + 0.08 * hy) * u_glow * (1.0 + g_hTower);
        return s;
    }
    // shaft / crown facades: quadtree logic bays + gold traces + vias
    bool crown = part > 3.5;
    Pcb c = pcbPattern(fuv + vec2(seed, 0.0), crown ? 0.14 : 0.24, fseed, fp, 1.0);
    s.mA = crown ? ((T.r2 > 0.5) ? M_TITANIUM : M_ALUMINUM) : M_STEEL;
    s.mB = (c.cu > 0.5) ? M_COPPER : M_GOLD;
    s.mixB = max(max(c.trace, c.via), c.frame) * (1.0 - 0.9 * c.hole);
    if (c.frame > 0.0) s.mB = M_BRASS;
    s.rough = mix(crown ? 0.2 : 0.26, 0.15, s.mixB);
    s.occl = 1.0 - 0.5 * c.groove;
    // band of trim at the top of each tier
    float topY = crown ? T.H : T.y2;
    float trim = smoothstep(0.03 + fp, 0.03 - fp, abs(p.y - topY + 0.05));
    if (trim > 0.0) { s.mB = M_GOLD; s.mixB = max(s.mixB, trim); }
    // logic bays: dark glass with switching palette light, lit from below
    if (c.bay > 0.0) {
        float on = step(0.5, hash21(vec2(c.h * 91.0, floor(iTime * 0.21 + c.h * 13.0))));
        vec3 bc = (T.r > 0.5) ? g_pal0 : g_pal1;
        bc = mix(bc, g_pal2, step(0.85, c.h));
        float grad = 0.55 + 0.45 * smoothstep(0.0, 1.0, fract(c.h * 5.0 + 0.3));
        float scan = 0.85 + 0.15 * sin(p.y * 260.0 * smoothstep(0.02, 0.003, fp));
        s.emit += bc * c.bay * (0.02 + 0.6 * on * grad * scan) * u_glow * (1.0 + g_hTower);
        s.mA = M_GRAPHITE; s.rough = mix(s.rough, 0.06, c.bay);
    }
    s.emit += ((T.r > 0.5) ? g_pal0 : g_pal1) * c.pulse * 1.2 * u_glow;
    return s;
}

Surf getSurfRaw(vec3 p, vec3 n, float mat, float id, float sArc, float phi, float part, float fp) {
    Surf s;
    s.mA = M_TITANIUM; s.mB = M_ALUMINUM; s.mixB = 0.0; s.rough = 0.28; s.emit = vec3(0.0); s.occl = 1.0;
    if (mat == MAT_DECK) return deckSurf(p, fp);
    if (mat == MAT_TOWER) return towerSurf(p, n, part, fp);
    if (mat == MAT_TUBE) {
        s.mA = (fract(id * 7.0) < 0.5) ? M_TITANIUM : M_ALUMINUM;
        s.mB = M_GRAPHITE; s.mixB = 0.0; s.rough = 0.36;
        // recessed neon data channels on both sides of the pipe
        float ad = abs(abs(phi) - 0.5 * PI);
        float fpa = clamp(fp / g_R, 0.002, 0.5);
        float chan = smoothstep(0.17 + fpa, 0.17 - fpa, ad);
        float lip = smoothstep(0.30 + fpa, 0.30 - fpa, ad) - chan;
        s.occl = 1.0 - 0.8 * lip;
        s.mixB = lip;
        s.emit = conduitEmission(p) * chan * u_glow;
        return s;
    }
    if (mat == MAT_COLLAR) {
        float e = min(sArc, 1.0 - sArc) * 0.785;
        float groove = smoothstep(0.006, 0.002, abs(e - 0.02));
        s.mA = M_GOLD; s.mB = M_BRASS; s.mixB = groove; s.rough = 0.13;
        s.occl = 1.0 - 0.6 * groove;
        return s;
    }
    if (mat == MAT_CAP) {
        // sArc carries the cap style
        if (sArc < 0.40)      { s.mA = M_GOLD; s.mB = M_COPPER; s.mixB = 0.2; }
        else if (sArc < 0.62) { s.mA = M_COPPER; s.mB = M_BRASS; s.mixB = 0.3; }
        else if (sArc < 0.84) { s.mA = M_BRASS; s.mB = M_GOLD; s.mixB = 0.4; }
        else if (sArc < 0.9)  { s.mA = M_ALUMINUM; s.mB = M_GOLD; s.mixB = 0.25; }
        else                  { s.mA = M_GOLD; s.mB = M_BRASS; s.mixB = 0.5; }   // plaza stub end caps
        s.rough = 0.14;
        return s;
    }
    if (mat == MAT_PIN) { s.mA = M_GOLD; s.rough = 0.14; return s; }
    if (mat == MAT_LED) { s.mA = M_GRAPHITE; s.rough = 0.05; s.emit = ledColor(id) * 1.1 * u_glow; return s; }
    // beacon
    float blink = 0.35 + 0.65 * pow(0.5 + 0.5 * sin(iTime * 1.3 + id * 40.0), 6.0);
    s.mA = M_GRAPHITE; s.emit = mix(g_pal2, vec3(1.0), 0.3) * (2.5 * blink + 3.0 * g_hBeacon) * u_glow;
    return s;
}

// Distance-based roughness widening (Toksvig-style): sub-pixel geometry and
// sharp rims get a broader lobe as the pixel footprint grows -> no fireflies.
Surf getSurf(vec3 p, vec3 n, float mat, float id, float sArc, float phi, float part, float fp) {
    Surf s = getSurfRaw(p, n, mat, id, sArc, phi, part, fp);
    bool thin = (mat == MAT_TOWER && part > 1.5 && part < 3.5) || mat == MAT_CAP || mat == MAT_COLLAR || mat == MAT_PIN;
    float k = thin ? 22.0 : 6.0;
    float w = fp * k;
    g_specWiden = min(w * w, 0.3);     // variance added to the specular lobe only
    return s;
}
// Soften fin normals toward the shaft's face normal as fins go sub-pixel
vec3 filterNormal(vec3 p, vec3 n, float mat, float part, float fp) {
    if (mat == MAT_TOWER && part > 1.5 && part < 3.5) {
        float qx = p.x - floor(p.x) - 0.5;
        vec3 nf = vec3(sign(qx), 0.0, 0.0);
        // fin edges are 0.004 round: once that is sub-pixel, flatten toward the face
        if (abs(n.y) < 0.7 && abs(qx) > 0.25) n = normalize(mix(n, nf, 0.85 * smoothstep(0.0006, 0.004, fp)));
    }
    return n;
}

// GGX normal distribution * geometry (Schlick-Smith), scalar
float ggxSpec(float NoH, float NoL, float NoV, float a) {
    float a2 = a * a;
    float dd = NoH * NoH * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * dd * dd);
    float k = a * 0.5;
    float G = (NoL / (NoL * (1.0 - k) + k)) * (NoV / (NoV * (1.0 - k) + k));
    return D * G / max(4.0 * NoL * NoV, 1e-3);
}

// Metal shading: energy from dual-lobe GGX + reflections, mapped through the
// metal's gradient ramp, tinted by what it reflects.
vec3 shadeSurf(Surf s, vec3 p, vec3 n, vec3 v, vec3 reflRad, float sh, float ao) {
    vec3 L2 = normalize(vec3(-0.6, 0.35, 0.7));
    float NoV = max(dot(n, v), 1e-3);
    float rs = sqrt(s.rough * s.rough + g_specWiden);
    float a = max(rs * rs, 0.003);
    vec3 F0 = mix(metalRamp(s.mA, 0.2), metalRamp(s.mB, 0.2), s.mixB);
    float Fv = pow(1.0 - NoV, 5.0);
    float F = mix(lum(F0), 1.0, Fv);

    vec3 H1 = normalize(g_L1 + v);
    float NoL1 = max(dot(n, g_L1), 0.0);
    float w2 = 0.28 * (1.0 - smoothstep(0.2, 0.5, s.rough));   // crisp lobe only on polished metal
    float sp1 = ((1.0 - w2) * ggxSpec(max(dot(n, H1), 0.0), NoL1, NoV, a) + w2 * ggxSpec(max(dot(n, H1), 0.0), NoL1, NoV, max(0.3 * s.rough * s.rough + g_specWiden, 0.003))) * NoL1;
    vec3 H2 = normalize(L2 + v);
    float NoL2 = max(dot(n, L2), 0.0);
    float sp2 = ggxSpec(max(dot(n, H2), 0.0), NoL2, NoV, a) * NoL2;

    // neon up-bounce from the glowing deck (coloured, strongest low down)
    vec3 bounce = mix(g_pal0, g_pal1, 0.5 + 0.5 * sin(p.x * 0.3 + p.z * 0.2)) * 0.07 * exp(-p.y * 0.9) * (0.6 - 0.4 * n.y) * (1.0 + 0.8 * g_hGlow) * u_glow;
    vec3 lightC = L1COL * sp1 * sh * 0.5 + L2COL * sp2 * 0.5;
    vec3 refl = (reflRad + bounce) * ao * F;
    float sheen = clamp(u_metalSheen, 0.0, 2.0);
    float diffuseLift = (0.30 * NoL1 * sh + 0.08 * NoL2 + 0.05 * (0.5 + 0.5 * n.y)) * (0.25 + 1.5 * s.rough);
    float eSpec = lum(lightC) + lum(refl);
    float E = sheen * eSpec + diffuseLift + 0.015 * ao;
    E *= s.occl;
    vec3 tone = mix(metalTone(s.mA, E), metalTone(s.mB, E), s.mixB);
    // chroma of incoming light (neon reflections tint the metal)
    vec3 inc = lightC + refl + vec3(diffuseLift);
    vec3 tint = inc / max(lum(inc), 1e-4);
    tone *= mix(vec3(1.0), clamp(tint, 0.0, 3.0), 0.4);
    return tone + s.emit;
}

// ---------------------------------------------------------------------------
void main() {
    vec2 uv = (gl_FragCoord.xy - 0.5 * iResolution.xy) / iResolution.y;

    // ---- audio: once per pixel, never inside map()
    Audio A = getAudio();
    float react = clamp(u_audioReact, 0.0, 2.0);
    // Trip Intensity: 0 = subtle/calm (35%), 1 = designed look, 2 = punchy (165%)
    float Tg = 0.35 + 0.65 * clamp(u_trip, 0.0, 2.0);
    // beat: enveloped effective bass (falls back to mids when bass is pinned)
    float thr = clamp(u_beatThreshold, 0.05, 0.95);
    float bx = beatAge(A.LbEff, thr, 0.30);
    // "snap": only the fresh top of the envelope, not a sustained loud passage
    float snap = smoothstep(0.55, 0.95, bx) * smoothstep(0.0, 0.12, 1.0 - bx) * min(react, 1.0);

    // === AUDIO HOOKS BLOCK (Stage 3: wired; every hook is 0 in silence) ===
    float hook_pulseSpeedBoost = A.bass * 0.75 * Tg;         // AUDIO_HOOK: pulseSpeedBoost - fades in a 2.5x faster data-pulse train on conduits (no clock rescale = no jitter), 0..1 (bass)
    float hook_pulseFlash      = snap * 0.8 * Tg;            // AUDIO_HOOK: pulseFlash - brightness of all conduit + trace pulses, 0..1 -> +150% (beat)
    float hook_glowLift        = A.mids * 0.55 * Tg;         // AUDIO_HOOK: glowLift - conduit channel base glow, neon haze and up-bounce, 0..1 -> +80% (mids)
    float hook_traceSparkle    = A.treb * 0.8 * Tg;          // AUDIO_HOOK: traceSparkle - white glints flickering on deck traces, 0..1 (treble)
    float hook_towerGlow       = A.mids * 0.6 * Tg;          // AUDIO_HOOK: towerGlow - logic bays + fin hot-slots brightness, 0..1 -> +100% (mids)
    float hook_camBreath       = A.bass * A.bass * 0.6 * Tg; // AUDIO_HOOK: camBreath - lens zoom breath (FOV only, path untouched), 0..1 -> +7% zoom (bass)
    float hook_hueShift        = snap * 0.45 * Tg;           // AUDIO_HOOK: hueShift - palette hue rotation, 0..1 -> +0.15 turn (beat)
    float hook_recursionPulse  = A.treb * 0.6 * Tg;          // AUDIO_HOOK: recursionPulse - lights deck traces by recursion depth (finest brightest), 0..1 (treble)
    float hook_beaconFlash     = snap * Tg;                  // AUDIO_HOOK: beaconFlash - rooftop beacons + via-cap LEDs flash, 0..1 -> +200% (beat)
    // === END AUDIO HOOKS BLOCK ===

    g_hBoost = clamp(hook_pulseSpeedBoost, 0.0, 1.0);
    g_hFlash = clamp(hook_pulseFlash, 0.0, 1.0);
    g_hGlow = clamp(hook_glowLift, 0.0, 1.0);
    g_hSparkle = clamp(hook_traceSparkle, 0.0, 1.0);
    g_hTower = clamp(hook_towerGlow, 0.0, 1.0);
    g_hRec = clamp(hook_recursionPulse, 0.0, 1.0);
    g_hBeacon = clamp(hook_beaconFlash, 0.0, 1.0);

    // --- Per-frame values ---
    g_time = u_pulsePhase;
    g_rec = clamp(u_recursion, 0.0, 3.0);
    float hue = TAU * (u_hueCyclePhase * 0.02 + 0.15 * clamp(hook_hueShift, 0.0, 1.0));
    g_pal0 = max(hueRot(u_primaryColor, hue), 0.0);
    g_pal1 = max(hueRot(u_secondaryColor, hue), 0.0);
    g_pal2 = max(hueRot(u_accentColor, hue), 0.0);
    g_L1 = normalize(vec3(0.55, 0.62, -0.45));

    // --- Camera: glide down a tower-free avenue; angle blends skyline -> overhead ---
    float ang = clamp(u_camAngle, 0.0, 1.0);
    float aS = smoothstep(0.0, 1.0, ang);
    float hgt = clamp(u_camHeight, 0.5, 2.0);
    float T = 0.45 * u_camPhase;
    float cx = T;
    float cz = corridorZ(cx) + 0.35 * sin(T * 0.29);
    float lowY = SLAB_TOP + 0.5 * hgt;
    float highY = SLAB_TOP + 7.5 * hgt;
    float camY = max(mix(lowY, highY, aS) + 0.05 * sin(iTime * 0.37), SLAB_TOP + 0.3);
    vec3 ro = vec3(cx, camY, cz);
    float dcz = 2.2 * 0.06 * cos(cx * 0.06) + 1.1 * 0.023 * cos(cx * 0.023 + 1.3);
    vec2 head = normalize(vec2(1.0, dcz));
    float yaw = 0.42 * sin(T * 0.11 + 0.6) * (1.0 - 0.5 * ang);
    head = vec2(head.x * cos(yaw) - head.y * sin(yaw), head.x * sin(yaw) + head.y * cos(yaw));
    float pitch = mix(-0.07, -1.40, ang);
    vec3 fw = normalize(vec3(head.x * cos(pitch), sin(pitch), head.y * cos(pitch)));
    vec3 rt = normalize(cross(fw, vec3(0.0, 1.0, 0.0)));
    vec3 up = cross(rt, fw);
    float roll = 0.035 * sin(T * 0.17);
    vec3 rtR = rt * cos(roll) + up * sin(roll);
    vec3 upR = up * cos(roll) - rt * sin(roll);
    float focal = 1.35 * (1.0 + 0.07 * clamp(hook_camBreath, 0.0, 1.0));
    vec3 rd = normalize(uv.x * rtR + uv.y * upR + focal * fw);

    // --- Primary ray ---
    float pixel = 1.2 / (iResolution.y * focal);
    int maxSteps = clamp(u_maxSteps, 32, STEP_CAP);
    vec3 glow;
    bool hit;
    float t = march(ro, rd, maxSteps, pixel, glow, hit);
    vec3 skyC = env(rd);
    vec3 col = skyC;

    // Surface query in uniform control flow so the screen-space normal
    // derivative below is well defined.
    vec3 p = ro + rd * t;
    float mat = MAT_DECK, id = 0.0, sA = 0.0, phi = 0.0, part = 0.0;
    vec3 n = vec3(0.0, 1.0, 0.0);
    if (hit) {
        vec2 m = map(p);
        mat = m.y;
        id = g_id; sA = g_s; phi = g_phi; part = g_part;
        n = calcNormal(p, max(0.0006, pixel * t * 0.5));
    }
    // Geometric specular AA (Kaplanyan/Toksvig-style): normal variance across
    // the pixel quad widens the lobe, so sub-pixel fin and rim edges can't sparkle.
    vec3 dn = fwidth(n);
    float nVar = min(dot(dn, dn) * 0.5, 0.35);

    if (hit) {
        vec3 v = -rd;
        float fp = pixel * t / max(abs(dot(n, v)), 0.2);
        // sub-pixel fin side faces seen edge-on: fade their energy (coverage-style)
        float qxF = p.x - floor(p.x) - 0.5;
        float finSide = (mat == MAT_TOWER && part > 1.5 && part < 3.5 && abs(n.z) > 0.3 && abs(qxF) > 0.25)
                      ? smoothstep(0.0006, 0.004, fp) : 0.0;
        n = filterNormal(p, n, mat, part, fp);
        Surf s = getSurf(p, n, mat, id, sA, phi, part, fp);
        s.occl *= 1.0 - 0.7 * finSide;
        g_specWiden = min(g_specWiden + nVar, 0.45);
        vec3 pos = p + n * 0.003;
        float sh = softShadow(pos, g_L1, 10.0);
        float ao = calcAO(p, n);

        // glossy reflection bounce
        vec3 r = reflect(rd, n);
        bool thinPart = (mat == MAT_TOWER && part > 2.5 && part < 3.5);
        float primWiden = g_specWiden;
        float rEff = sqrt(s.rough * s.rough + g_specWiden);
        g_envSun = thinPart ? 0.0 : 1.0 - smoothstep(0.12, 0.35, rEff);
        vec3 reflRad = env(r);
        if (s.rough < 0.42 && !thinPart) {
            vec3 rGlow; bool rHit;
            float rt2 = march(pos + n * 0.004, r, REFL_STEPS, pixel * 3.0, rGlow, rHit);
            if (rHit) {
                vec3 rp = pos + r * rt2;
                vec2 rm = map(rp);
                float rid = g_id, rsA = g_s, rphi = g_phi, rpart = g_part;
                vec3 rn = calcNormal(rp, 0.002);
                float rfp = pixel * 3.0 * (t + rt2);
                rn = filterNormal(rp, rn, rm.y, rpart, rfp);
                Surf rs = getSurf(rp, rn, rm.y, rid, rsA, rphi, rpart, rfp);
                vec3 rc = shadeSurf(rs, rp, rn, -r, env(reflect(r, rn)), 1.0, 1.0);
                float rf = 1.0 - exp(-rt2 * 0.045 * u_fog);
                reflRad = mix(rc, env(r) * 0.6, clamp(rf, 0.0, 1.0));
            }
            reflRad += rGlow * u_glow * 0.3;
            reflRad = mix(reflRad, env(r), smoothstep(0.1, 0.42, s.rough) * 0.7);
        }
        g_specWiden = primWiden;
        g_envSun = 1.0;
        col = shadeSurf(s, p, n, v, reflRad, sh, ao);

        // height fog toward the neon horizon haze
        float fd = 0.035 * u_fog;
        float fogAmt = 1.0 - exp(-fd * t * exp(-0.3 * min(ro.y, p.y)) * (0.4 + 0.6 * exp(-0.25 * abs(ro.y - p.y))));
        vec3 fogC = mix(env(normalize(vec3(rd.x, max(rd.y, 0.0) * 0.3 + 0.004, rd.z))), mix(g_pal0, g_pal1, 0.5) * 0.04, 0.3);
        // distance haze layer: far towers dissolve into the glowing horizon
        float farH = smoothstep(14.0, MAX_DIST, t) * exp(-0.12 * max(p.y - 0.5, 0.0)) * clamp(u_fog, 0.0, 1.5) / 1.5;
        fogAmt = max(fogAmt, farH * 0.95);
        // upward city glow on low, far geometry
        col += mix(g_pal1, g_pal0, 0.4) * 0.03 * smoothstep(8.0, 40.0, t) * exp(-0.5 * p.y) * u_fog;
        col = mix(col, fogC, clamp(fogAmt, 0.0, 1.0));
    }

    // step-length-weighted neon haze from conduits and LEDs
    // (audio-driven pulse boost/flash brighten the conduits themselves but are damped
    //  in the volumetric haze, so loud passages stay coloured instead of milky)
    float hazeAudio = (1.0 + 0.5 * g_hGlow) / (1.0 + 0.9 * (g_hBoost + g_hFlash));
    col += glow * u_glow * 0.45 * hazeAudio * (0.5 + 0.5 * u_fog);

    // Exposure, vignette, ACES, gamma, dither
    col *= 1.25 * u_exposure;
    vec2 q2 = gl_FragCoord.xy / iResolution.xy;
    col *= 0.55 + 0.45 * pow(16.0 * q2.x * q2.y * (1.0 - q2.x) * (1.0 - q2.y), 0.22);
    col = max(col, 0.0);
    col = col * (2.51 * col + 0.03) / (col * (2.43 * col + 0.59) + 0.14);
    col = pow(clamp(col, 0.0, 1.0), vec3(1.0 / 2.2));
    col += (hash21(gl_FragCoord.xy + fract(iTime) * 91.0) - 0.5) / 255.0;

    if (u_debugView == 1) {
        vec2 px = gl_FragCoord.xy;
        vec3 m = vec3(0.0);
        m += vec3(1.0, 0.3, 0.2) * meterBar(px, 20.0,  sqrt(iAudioBands.x));   // raw (sqrt to show small values)
        m += vec3(0.3, 1.0, 0.3) * meterBar(px, 38.0,  sqrt(iAudioBands.y));
        m += vec3(0.3, 0.5, 1.0) * meterBar(px, 56.0,  sqrt(iAudioBands.z));
        m += vec3(1.0, 0.3, 0.2) * meterBar(px, 92.0,  A.Lb);                  // conditioned
        m += vec3(0.3, 1.0, 0.3) * meterBar(px, 110.0, A.Lm);
        m += vec3(0.3, 0.5, 1.0) * meterBar(px, 128.0, A.Lt);
        m += vec3(1.0, 1.0, 0.0) * meterBar(px, 146.0, A.pinned);              // bass stuck
        m += vec3(1.0)           * meterBar(px, 164.0, bx);                    // beat age
        col = max(col * (1.0 - 0.7 * step(px.x, 190.0) * step(px.y, 190.0)), m);
    }
    FragColor = vec4(col, 1.0);
}
