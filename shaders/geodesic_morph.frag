#version 330 core
out vec4 FragColor;

// ============================================================================
// Geodesic Morph                          (Round 3: colour pass)
//
// Round 3 colour: the shell stays near-black; contours, edges, cut-out windows
// and dust carry neon light with tinted halos, hot near-white cores and a soft
// shoulder tonemap. Colour Source (screen sweep / screen angle / contour depth /
// face / iridescent) crossfades the hue driver; Palette Mode crossfades spectrum,
// neon duotone (Primary/Secondary pickers), fire, ice, acid (Accent picker) and
// vaporwave. Hue Shift, Hue Cycle (drivesPhase u_hueCyclePhase), Saturation,
// glow amount/radius, halo tint, chromatic fringe, shell tint and a spectral
// backlight. Colour Saturation 0 gives exactly the Round 2 white-on-black look.
//
// White / grey lines on pure black. The hero look is a solid dark polyhedron
// shell with nested inset contour lines on every face, gently alive by default
// (slow contour flow). Wire edges are subtle by default; heavy wire, dashing
// and high subdivision stay available as optional extras.
//
//  * Shape: one convex polyhedron, the intersection of half-spaces
//    dot(n_i, p) <= h_i. u_shapeMorph 0..4 slides tetrahedron -> cube ->
//    octahedron -> dodecahedron -> icosahedron. Between two solids A and B the
//    shape is A intersect B with moving offsets: over the first half of the
//    segment B's planes slide in, over the second half A's planes slide out.
//    Every intermediate shape is a valid convex polyhedron (nothing snaps, no
//    two finished SDFs are mixed). A fit scale keeps the outermost vertex in frame.
//  * Sphericity: polyhedron and sphere distances are blended inside ONE
//    distance. The face frame is carried along by projecting the hit radially
//    onto its face plane, so the pattern inflates with the surface.
//  * Contours (hero): isolines of a face-local field rho (0 on the cell
//    boundary, 1 at the cell centre), built from the warped / twisted query
//    point in the face frame:
//      - phase scroll: u_contourSpeed (drivesPhase u_contourPhase), + outward
//      - spacing falloff: rho^k remap, -1 bunched at the edge, +1 at the centre
//      - stroke pulse: width modulated by a travelling wave along rho
//        (amount, waves, speed via u_strokePhase)
//      - domain warp: sum of sine harmonics (guilloche), harmonics 1..4 blends
//        the next octave in smoothly; scale; speed via u_warpPhase. The
//        displacement shrinks at high frequency so the domain does not fold.
//      - twist: rotation around the face centre proportional to radius
//      - roundness: 0 triangle -> 0.5 rounded corners (smooth-min of the edge
//        distances) -> 1 circle (radial distance), continuous
//      - per-face phase offset: hash of the face normal, quantised. Stable for
//        faces whose plane survives the morph; faces that appear or vanish
//        during a morph get their own hash, and faces whose normal moves get a
//        new one, so the scatter can change across a morph.
//      - interference layer: second isoline set, rotated, spacing ratio, counter
//        scrolling; amount 0 by default
//    On subdivided faces (u_subdiv > 1) the field folds into the cells
//    (distance to the nearest subdivision line); roundness to circle is
//    disabled there because a cell has no single radial centre.
//  * Anti-aliasing under warp: the footprint of the final contour coordinate is
//    measured by finite differences against the neighbouring pixels' face
//    points, computed once per pixel in uniform control flow (fwidth of the
//    projected face point). Lines fade to their average grey when sub-pixel.
//  * Subdivision (u_subdiv, float): floor(n) and floor(n)+1 are crossfaded.
//  * Speed sliders use drivesPhase phases (spin, orbit, dust, auto morph,
//    contour flow, stroke pulse, warp).
//  * Dust radius scales with g_size, which includes the fit scale, so the dust
//    cloud follows the fitted shape size.
//
// Colour: monochrome by design (colour comes later).
// ============================================================================

uniform vec2 iResolution;
uniform float iTime;

// --- UI Controls ---
uniform float u_shapeMorph = 4.0;   // {"widget":"slider", "group":"Shape", "label":"Shape Morph (0 tetra, 1 cube, 2 octa, 3 dodeca, 4 icosa)", "min":0.0, "max":4.0, "step":0.01, "smooth":true}
uniform float u_subdiv = 1.0;       // {"widget":"slider", "group":"Shape", "label":"Subdivision (geodesic frequency)", "min":1.0, "max":6.0, "step":0.01, "smooth":true}
uniform float u_sphericity = 0.0;   // {"widget":"slider", "group":"Shape", "label":"Sphericity (flat faces to sphere)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_size = 1.0;         // {"widget":"slider", "group":"Shape", "label":"Size", "min":0.5, "max":1.5, "step":0.01, "smooth":true}

uniform float u_wireAmount = 0.35;   // {"widget":"slider", "group":"Shape", "label":"Wire Edges", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_dash = 0.0;         // {"widget":"slider", "group":"Shape", "label":"Edge Dash (0 solid, 0.5 dashed, 1 dotted)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_subEdgeAmount = 0.8; // {"widget":"slider", "group":"Shape", "label":"Subdivision Lines", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_insetAmount = 1.0;  // {"widget":"slider", "group":"Shape", "label":"Inset Contours", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_insetCount = 5.0;   // {"widget":"slider", "group":"Shape", "label":"Inset Count (per face)", "min":1.0, "max":12.0, "step":0.01, "smooth":true}
uniform float u_insetGap = 0.12;    // {"widget":"slider", "group":"Shape", "label":"Inset Edge Gap", "min":0.0, "max":0.4, "step":0.01, "smooth":true}
uniform float u_lineWidth = 1.0;    // {"widget":"slider", "group":"Look", "label":"Line Width", "min":0.3, "max":3.0, "step":0.01, "smooth":true}
uniform float u_cutoutAmount = 0.6; // {"widget":"slider", "group":"Shape", "label":"Corner Cut-out Windows", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_shellOpacity = 1.0; // {"widget":"slider", "group":"Look", "label":"Shell Opacity (0 see-through, 1 solid)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}

uniform float u_dustAmount = 0.25;   // {"widget":"slider", "group":"Shape", "label":"Dust Amount", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_dustRadius = 1.9;   // {"widget":"slider", "group":"Shape", "label":"Dust Cloud Radius", "min":1.2, "max":3.5, "step":0.01, "smooth":true}
uniform float u_dustSpeed = 0.3;    // {"widget":"slider", "group":"Motion", "label":"Dust Orbit Speed", "min":-2.0, "max":2.0, "step":0.01, "smooth":true, "drivesPhase":"u_dustPhase"}
uniform float u_dustPhase;          // written by the app from u_dustSpeed (not a slider)

uniform float u_spinSpeed = 0.25;   // {"widget":"slider", "group":"Motion", "label":"Spin Speed", "min":-2.0, "max":2.0, "step":0.01, "smooth":true, "drivesPhase":"u_spinPhase"}
uniform float u_spinPhase;          // written by the app from u_spinSpeed (not a slider)
uniform float u_orbitSpeed = 0.1;   // {"widget":"slider", "group":"Camera", "label":"Camera Orbit Speed", "min":-2.0, "max":2.0, "step":0.01, "smooth":true, "drivesPhase":"u_orbitPhase"}
uniform float u_orbitPhase;         // written by the app from u_orbitSpeed (not a slider)
uniform float u_autoMorph = 0.0;    // {"widget":"slider", "group":"Motion", "label":"Auto Morph Speed", "min":0.0, "max":2.0, "step":0.01, "smooth":true, "drivesPhase":"u_autoMorphPhase"}
uniform float u_autoMorphPhase;     // written by the app from u_autoMorph (not a slider)
uniform float u_camDist = 4.6;      // {"widget":"slider", "group":"Camera", "label":"Camera Distance", "min":3.2, "max":9.0, "step":0.01, "smooth":true}

// --- Contour controls (the hero: nested inset isolines on each face) ---
uniform float u_contourSpeed = 0.12;   // {"widget":"slider", "group":"Motion", "label":"Contour Flow Speed (positive = outward, negative = inward)", "min":-2.0, "max":2.0, "step":0.01, "smooth":true, "drivesPhase":"u_contourPhase"}
uniform float u_contourPhase;          // written by the app from u_contourSpeed (not a slider)
uniform float u_spacingFalloff = 0.0;  // {"widget":"slider", "group":"Shape", "label":"Contour Spacing Falloff (-1 bunched at edge, 0 even, 1 bunched at centre)", "min":-1.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_strokePulse = 0.0;     // {"widget":"slider", "group":"Shape", "label":"Stroke Pulse Amount", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_strokeWaves = 2.0;     // {"widget":"slider", "group":"Shape", "label":"Stroke Pulse Waves (per face)", "min":0.5, "max":8.0, "step":0.01, "smooth":true}
uniform float u_strokeSpeed = 0.3;     // {"widget":"slider", "group":"Motion", "label":"Stroke Pulse Speed", "min":-2.0, "max":2.0, "step":0.01, "smooth":true, "drivesPhase":"u_strokePhase"}
uniform float u_strokePhase;           // written by the app from u_strokeSpeed (not a slider)
uniform float u_warpAmount = 0.0;      // {"widget":"slider", "group":"Shape", "label":"Domain Warp Amount", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_warpScale = 2.0;       // {"widget":"slider", "group":"Shape", "label":"Domain Warp Scale", "min":0.5, "max":6.0, "step":0.01, "smooth":true}
uniform float u_warpSpeed = 0.2;       // {"widget":"slider", "group":"Motion", "label":"Domain Warp Speed", "min":-2.0, "max":2.0, "step":0.01, "smooth":true, "drivesPhase":"u_warpPhase"}
uniform float u_warpPhase;             // written by the app from u_warpSpeed (not a slider)
uniform float u_warpHarmonics = 1.0;   // {"widget":"slider", "group":"Shape", "label":"Domain Warp Harmonics (guilloche)", "min":1.0, "max":4.0, "step":0.01, "smooth":true}
uniform float u_contourTwist = 0.0;    // {"widget":"slider", "group":"Shape", "label":"Contour Twist", "min":-1.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_contourRound = 0.0;    // {"widget":"slider", "group":"Shape", "label":"Contour Roundness (0 triangle, 0.5 rounded, 1 circle)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_faceOffset = 0.0;      // {"widget":"slider", "group":"Shape", "label":"Per-Face Phase Offset (0 in sync, 1 scattered)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_interfAmount = 0.0;    // {"widget":"slider", "group":"Shape", "label":"Interference Layer", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_interfSpacing = 1.3;   // {"widget":"slider", "group":"Shape", "label":"Interference Spacing Ratio", "min":0.5, "max":2.0, "step":0.01, "smooth":true}
uniform float u_interfRotation = 0.15; // {"widget":"slider", "group":"Shape", "label":"Interference Rotation", "min":-1.0, "max":1.0, "step":0.01, "smooth":true}

uniform float u_exposure = 1.0;     // {"widget":"slider", "group":"Look", "label":"Exposure", "min":0.2, "max":3.0, "step":0.01, "smooth":true}
uniform float u_lineGlow = 0.5;     // {"widget":"slider", "group":"Look", "label":"Line Glow (halo)", "min":0.0, "max":2.0, "step":0.01, "smooth":true}
uniform float u_shellShade = 0.5;   // {"widget":"slider", "group":"Look", "label":"Shell Shading", "min":0.0, "max":1.0, "step":0.01, "smooth":true}

uniform float u_quality = 0.6;      // {"widget":"slider", "group":"Quality", "label":"Quality (ray steps)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform int u_debugView = 0;        // {"widget":"slider", "group":"Debug", "label":"Debug View (0 off, 1 steps, 2 face id)", "min":0, "max":2}
uniform float u_previewPulse = 0.0; // {"widget":"slider", "group":"Audio", "label":"Preview Pulse", "min":0.0, "max":1.0, "step":0.01, "smooth":true}

// ---- Round 3: colour
uniform vec3  u_primaryColor = vec3(0.10, 0.55, 1.00);   // {"widget":"color", "group":"Colour", "palette":true, "label":"Primary Color (neon duotone / triads)"}
uniform vec3  u_secondaryColor = vec3(1.00, 0.15, 0.65); // {"widget":"color", "group":"Colour", "palette":true, "label":"Secondary Color (neon duotone / triads)"}
uniform vec3  u_accentColor = vec3(0.55, 1.00, 0.25);    // {"widget":"color", "group":"Colour", "palette":true, "label":"Accent Color (acid / triads)"}
uniform float u_saturation = 1.0;        // {"widget":"slider", "group":"Colour", "label":"Colour Saturation (0 = Round 2 white on black)", "min":0.0, "max":1.5, "step":0.01, "smooth":true}
uniform float u_paletteMode = 0.0;       // {"widget":"slider", "group":"Colour", "label":"Palette Mode (0 spectrum, 1 neon duotone, 2 fire, 3 ice, 4 acid, 5 vaporwave)", "min":0.0, "max":5.0, "step":0.01, "smooth":true}
uniform float u_colorSource = 0.0;       // {"widget":"slider", "group":"Colour", "label":"Colour Source (0 screen sweep, 1 screen angle, 2 contour depth, 3 face, 4 iridescent)", "min":0.0, "max":4.0, "step":0.01, "smooth":true}
uniform float u_hueSpread = 1.0;         // {"widget":"slider", "group":"Colour", "label":"Hue Spread (cycles across the source)", "min":0.0, "max":6.0, "step":0.01, "smooth":true}
uniform float u_sweepAngle = 0.0;        // {"widget":"slider", "group":"Colour", "label":"Screen Sweep Angle (turns)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_hueShift = 0.0;          // {"widget":"slider", "group":"Colour", "label":"Hue Shift", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_hueCycleSpeed = 0.05;    // {"widget":"slider", "group":"Colour", "label":"Hue Cycle Speed", "min":-2.0, "max":2.0, "step":0.01, "smooth":true, "drivesPhase":"u_hueCyclePhase"}
uniform float u_hueCyclePhase;           // written by the app from u_hueCycleSpeed (not a slider)
uniform float u_edgeHueOffset = 0.0;     // {"widget":"slider", "group":"Colour", "label":"Edge Hue Offset", "min":-0.5, "max":0.5, "step":0.01, "smooth":true}
uniform float u_cutHueOffset = 0.08;     // {"widget":"slider", "group":"Colour", "label":"Cut-out Hue Offset", "min":-0.5, "max":0.5, "step":0.01, "smooth":true}
uniform float u_dustHueOffset = 0.0;     // {"widget":"slider", "group":"Colour", "label":"Dust Hue Offset", "min":-0.5, "max":0.5, "step":0.01, "smooth":true}
uniform float u_dustColorVar = 0.5;      // {"widget":"slider", "group":"Colour", "label":"Dust Colour Variation (across the screen)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_lineIntensity = 1.2;     // {"widget":"slider", "group":"Colour", "label":"Line Intensity (coloured light)", "min":0.0, "max":4.0, "step":0.01, "smooth":true}
uniform float u_coreWhiten = 0.6;        // {"widget":"slider", "group":"Colour", "label":"Core Whiten (hot white cores)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_neonGlow = 1.0;          // {"widget":"slider", "group":"Colour", "label":"Neon Glow Amount", "min":0.0, "max":3.0, "step":0.01, "smooth":true}
uniform float u_glowRadius = 1.0;        // {"widget":"slider", "group":"Colour", "label":"Neon Glow Radius", "min":0.1, "max":4.0, "step":0.01, "smooth":true}
uniform float u_haloTint = 1.0;          // {"widget":"slider", "group":"Colour", "label":"Halo Tint (0 white halo, 1 line colour)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_chromaSplit = 0.0;       // {"widget":"slider", "group":"Colour", "label":"Chromatic Fringe (RGB split)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_shellTint = 0.35;        // {"widget":"slider", "group":"Colour", "label":"Shell Tint (faint reflection of line colour)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_backlight = 0.25;        // {"widget":"slider", "group":"Colour", "label":"Spectral Backlight (behind the object)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
uniform float u_backlightSize = 1.0;     // {"widget":"slider", "group":"Colour", "label":"Backlight Size", "min":0.3, "max":3.0, "step":0.01, "smooth":true}
uniform float u_tonemap = 1.0;           // {"widget":"slider", "group":"Colour", "label":"Soft Shoulder Tonemap (coloured light)", "min":0.0, "max":1.0, "step":0.01, "smooth":true}
// --- End UI Controls ---

const float PI  = 3.14159265359;
const float TAU = 6.28318530718;
const int   STEP_CAP = 160;
const int   MAXP = 32;             // at most 12 + 20 planes (dodeca + icosa)
const float PHI = 1.61803398875;
const int   DUST_N = 150;
float g_dustBurst;
// contour controls (set once in main)
float g_cPhase, g_falloff, g_strokeAmt, g_strokeWaves, g_strokePh, g_warpAmt, g_warpScale, g_warpPh, g_warpHarm;
float g_twist, g_round, g_faceOff, g_ifAmt, g_ifSpacing, g_ifRot, g_insetOff;
vec3  g_Pf2 = vec3(0.0);          // face point one pixel to the right (footprint of the warped field)
vec3  g_Pf3 = vec3(0.0);          // face point one pixel up
float g_faceKey = 0.0;            // stable per-face hash
bool  g_wantContours = true;
// Round 3: per-level pattern parts, written by patternLevel, blended by facePattern
float g_lWire, g_lSub, g_lInset, g_lCut, g_lDepth, g_lIf;
// Round 3: blended parts of the last facePattern call
float g_oWire, g_oSub, g_oInset, g_oCut, g_oDepth, g_oIf;
float g_lGD, g_lGDi, g_lDFace, g_lDCut;
float g_oGD, g_oGDi, g_oDFace, g_oDCut;
// Round 3: chromatic fringe offsets of the face point (object units), and the screen position for colour
vec3  g_chOff = vec3(0.0);
float g_chroma = 0.0;
vec2  g_scr = vec2(0.0);
float g_hueBase = 0.0;     // hue shift + cycle + kick

// ---------------------------------------------------------------------------
// Per-frame globals
// ---------------------------------------------------------------------------
vec4  g_pl[MAXP];        // xyz = unit outward normal, w = offset h
int   g_np;
float g_sph;             // sphericity
float g_Rs;              // sphere radius used by the sphericity blend
float g_Rout;            // bounding radius of the current shape (culling)
float g_size;
mat3  g_rot;             // world -> object rotation (spin)
float g_subdiv, g_wire, g_dash, g_subEdge, g_inset, g_insetCount, g_insetGap, g_cut, g_lw;
float g_lineGain;        // lineFlash hook

float hash13(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}
mat3 rotY(float a) { float c = cos(a), s = sin(a); return mat3(c, 0.0, -s, 0.0, 1.0, 0.0, s, 0.0, c); }
mat3 rotX(float a) { float c = cos(a), s = sin(a); return mat3(1.0, 0.0, 0.0, 0.0, c, s, 0.0, -s, c); }

// ---------------------------------------------------------------------------
// Polyhedron planes. Solids: 0 tetra, 1 cube, 2 octa, 3 dodeca, 4 icosa.
// Plane i of solid s: unit normal, inradius 1.
// ---------------------------------------------------------------------------
int solidCount(int s) {
    return (s == 0) ? 4 : ((s == 1) ? 6 : ((s == 2) ? 8 : ((s == 3) ? 12 : 20)));
}
vec3 solidNormal(int s, int i) {
    float fi = float(i);
    if (s == 0) {                                  // tetrahedron: (1,1,1),(1,-1,-1),(-1,1,-1),(-1,-1,1)
        if (i == 0) return vec3( 1.0,  1.0,  1.0) * 0.57735027;
        if (i == 1) return vec3( 1.0, -1.0, -1.0) * 0.57735027;
        if (i == 2) return vec3(-1.0,  1.0, -1.0) * 0.57735027;
        return vec3(-1.0, -1.0,  1.0) * 0.57735027;
    }
    if (s == 1) {                                  // cube
        if (i == 0) return vec3( 1.0, 0.0, 0.0);
        if (i == 1) return vec3(-1.0, 0.0, 0.0);
        if (i == 2) return vec3(0.0,  1.0, 0.0);
        if (i == 3) return vec3(0.0, -1.0, 0.0);
        if (i == 4) return vec3(0.0, 0.0,  1.0);
        return vec3(0.0, 0.0, -1.0);
    }
    if (s == 2) {                                  // octahedron: all sign combinations of (1,1,1)
        float sx = (i < 4) ? 1.0 : -1.0;
        float sy = (mod(fi, 4.0) < 2.0) ? 1.0 : -1.0;
        float sz = (mod(fi, 2.0) < 1.0) ? 1.0 : -1.0;
        return vec3(sx, sy, sz) * 0.57735027;
    }
    if (s == 3) {                                  // dodecahedron: normals = icosahedron vertices
        float a = (mod(fi, 2.0) < 1.0) ? 1.0 : -1.0;
        float b = (mod(floor(fi / 2.0), 2.0) < 1.0) ? 1.0 : -1.0;
        vec3 n;
        if (i < 4)      n = vec3(0.0, a, b * PHI);
        else if (i < 8) n = vec3(a, b * PHI, 0.0);
        else            n = vec3(a * PHI, 0.0, b);
        return normalize(n);
    }
    // icosahedron: normals = dodecahedron vertices
    if (i < 8) {
        float sx = (i < 4) ? 1.0 : -1.0;
        float sy = (mod(fi, 4.0) < 2.0) ? 1.0 : -1.0;
        float sz = (mod(fi, 2.0) < 1.0) ? 1.0 : -1.0;
        return vec3(sx, sy, sz) * 0.57735027;
    }
    float a = (mod(fi, 2.0) < 1.0) ? 1.0 : -1.0;
    float b = (mod(floor(fi / 2.0), 2.0) < 1.0) ? 1.0 : -1.0;
    vec3 n;
    if (i < 12)      n = vec3(0.0, a / PHI, b * PHI);
    else if (i < 16) n = vec3(a / PHI, b * PHI, 0.0);
    else             n = vec3(a * PHI, 0.0, b / PHI);
    return normalize(n);
}

// Fit scale: keeps the outermost vertex of the current morph inside the frame.
// Sampled every 0.1 of u_shapeMorph (scale = min(1.45 / max radius, 1.25)), linear between samples.
const float FIT[41] = float[41](
    0.4853, 0.4853, 0.4853, 0.4853, 0.5914, 0.8400, 0.8400, 0.8400,
    0.8400, 0.8400, 0.8400, 0.8400, 0.8400, 0.8400, 0.9755, 1.1703,
    0.9975, 0.8381, 0.8381, 0.8381, 0.8381, 0.8381, 0.8381, 0.8381,
    0.8681, 1.1528, 1.1528, 1.1528, 1.1528, 1.1528, 1.1528, 1.1528,
    1.1528, 1.1528, 1.1528, 1.2222, 1.1556, 1.1556, 1.1556, 1.1556,
    1.1556
);
float fitScale(float m) {
    float x = clamp(m, 0.0, 4.0) * 10.0;
    int i = int(min(floor(x), 39.0));
    return mix(FIT[i], FIT[i + 1], x - float(i));
}

// Build the plane list for morph value m (0..4).
void buildPlanes(float m) {
    m = clamp(m, 0.0, 4.0);
    int sA = int(min(floor(m), 3.0));
    float f = m - float(sA);
    float u = smoothstep(0.0, 1.0, f);
    // offsets: first half B slides in (1/(2u)), second half A slides out (1/(2-2u))
    float hA = (u < 0.5) ? 1.0 : 1.0 / max(2.0 - 2.0 * u, 1e-3);
    float hB = (u < 0.5) ? 1.0 / max(2.0 * u, 1e-3) : 1.0;
    hA = min(hA, 40.0);
    hB = min(hB, 40.0);
    int nA = solidCount(sA);
    int nB = solidCount(sA + 1);
    int k = 0;
    for (int i = 0; i < 20; i++) {
        if (i >= nA) break;
        g_pl[k] = vec4(solidNormal(sA, i), hA); k++;
    }
    for (int i = 0; i < 20; i++) {
        if (i >= nB) break;
        if (f <= 0.0) break;                       // exactly on a solid: only that solid
        g_pl[k] = vec4(solidNormal(sA + 1, i), hB); k++;
    }
    g_np = k;
}

// ---------------------------------------------------------------------------
// Distance
// ---------------------------------------------------------------------------
float polyD(vec3 p) {
    float d = -1e5;
    for (int i = 0; i < MAXP; i++) {
        if (i >= g_np) break;
        d = max(d, dot(g_pl[i].xyz, p) - g_pl[i].w);
    }
    return d;
}
// returns distance; also writes nothing else (cheap version for the march)
float shapeD(vec3 p) {
    float dp = polyD(p);
    if (g_sph <= 0.0) return dp;
    return mix(dp, length(p) - g_Rs, g_sph);
}
vec2 map(vec3 p) {
    vec3 q = g_rot * (p / g_size);
    return vec2(shapeD(q) * g_size, 1.0);
}

// ---------------------------------------------------------------------------
// Face frame: the plane that is "most supporting" at the hit
// ---------------------------------------------------------------------------
struct FaceInfo {
    vec3 n;        // face normal
    float h;       // face offset
    int id;        // plane index
};

// Support score of plane i at unit direction d: how close the direction is to
// belonging to that face. Uses the offset so sliding planes fade in naturally.
void findFace(vec3 q, out FaceInfo f) {
    vec3 d = q / max(length(q), 1e-5);
    float best = -1e5;
    f.n = vec3(0.0, 1.0, 0.0); f.h = 1.0; f.id = 0;
    for (int i = 0; i < MAXP; i++) {
        if (i >= g_np) break;
        float s = dot(g_pl[i].xyz, d) / g_pl[i].w;
        if (s > best) { best = s; f.n = g_pl[i].xyz; f.h = g_pl[i].w; f.id = i; }
    }
}

// 2D edge distance data of point x (on the face plane) for face f:
// returns the distances to every other plane's trace on the face.
// We need: min distance (cell boundary of the face), and the list for subdivision.
// Stored in arrays by the caller.

// ---------------------------------------------------------------------------
// Filtered line coverage. d = distance to the line centre, w = half width,
// fp = pixel footprint (same units). Keeps brightness * coverage for thin lines.
// ---------------------------------------------------------------------------
float lineCov(float d, float w, float fp) {
    float aa = max(fp, 1e-5);
    float ww = max(w, 0.5 * aa);                   // never thinner than half a pixel...
    float cov = 1.0 - smoothstep(ww - 0.5 * aa, ww + 0.5 * aa, d);
    return cov * min(1.0, w / ww) * (w < 0.5 * aa ? (w / (0.5 * aa)) * 0.5 + 0.5 : 1.0);
}

// Periodic contour lines: e = distance coordinate, lines where e is a multiple
// of the spacing sp, half width w. Coverage; fades to the average coverage when
// the spacing nears a pixel, so dense insets turn into an even grey.
float contourCov(float e, float sp, float w, float fp) {
    float a = abs(fract(e / sp + 0.5) - 0.5) * sp;  // distance to the nearest line
    float cov = lineCov(a, w, fp);
    float avg = clamp(2.0 * w / sp, 0.0, 1.0);
    return mix(cov, avg, smoothstep(0.5, 1.0, fp / sp));
}

// ---------------------------------------------------------------------------
// Face pattern. P is the hit point projected onto the face plane (face frame).
// fp = pixel footprint in the face plane (world units).
// Returns (line brightness, cut-out brightness, halo source)
// ---------------------------------------------------------------------------
const int MAXE = 31;
float g_e[MAXE];      // distance to each other plane's trace (face units)
vec2  g_dir[MAXE];    // inward direction of that trace in the face frame
int   g_ne;
vec3  g_T, g_B;       // face frame axes

void faceEdges(FaceInfo f, vec3 P) {
    // frame
    vec3 up = (abs(f.n.y) < 0.9) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    g_T = normalize(cross(up, f.n));
    g_B = cross(f.n, g_T);
    g_ne = 0;
    for (int j = 0; j < MAXP; j++) {
        if (j >= g_np) break;
        if (j == f.id) continue;
        vec3 nj = g_pl[j].xyz;
        vec3 t = nj - f.n * dot(nj, f.n);
        float lt = length(t);
        if (lt < 1e-3) continue;                   // parallel plane (opposite face)
        float dj = (g_pl[j].w - dot(nj, P)) / lt;  // distance to the trace line, >0 inside
        g_e[g_ne] = dj;
        g_dir[g_ne] = -vec2(dot(t, g_T), dot(t, g_B)) / lt;
        g_ne++;
    }
}

// ---------------------------------------------------------------------------
// Hero contours: nested isolines of a face-local distance field.
// rho = 0 on the cell boundary, 1 at the cell centre. The field is built from
// the warped, twisted, rounded face coordinate, then turned into isolines with
// phase scroll, spacing falloff, a stroke-weight wave and an interference layer.
// ---------------------------------------------------------------------------
const int MAXR = 10;
vec2  g_rn[MAXR];      // inward unit normals of the real edges (face frame)
float g_rr[MAXR];      // centre-to-edge distance of each real edge
int   g_nr;

// polynomial smooth minimum (rounds the corners where two edges meet)
float sminP(float a, float b, float k) {
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(b, a, h) - k * h * (1.0 - h);
}

// guilloche-style warp: stacked sine harmonics, the number of harmonics is a
// float (the next harmonic fades in), animated by the warp phase
vec2 warpField(vec2 x, float scale, float ph, float harm) {
    vec2 w = vec2(0.0);
    float ampSum = 0.0;
    for (int k = 0; k < 4; k++) {
        float fk = float(k);
        float wgt = clamp(harm - fk, 0.0, 1.0);
        wgt = wgt * wgt * (3.0 - 2.0 * wgt);
        if (wgt <= 0.0) break;
        float f = scale * pow(1.6, fk);
        float a = 1.0 / (1.0 + 1.4 * fk);
        float dir = (mod(fk, 2.0) < 0.5) ? 1.0 : -1.0;
        w += wgt * a * vec2(sin(f * x.y + dir * ph + fk * 1.7),
                            sin(f * x.x - dir * ph * 0.8 + fk * 2.3));
        ampSum += wgt * a;
    }
    return w / max(ampSum, 1e-3);
}

// Contour field at face-frame point X (cell centre Cc).
// Returns, in comp.x: rho = 0 on the cell boundary, 1 at the cell centre.
// comp.y: |grad rho| in face units^-1, estimated by the loop (used for the
// stroke width so it stays a constant width in face units under falloff).
// nu = subdivision frequency (integer). For nu > 1 the field folds into the
// subdivision cells: distance to the nearest subdivision line, 0 on the line.
vec2 contourField(vec2 X, vec2 Cc, float rFace, float nu, float warpAmt) {
    vec2 x = X - Cc;
    // twist: rotate around the centre by an angle proportional to the radius
    if (abs(g_twist) > 1e-4) {
        float rr = length(x) / max(rFace, 1e-3);
        float a = g_twist * 4.5 * rr;
        float c = cos(a), sn = sin(a);
        x = vec2(c * x.x - sn * x.y, sn * x.x + c * x.y);
    }
    // domain warp
    if (warpAmt > 1e-4) {
        // keep the warp from folding the domain at high scales: the displacement
        // shrinks as the frequency rises, so the slope stays bounded
        float fEff = g_warpScale * (1.0 + 0.45 * (g_warpHarm - 1.0));
        float foldSafe = 1.0 / (1.0 + 0.22 * max(fEff - 1.5, 0.0));
        x += warpAmt * 0.34 * foldSafe * rFace * warpField(x / max(rFace, 1e-3), g_warpScale, g_warpPh, g_warpHarm);
    }
    vec2 Xw = Cc + x;
    float sub = step(1.001, nu);
    float dPoly = 1e5;
    float dSoft = 1e5;
    float kSoft = 0.22;
    for (int j = 0; j < MAXR; j++) {
        if (j >= g_nr) break;
        float e = g_rr[j] + dot(g_rn[j], Xw - Cc);    // distance to edge j
        float u = e / g_rr[j];                         // 0 on edge, 1 at centre
        float uj;
        if (sub < 0.5) {
            uj = u;
        } else {
            float t = u * nu;
            // distance to the nearest subdivision line, in cell units
            float fr = fract(t);
            uj = 3.0 * min(fr, 1.0 - fr);              // 0 on a line, ~1 at a cell centre-ish
            // the sign of the gradient flips per band; magnitude is what matters
        }
        dPoly = min(dPoly, uj);
        dSoft = (j == 0) ? uj : sminP(dSoft, uj, kSoft);
    }
    // rounded: smooth-min version; circle: radial (only meaningful for nu = 1)
    float dCirc = 1.0 - length(x) / max(rFace, 1e-3);
    float r1 = clamp(g_round * 2.0, 0.0, 1.0);
    float r2 = clamp(g_round * 2.0 - 1.0, 0.0, 1.0) * (1.0 - sub);
    float d = mix(dPoly, dSoft, r1);
    d = mix(d, dCirc, r2);
    return vec2(d, 0.0);
}

float g_isoE = 0.0;
float g_isoD = 1e3;     // distance to the nearest contour, face units
// isoline coverage from a rho field value. fw = footprint of rho (per pixel).
// fp = pixel footprint in face units. The stroke keeps a constant width in
// face units (like the wire), capped relative to the local line spacing.
float isolines(float rho, float fw, float fp, float cellIn, float count, float phase, float widthScale, float strokeMod) {
    // spacing falloff: remap rho so contours bunch toward the centre (+) or the edge (-)
    float k = exp(g_falloff * 1.4);
    float r = clamp(rho, 0.0, 1.2);
    float rr = pow(max(r, 0.0), k);
    float dr = k * pow(max(r, 1e-3), k - 1.0);      // d(rr)/d(rho)
    float e = rr * count + phase;                  // lines at integers
    g_isoE = rr * count;                           // contour depth coordinate (for colour by depth)
    float fwe = max(fw * dr * count, 1e-5);         // footprint of e, per pixel
    float a = abs(fract(e + 0.5) - 0.5);           // distance to nearest line, in line units
    // half width in face units -> line units: rho changes by ~1/cellIn per face unit
    float wFace = 0.0046 * g_lw * widthScale * strokeMod;
    float w = wFace / max(cellIn, 1e-4) * dr * count;
    w = min(w, 0.30);
    g_isoD = a * wFace * widthScale * strokeMod / max(w, 1e-5);   // back to face units
    float aa = fwe;
    float ww = max(w, 0.5 * aa);
    float cov = 1.0 - smoothstep(ww - 0.5 * aa, ww + 0.5 * aa, a);
    cov *= min(1.0, w / ww);
    float avg = clamp(2.0 * w, 0.0, 1.0);
    cov = mix(cov, avg, smoothstep(0.5, 1.0, fwe));
    return cov;
}

// Evaluate the face pattern for one integer frequency nu.
// Coordinates: e_j = distance from the boundary line of edge j (>= 0 inside).
// Normalised u_j = e_j / r_j, r_j = centre-to-edge distance, so u_j = 0 on the
// edge and 1 at the face centre. Subdivision lines parallel to edge j sit at
// u_j = k / nu. The cell's own "distance to its boundary" is the min over j of
// the distance to the nearest subdivision line or edge.
void patternLevel(float nu, vec3 P, FaceInfo f, float fp, float insetOff, vec3 P2, vec3 P3, out float lineOut, out float cutOut, out float haloOut) {
    vec3 C = f.n * f.h;                                            // face centre
    vec2 c2 = vec2(dot(C - P, g_T), dot(C - P, g_B));
    vec2 p2 = vec2(dot(P, g_T), dot(P, g_B));
    vec2 C2 = p2 + c2;                                             // face centre in the face frame
    float dFace = 1e5;
    float rFace = 1e5;
    float rJ[MAXE];
    bool  realE[MAXE];
    for (int j = 0; j < MAXE; j++) {
        rJ[j] = 1.0; realE[j] = false;
        if (j >= g_ne) break;
        rJ[j] = g_e[j] + dot(g_dir[j], c2);                         // centre-to-line distance
    }
    // a trace is a real edge of this face only if the point of the line nearest
    // the centre lies inside every other half-plane (convex face)
    for (int j = 0; j < MAXE; j++) {
        if (j >= g_ne) break;
        if (rJ[j] <= 0.02) continue;
        vec2 M = C2 - g_dir[j] * rJ[j];
        bool ok = true;
        for (int k = 0; k < MAXE; k++) {
            if (k >= g_ne) break;
            if (k == j) continue;
            float ek = g_e[k] + dot(g_dir[k], M - p2);
            if (ek < -0.01 * rJ[j] - 0.002) { ok = false; break; }
        }
        realE[j] = ok;
        if (ok) rFace = min(rFace, rJ[j]);
    }
    rFace = (rFace < 1e4) ? rFace : 0.6;
    for (int j = 0; j < MAXE; j++) {
        if (j >= g_ne) break;
        if (realE[j]) dFace = min(dFace, g_e[j]);
    }
    g_nr = 0;
    for (int j = 0; j < MAXE; j++) {
        if (j >= g_ne) break;
        if (realE[j] && g_nr < MAXR) { g_rn[g_nr] = g_dir[j]; g_rr[g_nr] = rJ[j]; g_nr++; }
    }

    float wLine = 0.0065 * g_lw;                                   // half width, object units
    float wire = 0.0, sub = 0.0, inset = 0.0, cut = 0.0;
    float dCutMin = 1e3;
    g_lDepth = 0.0; g_lIf = 0.0; g_lGD = 1e3; g_lGDi = 1e3; g_lDCut = 1e3;

    // ---- polyhedron edges (wire), dashed / dotted along the edge
    {
        int bj = 0; float bd = 1e5;
        for (int j = 0; j < MAXE; j++) {
            if (j >= g_ne) break;
            if (!realE[j]) continue;
            if (g_e[j] < bd) { bd = g_e[j]; bj = j; }
        }
        vec2 along = vec2(-g_dir[bj].y, g_dir[bj].x);
        float s = dot(vec2(dot(P, g_T), dot(P, g_B)), along);
        float dashMix = clamp(g_dash * 2.0, 0.0, 1.0);              // 0..0.5: solid -> dashed
        float dotMix  = clamp(g_dash * 2.0 - 1.0, 0.0, 1.0);        // 0.5..1: dashed -> dotted
        float per = mix(0.20, 0.085, dotMix);
        float duty = mix(1.0, 0.62, dashMix) * mix(1.0, 0.5, dotMix);
        float fws = fp / per;
        float distToGap = duty * 0.5 - abs(fract(s / per + 0.5) - 0.5);
        float on = clamp(distToGap / max(fws, 1e-4) + 0.5, 0.0, 1.0);
        on = mix(on, duty, smoothstep(0.5, 1.0, fws));
        wire = lineCov(bd, wLine * 1.25, fp) * on;
    }

    // ---- subdivision lines and cell distance
    float dCell = dFace;                                           // distance to the nearest cell boundary
    float subCov = 0.0;
    float uMin = 1e5;                                              // min normalised edge coordinate (0 edge .. 1 centre)
    for (int j = 0; j < MAXE; j++) {
        if (j >= g_ne) break;
        if (!realE[j]) continue;
        float rj = rJ[j];
        float u = g_e[j] / rj;                                     // 0 on edge j, 1 at centre
        uMin = min(uMin, u);
        if (nu > 1.001) {
            float x = u * nu;                                      // subdivision lines at integer x
            float sp = rj / nu;                                    // spacing in face units
            float a = abs(fract(x + 0.5) - 0.5) * sp;              // distance to nearest subdivision line
            // the line at x = 0 is the face edge itself: leave it to the wire
            float notEdge = smoothstep(0.0, 0.35, x);
            float wl = min(wLine * 0.8, 0.10 * sp);          // thin lines when dense: bounded ink coverage
            float c = lineCov(a, wl, fp) * notEdge;
            c = mix(c, clamp(2.0 * wl / sp, 0.0, 1.0), smoothstep(0.5, 1.0, fp / sp));
            subCov = max(subCov, c);
            dCell = min(dCell, a);
        }
    }
    sub = subCov * smoothstep(1.0, 1.3, nu);

    // ---- inset contours (hero): see contourField / isolines above
    float insetHalo = 0.0;
    if (g_inset > 0.001 && g_nr > 0) {
        float warpAmt = clamp(g_warpAmt, 0.0, 1.0);
        float rho  = contourField(p2, C2, rFace, nu, warpAmt).x;
        // footprint of rho: finite differences against the neighbouring pixels'
        // face points (screen derivatives are not valid inside this branch)
        vec2 q2 = vec2(dot(P2, g_T), dot(P2, g_B));
        vec2 q3 = vec2(dot(P3, g_T), dot(P3, g_B));
        float rho2 = contourField(q2, C2, rFace, nu, warpAmt).x;
        float rho3 = contourField(q3, C2, rFace, nu, warpAmt).x;
        float fw = max(abs(rho2 - rho), abs(rho3 - rho));
        fw = max(fw, 1e-5);

        float count = g_insetCount;
        float phase = g_cPhase + insetOff + g_faceOff * g_faceKey;
        // stroke pulse: travelling wave along the contour depth
        float sm = 1.0;
        if (g_strokeAmt > 0.001) {
            sm = 1.0 + g_strokeAmt * 0.85 * sin(TAU * (rho * g_strokeWaves - g_strokePh));
            sm = max(sm, 0.05);
        }
        float cellIn = (nu < 1.5) ? rFace : rFace / nu;
        float c = isolines(rho, fw, fp, cellIn, count, phase, 1.0, sm);
        g_lDepth = g_isoE;
        g_lGD = g_isoD;
        // keep contours off the cell boundary: the gap must cover the stroke's
        // own width in rho units (wide strokes / small cells), or a contour
        // sitting on the boundary leaves its inner half visible
        float wRho = 0.0046 * g_lw * 2.0 / max(cellIn, 1e-4);
        float gap = g_insetGap * 1.5 + wRho;
        c *= smoothstep(gap, gap + 0.6 / count, rho);
        // interference layer: second isoline set, rotated and with a different spacing
        if (g_ifAmt > 0.001) {
            float a = g_ifRot * 1.2;
            float cs = cos(a), sn = sin(a);
            vec2 xr = p2 - C2;
            vec2 Pr = C2 + vec2(cs * xr.x - sn * xr.y, sn * xr.x + cs * xr.y);
            vec2 q2r = C2 + vec2(cs * (q2 - C2).x - sn * (q2 - C2).y, sn * (q2 - C2).x + cs * (q2 - C2).y);
            vec2 q3r = C2 + vec2(cs * (q3 - C2).x - sn * (q3 - C2).y, sn * (q3 - C2).x + cs * (q3 - C2).y);
            float ri  = contourField(Pr, C2, rFace, nu, warpAmt).x;
            float ri2 = contourField(q2r, C2, rFace, nu, warpAmt).x;
            float ri3 = contourField(q3r, C2, rFace, nu, warpAmt).x;
            float fwi = max(max(abs(ri2 - ri), abs(ri3 - ri)), 1e-5);
            float ci = isolines(ri, fwi, fp, cellIn, count * g_ifSpacing, -phase * 0.7 + 0.37, 0.8, sm);
            ci *= smoothstep(gap, gap + 0.6 / count, ri);
            c = max(c, ci * g_ifAmt);
            g_lIf = ci * g_ifAmt;
            g_lGDi = g_isoD;
        }
        inset = c;
    }

    // ---- cut-out windows
    // (a) small outlined triangles tucked into the face corners
    // (b) rosettes: around every lattice point of the subdivision (face corners,
    //     edge points, interior points) the six surrounding triangles are outlined
    //     brighter. Lattice coordinates: x_j = nu * (1 - e_j / r_j) style below.
    {
        // corner triangles
        int j1 = -1, j2 = -1; float d1 = 1e5, d2 = 1e5;
        for (int j = 0; j < MAXE; j++) {
            if (j >= g_ne) break;
            if (!realE[j]) continue;
            if (g_e[j] < d1) { d2 = d1; j2 = j1; d1 = g_e[j]; j1 = j; }
            else if (g_e[j] < d2) { d2 = g_e[j]; j2 = j; }
        }
        float win = 0.0;
        if (j2 >= 0) {
            vec2 n1 = -g_dir[j1], n2 = -g_dir[j2];          // outward normals of the two edges
            float det = n1.x * n2.y - n1.y * n2.x;
            if (abs(det) > 1e-3) {
                // vertex = intersection of the two edge lines
                // line j: dot(X - p2, dir_j) = -e_j  => dot(X, n_j) = dot(p2, n_j) + e_j
                float c1 = dot(p2, n1) + d1;
                float c2l = dot(p2, n2) + d2;
                vec2 V = vec2(c1 * n2.y - c2l * n1.y, n1.x * c2l - n2.x * c1) / det;
                vec2 rel = p2 - V;
                vec2 bis = normalize(g_dir[j1] + g_dir[j2] + vec2(1e-6));
                float along = dot(rel, bis);                 // distance from vertex into the face
                float side = abs(dot(rel, vec2(-bis.y, bis.x)));
                float sz = 0.34 * rFace / sqrt(nu);
                // triangle: along in [0, sz], |side| <= along * tan(half angle)
                float halfTan = side / max(along, 1e-4);
                // outline: distance to the three sides
                float dCut = sz - along;                     // the inner cut
                float dEdge = min(d1, d2);
                float inside = step(along, sz * 1.0) ;
                float dTri = min(dCut, dEdge);
                float ring = lineCov(abs(dTri), wLine * 1.3, fp);
                win = ring * step(0.0, along) * (1.0 - smoothstep(sz, sz + fp * 2.0, along));
                dCutMin = abs(dTri) + max(along - sz, 0.0);
                // also outline the cut itself is included via dCut
            }
        }
        cut = win;

    }

    lineOut = max(wire * g_wire, max(sub * g_subEdge, inset * g_inset));
    g_lWire = wire * g_wire;
    g_lSub = sub * g_subEdge;
    g_lInset = inset * g_inset;
    g_lCut = cut;
    g_lDFace = dFace;
    g_lDCut = dCutMin;
    cutOut = cut;
    // soft halo: exponential falloff from the nearest drawn line features
    float hw = 0.035;
    float halo = 0.0;
    halo = max(halo, exp(-max(dFace, 0.0) / hw) * g_wire * 0.8);
    halo = max(halo, exp(-max(dCell, 0.0) / (hw * 0.7)) * max(g_subEdge * smoothstep(1.0, 1.3, nu), g_inset * 0.6) * 0.6);
    haloOut = halo;
}

vec3 facePattern(vec3 P, FaceInfo f, float fp, float insetOff, vec3 P2, vec3 P3) {
    faceEdges(f, P);
    float n = clamp(g_subdiv, 1.0, 6.0);
    float n0 = floor(n);
    float t = smoothstep(0.0, 1.0, n - n0);
    float l0, c0, l1, c1;
    float h0, h1;
    patternLevel(n0, P, f, fp, insetOff, P2, P3, l0, c0, h0);
    float w0 = g_lWire, s0 = g_lSub, i0 = g_lInset, k0 = g_lCut, d0 = g_lDepth, f0 = g_lIf;
    float gd0 = g_lGD, gi0 = g_lGDi, df0 = g_lDFace, dc0 = g_lDCut;
    float w1 = w0, s1 = s0, i1 = i0, k1 = k0, d1 = d0, f1 = f0;
    float gd1 = gd0, gi1 = gi0, df1 = df0, dc1 = dc0;
    if (t > 0.0) {
        patternLevel(n0 + 1.0, P, f, fp, insetOff, P2, P3, l1, c1, h1);
        w1 = g_lWire; s1 = g_lSub; i1 = g_lInset; k1 = g_lCut; d1 = g_lDepth; f1 = g_lIf;
        gd1 = g_lGD; gi1 = g_lGDi; df1 = g_lDFace; dc1 = g_lDCut;
    }
    else { l1 = l0; c1 = c0; h1 = h0; }
    g_oWire = mix(w0, w1, t); g_oSub = mix(s0, s1, t); g_oInset = mix(i0, i1, t);
    g_oCut = mix(k0, k1, t); g_oDepth = mix(d0, d1, t); g_oIf = mix(f0, f1, t);
    g_oGD = mix(gd0, gd1, t); g_oGDi = mix(gi0, gi1, t); g_oDFace = mix(df0, df1, t); g_oDCut = mix(dc0, dc1, t);
    return vec3(mix(l0, l1, t), mix(c0, c1, t), mix(h0, h1, t));
}


// ---------------------------------------------------------------------------
// Round 3: colour. Hue drivers (colour source), palettes, neon light.
// ---------------------------------------------------------------------------
vec3 g_P = vec3(0.1, 0.55, 1.0), g_S = vec3(1.0, 0.15, 0.65), g_A = vec3(0.55, 1.0, 0.25);
float g_palMode = 0.0, g_src = 0.0, g_spread = 1.0, g_sweepA = 0.0, g_sat = 1.0;
float g_colMix = 1.0;          // 0 = exact Round 2 look (saturation 0)

vec3 hueRot3(vec3 c, float a) {
    const vec3 k = vec3(0.57735027);
    float ca = cos(a);
    return c * ca + cross(k, c) * sin(a) + k * dot(k, c) * (1.0 - ca);
}
vec3 satBoost(vec3 c, float k) {
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    return clamp(mix(vec3(l), c, k), 0.0, 1.0);
}
// full spectrum, hue 0..1 (blue -> magenta -> red -> yellow -> green -> cyan -> blue roughly via HSV)
vec3 spectrumCol(float h) {
    vec3 c = clamp(abs(mod(h * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
    return c * c * (3.0 - 2.0 * c);
}
vec3 grad3(vec3 a, vec3 b, vec3 c, float t) {
    t = fract(t);
    vec3 r = mix(a, b, smoothstep(0.0, 0.5, t));
    r = mix(r, c, smoothstep(0.5, 1.0, t));
    // close the loop back to a
    return r;
}
vec3 palGrad(vec3 c0, vec3 c1, vec3 c2, vec3 c3, float t) {
    // 4-stop looping gradient
    float x = fract(t) * 4.0;
    int i = int(floor(x));
    float f = x - float(i);
    f = f * f * (3.0 - 2.0 * f);
    if (i == 0) return mix(c0, c1, f);
    if (i == 1) return mix(c1, c2, f);
    if (i == 2) return mix(c2, c3, f);
    return mix(c3, c0, f);
}
vec3 paletteAt(float h) {
    float m = clamp(g_palMode, 0.0, 5.0);
    vec3 cols[6];
    cols[0] = spectrumCol(h);
    // neon duotone: primary <-> secondary, smooth ping-pong with a bright blend in between
    {
        float t = 0.5 - 0.5 * cos(TAU * h);
        vec3 d = mix(g_P, g_S, t);
        cols[1] = satBoost(d, 1.2);
    }
    // fire: deep red -> orange -> yellow -> white-yellow
    cols[2] = palGrad(vec3(0.55, 0.02, 0.02), vec3(1.0, 0.25, 0.02), vec3(1.0, 0.62, 0.05), vec3(1.0, 0.92, 0.45), h);
    // ice: deep blue -> cyan -> white-blue -> teal
    cols[3] = palGrad(vec3(0.05, 0.12, 0.75), vec3(0.0, 0.65, 1.0), vec3(0.75, 0.95, 1.0), vec3(0.1, 0.9, 0.8), h);
    // acid: accent-driven greens / magentas / yellows
    {
        vec3 a = satBoost(g_A, 1.3);
        vec3 b = satBoost(hueRot3(g_A, 2.1), 1.3);
        vec3 c = satBoost(hueRot3(g_A, -2.1), 1.3);
        cols[4] = palGrad(a, b, vec3(1.0, 1.0, 0.1), c, h);
    }
    // vaporwave: pink, purple, cyan, peach
    cols[5] = palGrad(vec3(1.0, 0.25, 0.75), vec3(0.55, 0.25, 1.0), vec3(0.15, 0.9, 1.0), vec3(1.0, 0.62, 0.55), h);
    float i0 = floor(m);
    float t = m - i0;
    t = t * t * (3.0 - 2.0 * t);
    int a = int(i0);
    vec3 c = cols[0];
    for (int k = 0; k < 6; k++) {
        if (k == a) c = cols[k];
    }
    vec3 c2 = c;
    for (int k = 0; k < 6; k++) {
        if (k == a + 1 && k < 6) c2 = cols[k];
    }
    return mix(c, c2, t);
}

vec3 lightColour(float h);
// hue driver. scr = screen uv (y units), depth = contour depth coordinate,
// faceKey = per-face hash, ndv = dot(normal, view), faceN = face normal.
// Returns a HUE for sources that are continuous, but the colour itself is
// produced by sourceColour() below, which crossfades COLOURS, never hues:
// hues that wrap (the screen-angle source jumps by 1 across the ray pointing
// left from the centre) would otherwise mix into a visible seam.
float hueDriver(vec2 scr, float depth, float faceKey, float ndv, vec3 faceN) {
    // kept for callers that only need the screen-sweep hue (continuous)
    float ang = g_sweepA * TAU;
    float aspect = iResolution.x / iResolution.y;
    float x = dot(scr, vec2(cos(ang), sin(ang)));
    return (x / max(aspect, 1.0) + 0.5) * g_spread + g_hueBase;
}

// colour of one source for hue offset hoff (edge / cut / dust offsets)
vec3 sourceColour(int k, vec2 scr, float depth, float faceKey, float ndv, vec3 faceN, float hoff) {
    float aspect = iResolution.x / iResolution.y;
    float base = g_hueBase + hoff;
    if (k <= 0) {
        float ang = g_sweepA * TAU;
        float x = dot(scr, vec2(cos(ang), sin(ang)));
        return lightColour((x / max(aspect, 1.0) + 0.5) * g_spread + base);
    }
    if (k == 1) {
        // screen angle: atan jumps by a full turn across the leftward ray. The
        // palette is periodic with period 1, so the colour is continuous only if
        // the number of hue cycles around the circle is a whole number. Evaluate
        // the two neighbouring whole numbers of cycles and crossfade the colours.
        float t = atan(scr.y, scr.x) / TAU;                  // -0.5 .. 0.5
        float sp = max(g_spread, 0.0);
        float n0 = floor(sp);
        float f = sp - n0;
        f = f * f * (3.0 - 2.0 * f);
        vec3 c0 = lightColour(t * n0 + base);
        vec3 c1 = lightColour(t * (n0 + 1.0) + base);
        return mix(c0, c1, f);
    }
    if (k == 2) return lightColour(depth / max(g_insetCount, 1.0) * g_spread + base);
    if (k == 3) return lightColour(faceKey * g_spread + base);
    return lightColour(((1.0 - ndv) * 1.2 + 0.15 * faceN.y + 0.1 * faceN.x) * g_spread + base);
}

// crossfaded colour of the selected Colour Source (crossfade in colour space)
vec3 driverColour(vec2 scr, float depth, float faceKey, float ndv, vec3 faceN, float hoff) {
    float src = clamp(g_src, 0.0, 4.0);
    float i0 = floor(src);
    float t = src - i0;
    t = t * t * (3.0 - 2.0 * t);
    int a = int(i0);
    vec3 c = sourceColour(a, scr, depth, faceKey, ndv, faceN, hoff);
    if (t > 0.0 && a < 4) {
        vec3 c2 = sourceColour(a + 1, scr, depth, faceKey, ndv, faceN, hoff);
        c = mix(c, c2, t);
    }
    return c;
}

vec3 lightColour(float h) {
    vec3 c = paletteAt(h);
    // saturation: 0 = white, >1 pushes further
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(l), c, g_sat);
    return max(c, 0.0);
}

// ---------------------------------------------------------------------------
// Dust: a loose spherical cloud of points orbiting the shape, some streaking.
// Analytic: each point is a small screen-space disc (plus a short streak along
// its orbital motion), accumulated additively. DUST_N points, constant bound.
// ---------------------------------------------------------------------------
float dustLayer(vec3 ro, vec3 rd, float tFront, bool hasFront, float pix, float t) {
    float acc = 0.0;
    float Rc = u_dustRadius * g_size;
    // bounding sphere of the cloud
    float b = dot(ro, rd);
    float c = dot(ro, ro) - Rc * Rc * 1.35 * 1.35;
    float disc = b * b - c;
    if (disc < 0.0) return 0.0;
    float golden = PI * (3.0 - sqrt(5.0));
    float burst = 1.0;
    for (int i = 0; i < DUST_N; i++) {
        float fi = float(i);
        float yy = 1.0 - 2.0 * (fi + 0.5) / float(DUST_N);
        float rr = sqrt(max(1.0 - yy * yy, 0.0));
        float th = golden * fi;
        vec3 d = vec3(cos(th) * rr, yy, sin(th) * rr);
        float h1 = hash13(vec3(fi, 1.7, 3.1));
        float h2 = hash13(vec3(fi, 5.3, 2.2));
        float h3 = hash13(vec3(fi, 9.1, 7.7));
        float rad = Rc * (0.72 + 0.55 * h1) * (1.0 + 0.25 * g_dustBurst);
        // orbit: rotate around a tilted axis, each point at its own rate
        float ang = t * (0.6 + 0.8 * h2) + h3 * TAU;
        float ca = cos(ang), sa = sin(ang);
        vec3 p = vec3(ca * d.x + sa * d.z, d.y, -sa * d.x + ca * d.z) * rad;
        p.xz = mat2(0.96, -0.28, 0.28, 0.96) * p.xz;
        // depth test against the solid shell
        vec3 oc = p - ro;
        float tp = dot(oc, rd);
        if (tp < 0.05) continue;
        if (hasFront && tp > tFront && u_shellOpacity > 0.5) continue;
        vec3 perp = oc - rd * tp;
        float dist = length(perp);
        float size = pix * tp * (1.3 + 1.4 * h2);
        float g = 1.0 - smoothstep(size * 0.3, size * 1.6, dist);
        // streak: a few points smear along their motion
        float streak = smoothstep(0.82, 1.0, h3);
        if (streak > 0.0) {
            vec3 vel = normalize(vec3(-sa * d.x + ca * d.z - d.x, 0.0, 0.0) + vec3(0.0, 0.0, 1.0) * 0.0 + vec3(-d.z, 0.0, d.x));
            // distance to a short segment centred on p along vel
            float along = dot(perp, vel - rd * dot(vel, rd));
            float seg = clamp(along, -0.05 * Rc * streak, 0.05 * Rc * streak);
            float ds = length(perp - (vel - rd * dot(vel, rd)) * seg);
            g = max(g, (1.0 - smoothstep(size * 0.2, size * 1.0, ds)) * 0.6 * streak);
        }
        float bright = 0.45 + 0.55 * h1;
        float occ = (hasFront && tp > tFront) ? (1.0 - u_shellOpacity) * 0.6 : 1.0;
        acc += g * bright * occ * (1.0 + 0.8 * g_dustBurst);
    }
    return acc;
}

// ---------------------------------------------------------------------------
void main() {
    vec2 frag = gl_FragCoord.xy;
    vec2 uv = (frag - 0.5 * iResolution.xy) / iResolution.y;

    // ======================= AUDIO HOOKS BLOCK =============================
    // Neutral values = the approved silent look. Preview Pulse drives some of
    // them so the motion can be judged before the audio pass.
    float pv = clamp(u_previewPulse, 0.0, 1.0);
    float morphPulse = 0.0;          // AUDIO_HOOK: morphPulse - pushes Shape Morph forward by up to +0.5, 0..1 (smooth, build-ups)
    float lineFlash  = pv * pv;      // AUDIO_HOOK: lineFlash - line brightness flash, 0..1 (snappy, beat)
    float dustBurst  = pv;                      // AUDIO_HOOK: dustBurst - dust brightens and the cloud swells outward, 0..1 (snappy, beat)
    float spinBoost  = 0.0;          // AUDIO_HOOK: spinBoost - extra spin (adds up to 0.6 rad, bounded offset, never reverses the phase), 0..1 (smooth, bass)
    float insetShift = 0.0;          // AUDIO_HOOK: insetShift - slides the inset contours inward by up to one spacing, 0..1 (smooth, mids)
    float contourPulse = 0.0;        // AUDIO_HOOK: contourPulse - contour phase kick (slides contours inward by up to one spacing), 0..1 (snappy, beat)
    float warpPulse    = 0.0;        // AUDIO_HOOK: warpPulse - adds up to +0.5 domain warp amount, 0..1 (smooth, mids)
    float twistPulse   = 0.0;        // AUDIO_HOOK: twistPulse - adds up to +0.5 contour twist, 0..1 (smooth, slow)
    float strokePulse  = 0.0;        // AUDIO_HOOK: strokePulse - adds up to +0.6 stroke-weight pulse amount, 0..1 (snappy, beat)
    // =======================================================================

    // ---- auto morph: slowly cycles shape, subdivision and sphericity when its speed > 0
    float autoW = smoothstep(0.0, 0.05, u_autoMorph);
    float ap = u_autoMorphPhase * 0.25;
    float shapeM = u_shapeMorph + autoW * 2.0 * (1.0 - cos(TAU * ap)) * 0.0 + autoW * 4.0 * (0.5 - 0.5 * cos(TAU * ap));
    shapeM = shapeM + 0.5 * clamp(morphPulse, 0.0, 1.0);
    // ping-pong 0..4 by folding the sum back into range
    shapeM = abs(mod(shapeM, 8.0) - 4.0) ;
    shapeM = 4.0 - abs(mod(shapeM + 4.0, 8.0) - 4.0);
    float subdiv = u_subdiv + autoW * 2.5 * (0.5 - 0.5 * cos(TAU * ap * 0.7 + 1.0));
    float spher  = clamp(u_sphericity + autoW * 0.5 * (0.5 - 0.5 * sin(TAU * ap * 0.5)), 0.0, 1.0);

    g_size = clamp(u_size, 0.5, 1.5) * fitScale(shapeM);
    g_sph = spher;
    buildPlanes(shapeM);
    g_Rs = 1.12;                                   // sphere radius of the sphericity blend
    g_Rout = 3.2;                                  // safe bound (tetra vertices reach ~3)

    float spin = TAU * 0.25 * u_spinPhase + 0.6 * clamp(spinBoost, 0.0, 1.0);
    g_rot = rotX(0.42) * rotY(spin);

    g_subdiv = clamp(subdiv, 1.0, 6.0);
    g_wire = clamp(u_wireAmount, 0.0, 1.0);
    g_dash = clamp(u_dash, 0.0, 1.0);
    g_subEdge = clamp(u_subEdgeAmount, 0.0, 1.0);
    g_inset = clamp(u_insetAmount, 0.0, 1.0);
    g_insetCount = clamp(u_insetCount, 1.0, 12.0);
    g_insetGap = clamp(u_insetGap, 0.0, 0.4);
    g_cut = clamp(u_cutoutAmount, 0.0, 1.0);
    g_lw = clamp(u_lineWidth, 0.3, 3.0);
    g_lineGain = 1.0 + 1.2 * clamp(lineFlash, 0.0, 1.0);
    g_dustBurst = clamp(dustBurst, 0.0, 1.0);
    g_insetOff = clamp(insetShift, 0.0, 1.0);
    float insetOff = g_insetOff + clamp(contourPulse, 0.0, 1.0);
    g_cPhase = u_contourPhase + 0.0;
    g_falloff = clamp(u_spacingFalloff, -1.0, 1.0);
    g_strokeAmt = clamp(u_strokePulse + 0.6 * clamp(strokePulse, 0.0, 1.0), 0.0, 1.0);
    g_strokeWaves = clamp(u_strokeWaves, 0.5, 8.0);
    g_strokePh = u_strokePhase;
    g_warpAmt = clamp(u_warpAmount + 0.5 * clamp(warpPulse, 0.0, 1.0), 0.0, 1.0);
    g_warpScale = clamp(u_warpScale, 0.5, 6.0);
    g_warpPh = TAU * u_warpPhase;
    g_warpHarm = clamp(u_warpHarmonics, 1.0, 4.0);
    g_twist = clamp(u_contourTwist + 0.5 * clamp(twistPulse, -1.0, 1.0), -1.5, 1.5);
    g_round = clamp(u_contourRound, 0.0, 1.0);
    g_faceOff = clamp(u_faceOffset, 0.0, 1.0);
    g_ifAmt = clamp(u_interfAmount, 0.0, 1.0);
    g_ifSpacing = clamp(u_interfSpacing, 0.5, 2.0);
    g_ifRot = clamp(u_interfRotation, -1.0, 1.0);

    // ---- Round 3 colour setup
    float hueKick   = 0.0;   // AUDIO_HOOK: hueKick - jumps the hue by up to +0.25, 0..1 (snappy, beat)
    float glowPulse = 0.0;   // AUDIO_HOOK: glowPulse - adds up to +1.0 neon glow amount, 0..1 (snappy, beat)
    float chromaPulse = 0.0; // AUDIO_HOOK: chromaPulse - adds up to +0.5 chromatic fringe, 0..1 (snappy, beat)
    g_sat = clamp(u_saturation, 0.0, 1.5);
    g_colMix = smoothstep(0.0, 0.06, g_sat);
    g_palMode = clamp(u_paletteMode, 0.0, 5.0);
    g_src = clamp(u_colorSource, 0.0, 4.0);
    g_spread = clamp(u_hueSpread, 0.0, 6.0);
    g_sweepA = u_sweepAngle;
    g_hueBase = u_hueShift + u_hueCyclePhase + 0.25 * clamp(hueKick, 0.0, 1.0);
    g_P = max(u_primaryColor, 0.0);
    g_S = max(u_secondaryColor, 0.0);
    g_A = max(u_accentColor, 0.0);
    g_chroma = clamp(u_chromaSplit + 0.5 * clamp(chromaPulse, 0.0, 1.0), 0.0, 1.5) * g_colMix;
    g_scr = uv;
    float glowAmt = clamp(u_neonGlow + clamp(glowPulse, 0.0, 1.0), 0.0, 4.0);

    // ---- camera: slow orbit, always outside the bounding sphere
    float orb = TAU * 0.25 * u_orbitPhase;
    float cd = clamp(u_camDist, 3.2, 9.0);
    vec3 ro = vec3(sin(orb) * cd, 0.18 * cd, cos(orb) * cd);
    vec3 fwd = normalize(-ro);
    vec3 side = normalize(cross(fwd, vec3(0.0, 1.0, 0.0)));
    vec3 up = cross(side, fwd);
    float focal = 1.6;
    vec3 rd = normalize(fwd * focal + side * uv.x + up * uv.y);
    float pix = 1.0 / (iResolution.y * focal);

    // ---- bounding sphere cull
    float tb = dot(ro, rd);
    float Rout = g_Rout * g_size;
    float discB = tb * tb - (dot(ro, ro) - Rout * Rout);
    bool hit = false;
    float tHit = 0.0;
    int steps = 0;
    int maxSteps = int(mix(48.0, 160.0, clamp(u_quality, 0.0, 1.0)));
    float tExit = 0.0;
    if (discB > 0.0) {
        float sq = sqrt(discB);
        float t = max(-tb - sq, 0.01);          // tb = dot(ro, rd) is negative: camera looks toward the origin
        tExit = -tb + sq;
        for (int i = 0; i < STEP_CAP; i++) {
            if (i >= maxSteps) break;
            steps = i;
            float d = map(ro + rd * t).x;
            if (d < 0.0004 * t + 0.0002) { hit = true; tHit = t; break; }
            t += d * 0.9;
            if (t > tExit) break;
        }
        if (!hit && t < tExit && t <= tExit) {
            // ran out of steps inside the bound: only a hit if we are on the surface
            if (map(ro + rd * t).x < 0.01) { hit = true; tHit = t; }
        }
    }

    // Face point of the front hit, computed for every pixel (misses get 0) so the
    // screen derivatives below are in uniform control flow (9.17.2).
    vec3 Pf = vec3(0.0);
    if (hit) {
        vec3 pos0 = ro + rd * tHit;
        vec3 q0 = g_rot * (pos0 / g_size);
        FaceInfo f0;
        findFace(q0, f0);
        Pf = q0 * (f0.h / max(dot(f0.n, q0), 0.05));
    }
    vec3 PfDx = dFdx(Pf);
    vec3 PfDy = dFdy(Pf);

    vec3 col = vec3(0.0);
    float shellOp = clamp(u_shellOpacity, 0.0, 1.0);

    if (hit) {
        vec3 pos = ro + rd * tHit;
        vec3 q = g_rot * (pos / g_size);
        FaceInfo f;
        findFace(q, f);
        // project the hit radially onto the face plane (carries the pattern out to the sphere)
        float dq = dot(f.n, q);
        vec3 P = q * (f.h / max(dq, 0.05));
        float fp = max(length(PfDx), length(PfDy)) * 0.75;
        g_faceKey = hash13(floor(f.n * 64.0 + 0.5) / 64.0 * 7.0 + 3.0);

        vec3 pat = facePattern(P, f, fp, insetOff, P + PfDx, P + PfDy);
        float lines = max(pat.x, pat.y * g_cut * 1.0);
        float cutB = pat.y * g_cut;
        // Round 3: keep the centre sample's parts, and evaluate the pattern at
        // two screen-space offsets for the chromatic fringe (R and B channels)
        float cWire = g_oWire, cSub = g_oSub, cInset = g_oInset, cCut = g_oCut * g_cut;
        float cDepth = g_oDepth, cIf = g_oIf, cGD = g_oGD, cGDi = g_oGDi, cDFace = g_oDFace, cDCut = g_oDCut;
        float cHalo = pat.z;
        float rWire = cWire, rSub = cSub, rInset = cInset, rCut = cCut, rDepth = cDepth;
        float bWire = cWire, bSub = cSub, bInset = cInset, bCut = cCut, bDepth = cDepth;
        if (g_chroma > 0.001) {
            vec3 off = (PfDx + PfDy * 0.35) * (1.0 + 7.0 * g_chroma);
            faceEdges(f, P + off);
            facePattern(P + off, f, fp, insetOff, P + off + PfDx, P + off + PfDy);
            rWire = g_oWire; rSub = g_oSub; rInset = g_oInset; rCut = g_oCut * g_cut; rDepth = g_oDepth;
            facePattern(P - off, f, fp, insetOff, P - off + PfDx, P - off + PfDy);
            bWire = g_oWire; bSub = g_oSub; bInset = g_oInset; bCut = g_oCut * g_cut; bDepth = g_oDepth;
            faceEdges(f, P);
        }

        // normal
        float e = 0.0008 * clamp(tHit, 1.0, 10.0);
        vec2 k = vec2(1.0, -1.0);
        vec3 n = normalize(k.xyy * map(pos + k.xyy * e).x + k.yyx * map(pos + k.yyx * e).x +
                           k.yxy * map(pos + k.yxy * e).x + k.xxx * map(pos + k.xxx * e).x);

        // subtle shell shading
        vec3 L = normalize(vec3(-0.5, 0.7, 0.5));
        float dif = max(dot(n, L), 0.0);
        float fres = pow(1.0 - max(dot(n, -rd), 0.0), 3.0);
        float shade = clamp(u_shellShade, 0.0, 1.0);
        vec3 shell = vec3(0.012 + 0.055 * dif * shade + 0.075 * fres * shade);

        // back faces, visible through a see-through shell
        vec3 backLines = vec3(0.0);
        if (shellOp < 0.999) {
            float t2 = tHit + 0.01;
            bool back = false;
            float tb2 = t2;
            // march through the inside until we leave it
            bool inside = true;
            for (int i = 0; i < 96; i++) {
                float d = map(ro + rd * t2).x;
                if (d > 0.0 && t2 > tHit + 0.02) { inside = false; break; }
                t2 += max(-d, 0.004) * 0.9 + 0.002;
                if (t2 > tExit) break;
            }
            if (!inside) {
                // refine: step back to the exit crossing
                tb2 = t2;
                back = true;
            }
            if (back) {
                vec3 pb = ro + rd * tb2;
                vec3 qb = g_rot * (pb / g_size);
                FaceInfo fb;
                findFace(qb, fb);
                float dqb = dot(fb.n, qb);
                vec3 Pb = qb * (fb.h / max(dqb, 0.05));
                float fpb = pix * tb2 / max(abs(dot(normalize(qb), rd)), 0.15) / g_size;
                vec3 patb = facePattern(Pb, fb, fpb, insetOff, Pb + PfDx, Pb + PfDy);
                backLines = vec3(patb.x * 0.45 + patb.y * 0.6);
            }
        }

        vec3 front = vec3(lines) * g_lineGain;
        vec3 colOld = shell * shellOp + front + backLines * (1.0 - shellOp);
        colOld += vec3(pat.z * 0.35 * clamp(u_lineGlow, 0.0, 2.0) * g_lineGain);

        // ---- Round 3 coloured light
        float ndv = max(dot(n, -rd), 0.0);
        float inten = clamp(u_lineIntensity, 0.0, 4.0) * g_lineGain;
        float whiten = clamp(u_coreWhiten, 0.0, 1.0);
        float hueC = u_cutHueOffset;
        float hueE = u_edgeHueOffset;

        // line light: additive contours, edges and cut-outs, each with its own hue offset
        vec3 cIns = driverColour(uv, cDepth, g_faceKey, ndv, f.n, 0.0);
        vec3 cEdg = driverColour(uv, cDepth, g_faceKey, ndv, f.n, hueE);
        vec3 cCutC = driverColour(uv, cDepth, g_faceKey, ndv, f.n, hueC);
        float eCovC = max(cWire, cSub);
        vec3 Lc = cIns * cInset * 1.15 + cEdg * eCovC * 1.1 + cCutC * cCut;
        float covAll = max(max(cInset, eCovC), cCut);
        // hot cores: the middle of a line goes toward white
        float core = whiten * smoothstep(0.35, 1.0, covAll);
        Lc = mix(Lc, vec3(1.0, 0.97, 0.92) * max(max(Lc.r, Lc.g), Lc.b) * 1.15, core);
        vec3 lineLight = Lc;
        if (g_chroma > 0.001) {
            // chromatic fringe: the R and B channels take the line coverage from
            // the offset samples, G from the centre, so edges split into colour
            float covR = rInset * 1.15 + max(rWire, rSub) * 1.1 + rCut;
            float covG = cInset * 1.15 + eCovC * 1.1 + cCut;
            float covB = bInset * 1.15 + max(bWire, bSub) * 1.1 + bCut;
            vec3 tint = Lc / max(covG, 1e-3);
            vec3 split = tint * vec3(covR, covG, covB);
            // keep the centre brightness, add the coloured edge split
            lineLight = mix(Lc, split, clamp(g_chroma, 0.0, 1.0));
        }
        lineLight *= inten;

        // ---- neon glow: tinted halos around contours, edges and cut-outs
        float rad = 0.022 * clamp(u_glowRadius, 0.1, 4.0);
        float gIns = exp(-cGD / rad) * step(0.001, g_inset) * g_inset;
        // fade the contour halo where the contours themselves fade into the average (dense / sub-pixel)
        float gIf = exp(-cGDi / rad) * step(0.001, g_ifAmt) * g_inset * g_ifAmt * 0.6;
        float gEdge = exp(-max(cDFace, 0.0) / (rad * 1.2)) * g_wire;
        float gCut = exp(-cDCut / (rad * 0.9)) * g_cut * step(cDCut, 1e2);
        vec3 tintIns = driverColour(uv, cDepth, g_faceKey, ndv, f.n, 0.0);
        vec3 tintEdg = driverColour(uv, cDepth, g_faceKey, ndv, f.n, hueE);
        vec3 tintCut = driverColour(uv, cDepth, g_faceKey, ndv, f.n, hueC);
        float haloTint = clamp(u_haloTint, 0.0, 1.0);
        tintIns = mix(vec3(1.0), tintIns, haloTint);
        tintEdg = mix(vec3(1.0), tintEdg, haloTint);
        tintCut = mix(vec3(1.0), tintCut, haloTint);
        // wide soft bloom: second, broader exponential
        float wide = 3.2;
        float bIns = exp(-cGD / (rad * wide)) * g_inset * step(0.001, g_inset);
        float bEdge = exp(-max(cDFace, 0.0) / (rad * wide)) * g_wire;
        vec3 glow = tintIns * (gIns * 0.55 + gIf * 0.4 + bIns * 0.22)
                  + tintEdg * (gEdge * 0.6 + bEdge * 0.22)
                  + tintCut * gCut * 0.45;
        // the old halo, tinted, keeps the Round 2 softness as a base
        glow += tintIns * cHalo * 0.25 * clamp(u_lineGlow, 0.0, 2.0);
        glow *= glowAmt * g_lineGain;

        // ---- shell: near-black, faint tinted reflection of the line colour
        float st = clamp(u_shellTint, 0.0, 1.0);
        vec3 shellTintCol = mix(vec3(1.0), tintIns, 0.85);
        vec3 shellC = shell * (1.0 - 0.35 * st) + shellTintCol * st * (0.012 + 0.05 * dif * shade + 0.10 * fres * shade);
        // faint reflection of the lines in the dark shell: a soft wash of the glow
        shellC += shellTintCol * st * 0.06 * (gIns + gEdge);

        vec3 colNew = shellC * shellOp + lineLight + glow * mix(0.35, 1.0, shellOp) + backLines * (1.0 - shellOp) * tintIns;
        col = mix(colOld, colNew, g_colMix);
        if (u_debugView == 2) {
            float id = float(f.id);
            col = 0.35 + 0.65 * cos(id * 2.4 + vec3(0.0, 2.1, 4.2));
            col *= 0.6 + 0.4 * lines;
        }
    }

    // ---- spectral backlight behind the object (dark core behind it)
    float bl = clamp(u_backlight, 0.0, 1.0) * g_colMix;
    if (bl > 0.001) {
        float bs = clamp(u_backlightSize, 0.3, 3.0);
        float r = length(uv);
        float ang = atan(uv.y, uv.x) / TAU + 0.5;
        float hB = (uv.x / max(iResolution.x / iResolution.y, 1.0) + 0.5) * g_spread + g_hueBase;
        vec3 cb = lightColour(hB + 0.08 * sin(ang * TAU * 2.0));
        float halo = exp(-r / (0.55 * bs)) * (0.55 + 0.45 * sin(ang * TAU * 3.0 + g_hueBase * TAU) * 0.5 + 0.25);
        // dark core: the glow is strongest in a ring around the object, faint in the very centre
        float ring = smoothstep(0.05, 0.45 * bs, r);
        float rays = 0.75 + 0.25 * sin(ang * TAU * 12.0 + r * 6.0);
        vec3 bg = cb * halo * mix(0.35, 1.0, ring) * rays;
        // behind the solid shell only the outside shows; see-through shell lets it through dimmed
        float vis = hit ? (1.0 - shellOp) * 0.5 : 1.0;
        col += bg * bl * 0.9 * vis;
    }

    // ---- dust
    float dustAmt = clamp(u_dustAmount, 0.0, 1.0);
    if (dustAmt > 0.001) {
        float dph = TAU * 0.3 * u_dustPhase;
        float dd = dustLayer(ro, rd, tHit, hit, pix, dph);
        float dGain = dd * dustAmt * (0.8 + 0.6 * clamp(dustBurst, 0.0, 1.0));
        float dVar = clamp(u_dustColorVar, 0.0, 1.0) * 0.35 * sin(uv.x * 23.0 - uv.y * 17.0);
        vec3 dustLight = driverColour(uv, 0.0, 0.5 + 0.5 * sin(uv.x * 9.0 + uv.y * 7.0), 1.0, vec3(0.0, 1.0, 0.0), u_dustHueOffset + dVar);
        vec3 dustCol = mix(vec3(1.0), dustLight, g_colMix);
        col += dustCol * dGain * mix(1.0, 1.25, g_colMix);
        // dust glow
        col += mix(vec3(0.0), dustLight * dGain * 0.35 * glowAmt, g_colMix);
    }

    if (u_debugView == 1) {
        float s = float(steps) / float(maxSteps);
        col = mix(vec3(0.0, 0.1, 0.4), vec3(1.0, 0.2, 0.0), s);
    }

    col *= u_exposure;
    // soft shoulder on the coloured light: overlaps glow without clipping harshly.
    // Blended in by g_colMix so saturation 0 is exactly the Round 2 output.
    float tm = clamp(u_tonemap, 0.0, 1.0);
    vec3 mapped = col / (1.0 + max(col - 0.75, 0.0) * 0.9);
    mapped = mix(col, mapped, tm);
    col = mix(col, mapped, g_colMix);
    FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
