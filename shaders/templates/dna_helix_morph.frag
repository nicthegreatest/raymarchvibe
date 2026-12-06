#version 330 core

out vec4 FragColor;

// RaymarchVibe built-in uniforms
uniform vec2 iResolution;
uniform float iTime;
uniform float iAudioAmp;
uniform vec4 iAudioBands;
uniform sampler2D iChannel0;

// --- UI Controls ---
uniform float u_radius = 0.5; // {"widget":"slider", "group":"Shape", "min":0.1, "max":2.0, "default":0.5}
uniform float u_twist = 4.0; // {"widget":"slider", "group":"Motion", "min":0.1, "max":10.0, "default":4.0}
uniform float u_speed = 0.25; // {"widget":"slider", "group":"Motion", "min":0.0, "max":2.0, "default":0.25}
uniform vec3 u_color1 = vec3(0.1, 0.5, 1.0); // {"widget":"color", "group":"Colour", "default":[0.1, 0.5, 1.0]}
uniform vec3 u_color2 = vec3(1.0, 0.2, 0.8); // {"widget":"color", "group":"Colour", "default":[1.0, 0.2, 0.8]}
uniform float u_audio_react = 1.0; // {"widget":"slider", "group":"Audio", "min":0.0, "max":10.0, "default":1.0}
uniform float u_recursion = 3.0; // {"widget":"slider", "group":"Quality", "min":1.0, "max":6.0, "default":3.0, "step":0.01, "smooth":true}
uniform float u_morph = 0.0; // {"widget":"slider", "group":"Motion", "min":0.0, "max":1.0, "default":0.0}

const float PI = 3.14159265359;
const int MAX_RECURSION = 6;
// Fold constants, shared by the full fold and the partial (morphing) fold
const vec3 FOLD_OFFSET = vec3(1.5, 0.5, 1.5);   // translation after abs()
const vec3 FOLD_CENTRE = vec3(1.0, 0.5, 1.0);   // point the scale grows from
// 45-degree fold rotation used by each recursion step (the original 0.707 matrix)
const mat3 FOLD_ROT = mat3(0.707, -0.707, 0.0,
                           0.707,  0.707, 0.0,
                           0.0,    0.0,   1.0);
// FOLD_ROT is cos(45deg) = 0.70710678 rounded to 0.707; this keeps the
// partial rotation landing on exactly the same matrix at t = 1.
const float FOLD_ROT_NORM = 0.707 / 0.70710678118;

// SDF for a rounded cylinder
float sdRoundCylinder(vec3 p, float ra, float h) {
    vec2 d = vec2(length(p.xz) - ra, abs(p.y) - h);
    return min(max(d.x, d.y), 0.0) + length(max(d, 0.0));
}

// One full IFS fold: abs-offset, scale about a fixed point, then rotate.
void foldOnce(inout vec3 q, inout float total_scale, float scale) {
    q = abs(q) - FOLD_OFFSET;
    q = q * scale - FOLD_CENTRE * (scale - 1.0);
    q = FOLD_ROT * q;
    total_scale *= scale;
}

// A fold only part of the way applied, t = 0 (nothing happens) to 1 (same as
// foldOnce). Every step is blended on its own so the shape grows into the next
// fold instead of cross-fading two shapes:
//   mirror    mix(q, abs(q), t)      mirrors slowly, 1-Lipschitz
//   offset    FOLD_OFFSET * t
//   scale     mix(1, scale, t)       grows smoothly from 1x to full scale
//   rotation  45 degrees * t
// total_scale takes the partial scale, so the distance still divides back to
// world space exactly. No step stretches by more than that scale.
void foldPartial(inout vec3 q, inout float total_scale, float scale, float t) {
    q = mix(q, abs(q), t) - FOLD_OFFSET * t;
    float sc = mix(1.0, scale, t);
    q = q * sc - FOLD_CENTRE * (sc - 1.0);
    float a = 0.78539816339 * t;
    float k = mix(1.0, FOLD_ROT_NORM, t);
    float c = cos(a) * k;
    float s = sin(a) * k;
    q = mat3(c, -s, 0.0,
             s,  c, 0.0,
             0.0, 0.0, 1.0) * q;
    total_scale *= sc;
}

// DNA helix (two strands + rungs) in already-folded space.
// Returns vec2(distance, material_id) as per SHADERS.md spec.
vec2 dnaHelix(vec3 q, float total_scale) {
    // --- DNA Helix Structure ---
    float time = iTime;  // u_speed already scales the clock (SHADERS.md 4.4)
    float audio_amp_react = iAudioAmp * u_audio_react;

    // The two helices (Material ID 1.0)
    float twist_val = q.y * u_twist;
    vec3 p1 = q + vec3(u_radius * cos(twist_val + time), 0, u_radius * sin(twist_val + time));
    vec3 p2 = q + vec3(u_radius * cos(twist_val + time + 3.14159), 0, u_radius * sin(twist_val + time + 3.14159));

    float helix_strand_radius = 0.1 + audio_amp_react * 0.1;
    vec2 res = vec2(sdRoundCylinder(p1, helix_strand_radius, 2.0), 1.0);
    res = min(res, vec2(sdRoundCylinder(p2, helix_strand_radius, 2.0), 1.0));

    // The rungs connecting the helices (Material ID 2.0)
    vec3 pr = q;
    pr.y = mod(q.y, 0.5) - 0.25;
    float rung_angle = floor(q.y / 0.5) * (PI / u_twist) + time;
    pr = mat3(cos(rung_angle), 0, -sin(rung_angle), 0, 1, 0, sin(rung_angle), 0, cos(rung_angle)) * pr;
    float rung_dist = sdRoundCylinder(pr, u_radius, 0.02);

    if (rung_dist < res.x) {
        res = vec2(rung_dist, 2.0);
    }

    // Correctly scale the distance back to world space
    res.x /= total_scale;
    return res;
}

// Main distance function for the DNA helix
// Returns vec2(distance, material_id) as per SHADERS.md spec
vec2 map(vec3 p) {
    // Apply morphing via space warping
    vec3 q = p + sin(p.yzx * PI + iTime * 0.2) * u_morph * 0.5;

    // --- Fractal Domain Morphing ---
    // floor(n) full folds, then a partial final fold that eases in with
    // t = smoothstep(fract(n)). Whole numbers have t == 0, so no extra fold
    // and exactly the old result. The helix is evaluated once.
    float audio_bass = iAudioBands.x * u_audio_react;
    float scale = 2.0 + audio_bass * 2.0;
    float total_scale = 1.0;

    float n = clamp(u_recursion, 1.0, float(MAX_RECURSION));
    float n0 = floor(n);
    float t = smoothstep(0.0, 1.0, n - n0);

    for (int i = 0; i < MAX_RECURSION; i++) {
        if (float(i) >= n0) break;
        foldOnce(q, total_scale, scale);
    }
    if (t > 0.0) {
        foldPartial(q, total_scale, scale, t);
    }

    return dnaHelix(q, total_scale);
}

// Calculate the normal of the surface at a point
// Correctly uses map(p).x as per SHADERS.md spec
vec3 calcNormal(vec3 p) {
    const float h = 0.001;
    const vec2 k = vec2(1, -1);
    return normalize(k.xyy * map(p + k.xyy * h).x +
                     k.yyx * map(p + k.yyx * h).x +
                     k.yxy * map(p + k.yxy * h).x +
                     k.xxx * map(p + k.xxx * h).x);
}

void main() {
    // Correct UV calculation for standard main() function
    vec2 uv = (gl_FragCoord.xy - 0.5 * iResolution.xy) / iResolution.y;

    // Fixed camera setup
    vec3 ro = vec3(0.0, 0.0, 5.0); // Fixed camera position
    vec3 rd = normalize(vec3(uv, -1.0)); // Fixed ray direction

    // Raymarching
    float t = 0.0;
    vec3 col = vec3(0.0);
    float max_dist = 20.0;

    for (int i = 0; i < 100; i++) {
        vec3 p = ro + rd * t;
        vec2 res = map(p);
        float d = res.x;

        if (d < 0.001) {
            float materialID = res.y;
            vec3 normal = calcNormal(p);

            // Lighting
            vec3 lightPos = vec3(2.0, 3.0, -3.0);
            vec3 lightDir = normalize(lightPos - p);
            float diff = max(dot(normal, lightDir), 0.1);

            // Coloring based on Material ID
            vec3 base_color;
            if (materialID == 1.0) {
                float color_mix = smoothstep(0.0, 1.0, sin(p.y * 2.0 + iTime) * 0.5 + 0.5);
                color_mix += iAudioBands.z * u_audio_react;
                base_color = mix(u_color1, u_color2, color_mix);
            } else { // materialID == 2.0
                base_color = mix(u_color1, u_color2, iAudioAmp * u_audio_react * 2.0);
            }

            // Ambient Occlusion (simple)
            float ao = clamp(map(p + normal * 0.1).x * 10.0, 0.0, 1.0);

            col = base_color * diff * ao + base_color * 0.1; // Diffuse + Ambient
            break;
        }
        t += d;
        if (t > max_dist) {
            break;
        }
    }

    FragColor = vec4(col, 1.0);
}
