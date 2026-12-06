#version 330 core
out vec4 FragColor;

// ============================================================================
// Tusi Couple (RaymarchVibe) - audio-reactive illusion, STAGE 3 (audio pass)
// ----------------------------------------------------------------------------
// A circle of radius R/2 rolling inside a circle of radius R: every point on
// its rim slides along a straight diameter of the big circle. N dots on N
// lines through the centre, line k at angle k*PI/N, dot k at
//     pos_k = R * cos(phi - k*PI/N) * (cos k*PI/N, sin k*PI/N)
// each only ever moving back and forth, yet together they trace a circle
// rolling around inside the ring. "Reveal" fades in the hidden rolling circle.
// Section numbers: 3.x -> AUDIO_REACTIVITY.md, 9.13 -> SHADER_TECHNIQUES.md,
// everything else -> SHADERS.md.
//   * analytic, stateless motion trails: for a pixel on line k the shader
//     solves when the dot last passed there (acos), so the trail is exact,
//     continuous and costs one acos per nearby line
//   * extra concentric Tusi layers at other radii, speeds and directions;
//     at Trip > 0 their frames turn slowly and rose guides fade in, so the
//     layers braid into spirograph rosettes
//   * gentle pseudo-perspective tilt with per-layer parallax, nebula + stars
//   * kaleidoscope fold, beat shockwave ring with a small refraction push
//   * audio helper: per-band log windows, Audio Sensitivity, stuck-bass
//     fallback to mids, computed ONCE per pixel in main()           (3.2, 3.3)
//   * stateless beat: phase scatter (the circle shatters and reforms),
//     radial shockwave, hue jump                                       (3.4)
//   * Trip Intensity master (0 clean geometry, 2 layered psychedelic) (9.13)
//   * Debug View meters, palette uniforms, hue cycle, exposure, ACES, gamma
// Pixel-size-aware smoothstep everywhere (fwidth computed once in main()).
//
// Never multiply iTime by a speed uniform: the app already advances iTime by
// a control named u_speed if one exists (ShaderEffect.cpp:225-239). This
// shader has its own Roll Speed and does not declare u_speed.
// ============================================================================

uniform vec2 iResolution;
uniform float iTime;
uniform vec4 iAudioBands;      // raw, per frame (transients)
uniform vec4 iAudioBandsAtt;   // snap attack, ~250 ms decay (motion)

// Palette: the first palette control is the Primary; names containing
// "Secondary"/"Accent" become Sync controls (see SHADERS.md 4.3).
uniform vec3 u_primaryColor = vec3(1.0, 0.55, 0.18);   // {"widget":"color", "group":"Colour", "palette":true, "label":"Primary Color"}
uniform vec3 u_secondaryColor = vec3(0.12, 0.55, 1.0); // {"widget":"color", "group":"Colour", "palette":true, "label":"Secondary Color"}
uniform vec3 u_accentColor = vec3(0.95, 0.25, 0.85);   // {"widget":"color", "group":"Colour", "palette":true, "label":"Accent Color"}

uniform float u_trip = 1.0;           // {"widget":"slider", "group":"Audio", "label":"Trip Intensity", "min":0.0, "max":2.0, "smooth":true}
uniform int   u_dots = 12;            // {"widget":"slider", "group":"Shape", "label":"Dots", "min":2, "max":32}
uniform int   u_layers = 2;           // {"widget":"slider", "group":"Shape", "label":"Layers", "min":1, "max":4}
uniform float u_rollSpeed = 1.0;      // {"widget":"slider", "group":"Motion", "label":"Roll Speed", "min":0.0, "max":3.0, "smooth":true, "drivesPhase":"u_rollPhase"}
uniform float u_rollPhase; // written by the app from u_rollSpeed (not a slider)
uniform float u_ringSize = 1.0;       // {"widget":"slider", "group":"Shape", "label":"Ring Size", "min":0.5, "max":1.4, "smooth":true}
uniform float u_reveal = 0.0;         // {"widget":"slider", "group":"Shape", "label":"Reveal (rolling circle)", "min":0.0, "max":1.0, "smooth":true}
uniform float u_glow = 1.0;           // {"widget":"slider", "group":"Look", "label":"Glow", "min":0.0, "max":3.0, "smooth":true}
uniform float u_trailLength = 1.0;    // {"widget":"slider", "group":"Look", "label":"Trail Length", "min":0.0, "max":3.0, "smooth":true}
uniform float u_lineOpacity = 0.5;    // {"widget":"slider", "group":"Look", "label":"Line Opacity", "min":0.0, "max":1.0, "smooth":true}
uniform float u_kaleido = 0.0;        // {"widget":"slider", "group":"Shape", "label":"Kaleidoscope Fold", "min":0.0, "max":1.0, "smooth":true}
uniform float u_kaleidoSegments = 6.0; // {"widget":"slider", "group":"Shape", "label":"Kaleidoscope Segments", "min":2.0, "max":12.0, "step":0.01, "smooth":true}
uniform float u_depth = 1.0;          // {"widget":"slider", "group":"Shape", "label":"Depth / Parallax", "min":0.0, "max":2.0, "smooth":true}
uniform float u_audioReact = 1.0;     // {"widget":"slider", "group":"Audio", "label":"Audio Reactivity", "min":0.0, "max":2.0, "smooth":true}
uniform float u_audioSens = 0.0;      // {"widget":"slider", "group":"Audio", "label":"Audio Sensitivity (octaves)", "min":-3.0, "max":3.0, "smooth":true}
uniform float u_beatThreshold = 0.45; // {"widget":"slider", "group":"Audio", "label":"Beat Threshold (hit level)", "min":0.1, "max":0.9}
uniform float u_pulseIntensity = 1.0; // {"widget":"slider", "group":"Audio", "label":"Pulse Intensity", "min":0.0, "max":3.0, "smooth":true}
uniform float u_exposure = 1.0;       // {"widget":"slider", "group":"Look", "label":"Exposure", "min":0.3, "max":3.0, "smooth":true}
uniform float u_hueCycle = 0.15;      // {"widget":"slider", "group":"Colour", "label":"Hue Cycle Speed", "min":0.0, "max":2.0, "smooth":true, "drivesPhase":"u_hueCyclePhase"}
uniform float u_hueCyclePhase; // written by the app from u_hueCycle (not a slider)
uniform int u_debugView = 0;          // {"widget":"slider", "group":"Debug", "label":"Debug View (0 off, 1 meters)", "min":0, "max":1}

const float PI  = 3.14159265;
const float TAU = 6.2831853;
const int   DOT_CAP = 32;             // loop bounds must be constant; u_dots breaks earlier
const int   LAYER_CAP = 4;
const float BASE_R = 0.34;            // main ring radius in screen-height units

// ---------------------------------------------------------------------------
// Audio helper (paste-ready block, AUDIO_REACTIVITY.md 3.3)
// ---------------------------------------------------------------------------
// Map a band value to 0..1 in a log window [lo, hi]. sens shifts the window
// down by that many octaves (positive = more sensitive).
float bandLevel(float v, float lo, float hi, float sens) {
    float a = log2(lo) - sens;
    float b = log2(hi) - sens;
    return clamp((log2(max(v, 1e-6)) - a) / (b - a), 0.0, 1.0);
}
// Windows measured from real music through the app (AUDIO_REACTIVITY.md 3.2)
const vec2 WIN_BASS = vec2(0.01, 0.5);
const vec2 WIN_MID  = vec2(0.005, 0.5);
const vec2 WIN_TREB = vec2(0.0005, 0.2);

struct Audio {
    float bass, mids, treb, level;   // conditioned 0..1 (x Audio Reactivity)
    float Lb, Lm, Lt, pinned;        // un-scaled levels + stuck-bass amount (for meters)
};

Audio getAudio() {
    Audio A;
    float react = clamp(u_audioReact, 0.0, 2.0);
    float sens = clamp(u_audioSens, -3.0, 3.0);
    // Loud masters pin bass at 1.0: it carries no beat information then, so
    // fall back to mids (pushed up 1.5 octaves to compensate).
    A.pinned = smoothstep(0.85, 0.98, iAudioBandsAtt.x);
    A.Lb = bandLevel(iAudioBandsAtt.x, WIN_BASS.x, WIN_BASS.y, sens);
    A.Lm = bandLevel(iAudioBandsAtt.y, WIN_MID.x,  WIN_MID.y,  sens - 1.5 * A.pinned);
    A.Lt = bandLevel(iAudioBandsAtt.z, WIN_TREB.x, WIN_TREB.y, sens - 0.75 * A.pinned);
    float LtRaw = bandLevel(iAudioBands.z, WIN_TREB.x, WIN_TREB.y, sens - 0.75 * A.pinned);
    float LbEff = mix(A.Lb, A.Lm, A.pinned);
    A.bass  = LbEff * react;
    A.mids  = A.Lm * react;
    A.treb  = max(A.Lt, 0.8 * LtRaw) * react;   // raw treble keeps the sparkle crisp
    A.level = (LbEff + A.Lm + A.Lt) / 3.0 * react;
    return A;
}

// Beat freshness from an enveloped level (AUDIO_REACTIVITY.md 3.4): x = 1 just after a
// hit, falling to 0 as the envelope decays through [thr, thr + span].
float beatAge(float L, float thr, float span) {
    return clamp((L - thr) / span, 0.0, 1.0);
}

float meterBar(vec2 px, float x0, float v) {
    return step(x0, px.x) * step(px.x, x0 + 14.0) *
           step(20.0, px.y) * step(px.y, 20.0 + 160.0 * clamp(v, 0.0, 1.0));
}

// ---------------------------------------------------------------------------
// Utilities
// ---------------------------------------------------------------------------
vec3 hueShift(vec3 c, float a) {
    const vec3 k = vec3(0.57735);
    float ca = cos(a);
    return c * ca + cross(k, c) * sin(a) + k * dot(k, c) * (1.0 - ca);
}
vec3 acesFilm(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}
float hash11(float n) { return fract(sin(n * 12.9898 + 4.1414) * 43758.5453); }
float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i), b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0)), d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float fbm(vec2 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 4; i++) {
        s += a * vnoise(p);
        p = mat2(1.6, 1.2, -1.2, 1.6) * p + 7.3;
        a *= 0.5;
    }
    return s;
}
mat2 rot2(float a) { float c = cos(a), s = sin(a); return mat2(c, s, -s, c); }
// thin anti-aliased stroke: d = distance to the curve, w = half width, px = pixel size
float stroke(float d, float w, float px) { return smoothstep(w + px, w - px, d) ; }

// ---------------------------------------------------------------------------
// Per-frame globals, set once in main()
// ---------------------------------------------------------------------------
float g_px;                    // pixel size in scene units
float g_T, g_Tc;               // trip master
float g_dotR, g_haloR, g_haloI;// dot radius, halo radius, halo strength
float g_trailL, g_trailW;      // trail length (radians of phase), trail half width
float g_spark;                 // treble sparkle amount 0..2
float g_scatter;               // beat phase scatter, radians
float g_lineOp;
float g_N;
vec3  g_colP, g_colS, g_colA;

// One Tusi couple. q is in the layer's own (possibly rotating) frame.
// Returns colour; adds the analytic trail, dots, halos, guide lines, ring,
// and the "Reveal" rolling circle.
vec3 tusiLayer(vec2 q, float R, float phi, float layerId, vec3 cDot, vec3 cTrail, vec3 cLine) {
    vec3 col = vec3(0.0);
    float px = g_px;
    float r = length(q);

    // ---- outer ring: crisp rim + soft inner sheen
    float dr = abs(r - R);
    col += cLine * (stroke(dr, 0.0010, px) * 0.45 + exp(-dr * dr / 6e-5) * 0.07) * (0.3 + g_lineOp);
    float dr2 = abs(r - R * 1.035);                                  // hairline outer ring
    col += cLine * stroke(dr2, 0.0004, px) * 0.18 * (0.3 + g_lineOp);
    col += cLine * 0.012 * smoothstep(R + px, R - 0.02, r) * (0.3 + 0.7 * smoothstep(0.0, R, r));
    if (layerId < 0.5 && abs(r - R * 1.07) < 0.03) {                // instrument ticks (main ring only)
        float ang = (r > 1e-6) ? atan(q.y, q.x) : 0.0;
        float seg = TAU / (8.0 * g_N);
        float ta = abs(mod(ang + 0.5 * seg, seg) - 0.5 * seg) * r;   // arc distance to nearest tick
        float major = 1.0 - step(0.5, mod(floor((ang + 0.5 * seg) / seg), 4.0));   // every 4th = a line end
        float tl = mix(0.006, 0.013, major);
        float tk = stroke(ta, 0.0004, px) * stroke(abs(r - R * 1.055 - tl * 0.5), tl * 0.5, px);
        col += cLine * tk * mix(0.12, 0.3, major) * (0.3 + g_lineOp);
    }

    float lineAcc = 0.0;
    vec3 trailAcc = vec3(0.0), dotAcc = vec3(0.0), haloAcc = vec3(0.0);
    float invL = 1.0 / max(g_trailL, 0.03);
    float centreTaper = smoothstep(0.0, 0.25 * R, r) * 0.85 + 0.15;   // N trails meet at the centre

    for (int k = 0; k < DOT_CAP; k++) {
        if (float(k) >= g_N) break;
        float fk = float(k);
        float th = PI * fk / g_N;
        vec2 u = vec2(cos(th), sin(th));
        float s  = dot(q, u);                    // coordinate along line k
        float dl = abs(q.x * u.y - q.y * u.x);   // distance to line k
        float hk = hash11(fk * 1.37 + layerId * 11.1);
        // beat scatter: each dot jumps a random amount of phase, then all
        // slide back to the true Tusi phase as the beat decays
        float ph = phi - th + g_scatter * (hk - 0.5) * 2.0;
        float sd = R * cos(ph);

        // colour per dot: palette, spread around the hue wheel by Trip
        vec3 dc = hueShift(cDot, (fk / g_N) * TAU * 0.5 * g_Tc);

        // ---- guide line (max, so the hub where all lines cross stays thin)
        float inside = smoothstep(R + px, R - 2.0 * px, abs(s));
        lineAcc = max(lineAcc, stroke(dl, 0.0004, px) * inside * (0.55 + 0.45 * abs(s) / R));

        // ---- analytic trail: when did the dot last pass this point?
        if (dl < g_trailW * 2.0 + 2.0 * px && abs(s) < R) {
            float a  = mod(ph, TAU);
            float al = acos(clamp(s / R, -1.0, 1.0));
            float age = min(mod(a - al, TAU), mod(a + al, TAU));   // phase since last pass
            float fade = exp(-age * invL);
            float w = g_trailW * mix(1.0, 0.25, age / (age + g_trailL + 0.05));
            float prof = smoothstep(w + px, 0.0, dl) + 0.45 * exp(-dl * dl / (9.0 * w * w));
            vec3 tc = mix(dc, cTrail, smoothstep(0.0, 1.5 * g_trailL + 0.1, age));
            // treble sparkle: specks that flicker along the fresh trail
            float cs = s / 0.0045;
            float cell = floor(cs) + fk * 17.0 + layerId * 101.0;
            float n = hash11(cell + floor(iTime * 24.0) * 7.31);
            float speck = smoothstep(0.5, 0.1, abs(fract(cs) - 0.5)) * smoothstep(w + px, 0.0, dl);
            float sp = step(1.0 - 0.18 * g_spark, n) * speck * smoothstep(1.6, 0.0, age) * g_spark;
            trailAcc += (tc * prof * fade + mix(tc, vec3(1.0), 0.6) * sp * 2.0) * centreTaper;
        }

        // ---- the dot: hot core + halo
        vec2 dp = q - u * sd;
        float d2 = dot(dp, dp);
        float d = sqrt(d2);
        dotAcc  += mix(dc, vec3(1.0), 0.55) * stroke(d, g_dotR, px);
        haloAcc += dc * (exp(-d2 / (g_haloR * g_haloR)) + 0.18 * exp(-d2 / (6.0 * g_haloR * g_haloR)));

        // ---- little beads where the line meets the ring
        float de = length(q - u * R * sign(s + 1e-6));
        lineAcc = max(lineAcc, stroke(de, 0.0018, px) * 0.6);
    }
    col += cLine * lineAcc * g_lineOp * 0.45;
    col += trailAcc * 0.9 * (0.6 + 0.4 * u_glow);
    col += haloAcc * g_haloI;
    col += dotAcc * 1.6;

    // ---- Reveal: the hidden rolling circle (radius R/2) and its rim
    if (u_reveal > 0.001) {
        vec2 c = 0.5 * R * vec2(cos(phi), sin(phi));
        float rc = length(q - c);
        float rim = abs(rc - 0.5 * R);
        float rv = clamp(u_reveal, 0.0, 1.0);
        vec3 cR = mix(g_colA, vec3(1.0), 0.3);
        col += cR * rv * (stroke(rim, 0.0014, px) * 0.9 + exp(-rim * rim / 6e-5) * 0.25);
        col += cR * rv * 0.035 * smoothstep(0.5 * R + px, 0.5 * R - px, rc);       // faint disc
        // contact point on the outer ring and the diameter O -> P it rolls on
        vec2 P = R * vec2(cos(phi), sin(phi));
        float dP = length(q - P);
        float tP = clamp(dot(q, P) / dot(P, P), 0.0, 1.0);
        float dD = length(q - P * tP);
        col += cR * rv * (stroke(dP, 0.005, px) + 0.35 * stroke(dD, 0.0006, px));
        float dC = length(q - c);
        col += cR * rv * stroke(dC, 0.0035, px) * 0.7;                              // hub
    }

    // ---- rose guides (Trip): the curves the dots trace in a turning frame
    if (g_T > 0.01 && layerId > 0.5) {
        float ang = (r > 1e-6) ? atan(q.y, q.x) : 0.0;                              // atan(0,0) guard
        float kR = 2.0 + layerId;
        float rr = R * abs(cos(kR * ang + phi * 0.25));
        // distance to r = rr(ang): divide by the gradient length
        float g = R * kR * abs(sin(kR * ang + phi * 0.25)) / max(r, 1e-3);
        float dRose = abs(r - rr) / sqrt(1.0 + g * g);
        col += cTrail * stroke(dRose, 0.0008, px) * 0.22 * g_Tc * g_lineOp * smoothstep(R * 1.05, R * 0.9, r);
    }
    return col;
}

void main() {
    vec2 fragCoord = gl_FragCoord.xy;
    vec2 uv = (fragCoord - 0.5 * iResolution.xy) / iResolution.y;

    // ---- audio: once per pixel
    Audio A = getAudio();

    // ---- trip intensity: one master that scales every "extra" effect
    float T = clamp(u_trip, 0.0, 2.0) * (1.0 + 0.25 * A.level);
    float Tc = clamp(T, 0.0, 1.0);
    g_T = T; g_Tc = Tc;

    // ---- beat: mids drive it; bass too when it is not pinned
    float thr = clamp(u_beatThreshold, 0.05, 0.95);
    const float SPAN = 0.30;
    float x = max(beatAge(A.Lm, thr, SPAN), beatAge(A.Lb * (1.0 - A.pinned), thr, SPAN));
    float react = clamp(u_audioReact, 0.0, 2.0);
    float pR = 0.08 + sqrt(1.0 - x) * 1.0;                            // shock front radius, fast then easing
    float pI = pow(x, 0.6) * smoothstep(0.0, 0.06, 1.0 - x) * u_pulseIntensity * min(react, 1.0);
    // "snap": only the fresh top of the envelope, not a sustained loud passage
    float snap = smoothstep(0.55, 0.95, x) * smoothstep(0.0, 0.12, 1.0 - x) * min(react, 1.0);

    // ======================= AUDIO HOOKS BLOCK =============================
    // Every hook is 0 in silence.
    float rollSurge  = 0.5 * (A.Lb + A.Lm) * min(react, 1.0); // AUDIO_HOOK: rollSurge - extra roll phase, 0..1 (smooth; non-reversing)
    float breathe    = A.bass;          // AUDIO_HOOK: breathe - ring scale breathing, 0..2 (smooth, bass)
    float dotSwell   = A.mids;          // AUDIO_HOOK: dotSwell - dot size, 0..2 (smooth, mids)
    float glowBoost  = A.mids;          // AUDIO_HOOK: glowBoost - halo gain, 0..2 (smooth, mids)
    float sparkle    = A.treb;          // AUDIO_HOOK: sparkle - trail sparkle / star twinkle, 0..2 (treble)
    float scatter    = snap;            // AUDIO_HOOK: scatter - beat phase scatter, 0..1 (snappy, beat)
    float shock      = pI;              // AUDIO_HOOK: shock - shockwave ring intensity, 0..3 (beat)
    float hueJump    = snap;            // AUDIO_HOOK: hueJump - beat hue jump, 0..1 (snappy, beat)
    float flash      = pow(snap, 3.0);  // AUDIO_HOOK: flash - centre flash, 0..1 (snappy, beat)
    float exposureLift = A.level;       // AUDIO_HOOK: exposureLift - master brightness, 0..2 (smooth, overall)
    // =======================================================================

    // ---- palette + hue cycle + beat hue jump
    float hue = 0.25 * u_hueCyclePhase + hueJump * 1.2 * (0.4 + 0.6 * Tc);
    g_colP = hueShift(u_primaryColor, hue);
    g_colS = hueShift(u_secondaryColor, hue);
    g_colA = hueShift(u_accentColor, hue);

    // ---- gentle depth: pseudo-perspective tilt that wanders slowly
    float dep = clamp(u_depth, 0.0, 2.0);
    vec2 tilt = dep * (0.10 + 0.08 * Tc) * vec2(sin(iTime * 0.13), cos(iTime * 0.097));
    vec2 drift = dep * 0.025 * vec2(sin(iTime * 0.21), sin(iTime * 0.17 + 1.0));
    float persp = 1.0 + dot(uv, tilt);
    vec2 p0 = uv / persp;
    g_px = max(length(fwidth(p0)) * 0.75, 1e-5);                       // AA width, uniform flow

    // ---- shockwave: a ring of light plus a small outward refraction push
    float rr0 = length(p0);
    float sx = rr0 - pR;
    float shockProf = (exp(-sx * sx / 1.2e-4) + 0.25 * exp(-sx * sx / 2.5e-3)) * shock * smoothstep(1.15, 0.3, pR);
    float shockWake = (sx < 0.0 ? exp(sx / 0.04) : 0.0) * shock * 0.06;   // faint afterglow inside the front
    vec2 p = p0;
    if (rr0 > 1e-5) p -= (p0 / rr0) * 0.012 * shockProf * sign(sx) * (0.5 + 0.5 * Tc);

    // ---- kaleidoscope fold (radius preserving)
    float kAmt = clamp(u_kaleido, 0.0, 1.0);
    if (kAmt > 0.0) {
        float r = length(p);
        float a = (r > 1e-6) ? atan(p.y, p.x) : 0.0;
        // Smooth segments (SHADER_TECHNIQUES.md 9.15): blend the folded angle of
        // floor(n) and floor(n)+1 wedges. Both folds are seamless, the radius is
        // kept, and whole numbers skip the blend (same as before).
        float kn = clamp(u_kaleidoSegments, 2.0, 12.0);
        float kn0 = floor(kn);
        float kb = smoothstep(0.0, 1.0, kn - kn0);
        float seg = TAU / kn0;
        float af = abs(mod(a + 0.5 * seg, seg) - 0.5 * seg);
        if (kb > 0.0) {
            float seg1 = TAU / (kn0 + 1.0);
            af = mix(af, abs(mod(a + 0.5 * seg1, seg1) - 0.5 * seg1), kb);
        }
        p = mix(p, r * vec2(cos(af), sin(af)), kAmt);
    }

    // ---- per-frame dot / trail parameters
    g_N      = float(clamp(u_dots, 2, DOT_CAP));
    float sizeK = clamp(u_ringSize, 0.5, 1.4);
    float R0 = BASE_R * sizeK * (1.0 + 0.07 * breathe * (0.5 + 0.5 * Tc));
    g_dotR   = 0.0085 * sizeK * (1.0 + 0.55 * dotSwell);
    g_haloR  = 0.022 * sizeK * (1.0 + 0.2 * dotSwell);
    g_haloI  = 0.45 * u_glow * (1.0 + 0.6 * glowBoost) * clamp(8.0 / g_N, 0.35, 1.0);
    g_trailL = 0.9 * clamp(u_trailLength, 0.0, 3.0);
    g_trailW = 0.0042 * sizeK * (1.0 + 0.3 * dotSwell);
    g_spark  = sparkle * (0.5 + 0.5 * Tc);
    g_scatter = scatter * (1.0 + 2.0 * Tc) * (0.5 + 0.5 * u_pulseIntensity);
    g_lineOp = clamp(u_lineOpacity, 0.0, 1.0);

    // roll phase: bass surge is bounded (rate < glide), so the roll never reverses
    float omega = clamp(u_rollSpeed, 0.0, 3.0);
    float phi0 = u_rollPhase + rollSurge * 0.6 * omega;

    // ---- background: radial glow, drifting nebula, parallax stars
    vec2 bg = uv / (1.0 + 0.5 * dot(uv, tilt)) - drift * 2.0;
    float rb = length(bg);
    vec3 col = g_colS * 0.03 * exp(-rb * rb * 3.0) + g_colA * 0.004;
    float neb = fbm(bg * 2.2 + vec2(iTime * 0.015, -iTime * 0.011));
    float neb2 = fbm(bg * 4.5 - vec2(iTime * 0.02, iTime * 0.013) + neb);
    vec3 nebCol = mix(g_colS, g_colA, smoothstep(0.3, 0.75, neb2));
    col += nebCol * pow(neb, 4.0) * (0.06 + 0.14 * T) * smoothstep(0.05, 0.6, rb);
    for (int i = 0; i < 2; i++) {                                     // two star depths
        float sc = 38.0 + 30.0 * float(i);
        vec2 sp = (bg - drift * (1.0 + 2.0 * float(i))) * sc;
        vec2 cid = floor(sp);
        float h = hash21(cid + float(i) * 31.0);
        vec2 off = vec2(hash21(cid + 3.1), hash21(cid + 7.7)) - 0.5;
        float ds = length(fract(sp) - 0.5 - off * 0.7) / sc;
        float tw = 0.6 + 0.4 * sin(iTime * (1.0 + 3.0 * h) + h * 40.0) + 0.8 * g_spark * step(0.5, h);
        col += mix(vec3(1.0), g_colS, 0.4) * step(0.955, h) * exp(-ds * ds / (8e-7 * (1.0 + float(i)))) * tw * (0.35 - 0.12 * float(i));
    }

    // ---- the Tusi layers
    // radius factor, speed (sign = direction), frame turn rate, parallax depth
    const vec4 L_RAD   = vec4(1.0, 0.56, 1.30, 0.30);
    const vec4 L_SPEED = vec4(1.0, -1.618, 0.618, 2.414);
    const vec4 L_TURN  = vec4(0.0, 0.11, -0.07, 0.19);
    const vec4 L_DEPTH = vec4(0.0, 0.5, -0.45, 0.9);
    int nL = clamp(u_layers, 1, LAYER_CAP);
    float pxBase = g_px;
    float dotR0 = g_dotR, haloR0 = g_haloR, trailW0 = g_trailW;
    for (int l = 0; l < LAYER_CAP; l++) {
        if (l >= nL) break;
        float fl = float(l);
        float R = R0 * L_RAD[l];
        // parallax: deeper layers shift with the drift and feel the tilt more
        vec2 q = (p + drift * L_DEPTH[l] * 1.5) * (1.0 + L_DEPTH[l] * dot(p, tilt) * 0.6);
        q = rot2(-(iTime * L_TURN[l] * T + fl * 0.7)) * q;
        float phi = phi0 * L_SPEED[l] + fl * 1.3;
        vec3 cD = (l == 0) ? g_colP : ((l == 1) ? g_colA : ((l == 2) ? g_colS : hueShift(g_colP, 2.1)));
        vec3 cT = (l == 0) ? g_colS : ((l == 1) ? g_colP : ((l == 2) ? g_colA : g_colS));
        vec3 cL = mix(g_colS, vec3(0.85), 0.35);
        float w = (l == 0) ? 1.0 : mix(0.55, 0.9, Tc);
        float ls = sqrt(L_RAD[l]);                                    // smaller rings, smaller dots
        g_dotR = dotR0 * ls; g_haloR = haloR0 * ls; g_trailW = trailW0 * ls;
        col += tusiLayer(q, R, phi, fl, cD, cT, cL) * w;
    }
    g_px = pxBase;

    // ---- shockwave light + centre flash
    col += mix(g_colA, vec3(1.0), 0.35) * (shockProf + shockWake) * 0.5 * (0.5 + 0.5 * Tc);
    col += mix(g_colP, vec3(1.0), 0.5) * flash * 0.25 * exp(-rr0 * rr0 * 8.0) * (0.4 + 0.6 * Tc);

    // ---- vignette, exposure, tonemap, gamma
    col *= 1.0 - 0.45 * smoothstep(0.45, 1.05, length(uv * vec2(0.85, 1.0)));
    col *= u_exposure * 1.4 * (1.0 + 0.2 * exposureLift);
    col = acesFilm(max(col, 0.0));
    col = pow(col, vec3(1.0 / 2.2));

    if (u_debugView == 1) {
        vec2 px = fragCoord;
        vec3 m = vec3(0.0);
        m += vec3(1.0, 0.3, 0.2) * meterBar(px, 20.0,  sqrt(iAudioBands.x));   // raw (sqrt to show small values)
        m += vec3(0.3, 1.0, 0.3) * meterBar(px, 38.0,  sqrt(iAudioBands.y));
        m += vec3(0.3, 0.5, 1.0) * meterBar(px, 56.0,  sqrt(iAudioBands.z));
        m += vec3(1.0, 0.3, 0.2) * meterBar(px, 92.0,  A.Lb);                  // conditioned
        m += vec3(0.3, 1.0, 0.3) * meterBar(px, 110.0, A.Lm);
        m += vec3(0.3, 0.5, 1.0) * meterBar(px, 128.0, A.Lt);
        m += vec3(1.0, 1.0, 0.0) * meterBar(px, 146.0, A.pinned);              // bass stuck
        m += vec3(1.0)           * meterBar(px, 164.0, x);                     // beat age
        col = max(col * (1.0 - 0.7 * step(px.x, 190.0) * step(px.y, 190.0)), m);
    }
    FragColor = vec4(col, 1.0);
}
