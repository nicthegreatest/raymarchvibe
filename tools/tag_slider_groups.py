#!/usr/bin/env python3
"""Tag every Perform-panel slider in the shaders with an explicit "group" (stdlib only).

The app (src/SliderGroups.cpp) sorts every parsed uniform into one of nine Perform-panel
sections, shown in this order: Colour, Look, Shape, Motion, Camera, Audio, Quality, Debug,
Other. A "group" key in the uniform's JSON comment overrides the app's substring guess
(Look and Shape are assigned only by that key; the guess never picks them). This tool
decides the group from a fixed, documented rulebook and writes it into the .frag files,
so nobody tags sliders by hand and the guess is never used.

  What each group means (this is the contract for new shaders too)
    Colour   colour identity: palette and colour pickers, hue, tint, saturation, contrast,
             gamma, iridescence, gradient, colour cycle, invert, posterize.
    Look     lighting and atmosphere: glow, bloom, exposure, fog, haze, sheen, shadows,
             reflections, grain, specular, metal, opacity, shafts, trails.
    Shape    scene and shape content: counts, density, size, scale, thickness, radius,
             layers, segments, folds, complexity, length, height.
    Motion   anything that MOVES (and is not a camera rig): speeds, rates, time, rotation,
             warp, twist, flow, drift, morph, ripple. A zoom *speed* that is not a camera
             control stays here.
    Camera   the view: cam/camera/FOV, camera height and angle, pan, orbit, and a bare
             Zoom that changes the view. Bare "height" (nave height, bar height) is Shape.
    Audio    how the music drives the shader: reactivity, sensitivity, beat threshold,
             bass/mid/treble gains, trip intensity, pulse strength.
    Quality  performance / fidelity: ray steps, iterations, epsilon, samples, max distance,
             shadow steps, recursion, detail, AA, quality levels, dither.
    Debug    Debug View, show-normals and other debug overlays.
    Other    seeds, toggles and enables, plus anything unmatched.

  Rule order is the contract: for each uniform the FIRST rule below that matches wins.
  Matching is on whole word tokens built from the label (text in parentheses ignored) plus the
  uniform name (u_ prefix dropped, camelCase / snake_case split), so "triangle" is not "angle",
  "samples" is not "amp", "middle" is not "mid" and "timeout" is not "time".

Usage (run from the repo root):
    python3 tools/tag_slider_groups.py                 # dry run: table of every slider, rule matched, app guess
    python3 tools/tag_slider_groups.py --apply         # write "group" into the .frag files
    python3 tools/tag_slider_groups.py --apply --force # also re-decide sliders that already carry a group
    python3 tools/tag_slider_groups.py --check         # lint: exit 1 if any slider lacks a valid explicit group
    # --check also prints non-failing WARNINGs for:
    #   - int (or int()-cast) recursion/iteration/segment/fold sliders that will snap
    #   - rate sliders still multiplied by iTime (u_speed is already applied to the clock;
    #     other float rates should use drivesPhase). Vec rates cannot and are skipped.
    python3 tools/tag_slider_groups.py shaders/foo.frag ... # limit to some files/dirs (default: shaders/)
Add --quiet to print only the summary (and problems).
Exit code 0 = fine (in --check mode: every slider has a valid group; snap and rate-time
warnings do not fail the check).
"""
import argparse, json, os, re, sys

# ---------------------------------------------------------------------------------------------
# RULE TABLE. First match wins. (rule id, group, regex on the space-joined lowercase tokens).
# Tokens look like " camera speed " so \b works as a whole-word test. Edit here, nowhere else.
# ---------------------------------------------------------------------------------------------
GROUPS = ["Colour", "Look", "Shape", "Motion", "Camera", "Audio", "Quality", "Debug", "Other"]  # app display order

RULES = [
    # 1. Music-driven controls. Beats everything else ("Audio Pulse", "Audio Speed" stay Audio).
    ("audio",        "Audio",   r"audio|bass|treb\w*|mids?|beats?|react\w*|sens|sensitivity|fft|spectrum|punch|trip|amp|amplitude|kick|volume|loudness"),
    # 2. Performance / fidelity (before Motion/Look so Shadow Quality, Step Size, recursion and detail stay Quality).
    ("quality",      "Quality", r"steps?|iters?|iterations?|epsilon|eps|samples?|march\w*|quality|lod|aa|antialiasing|precision|resolution|max dist\w*|step size|ray detail|recursion\w*|detail|dither\w*"),
    # 3. Colour identity (before Motion so "Hue Cycle Speed" is Colour, not Motion).
    ("colour",       "Colour",  r"colou?rs?|palette|hue|tint|saturation|vibrance|chroma|brightness|contrast|gamma|tone\w*|aces|iridescen\w*|gradient|background|bg|invert|levels|posteriz\w*"),
    # 4. Camera, before Motion. Whole-token cam/camera/fov; pan and orbit are camera controls in this repo.
    #    Bare height is Shape (Nave Height, Bar Height). Zoom is decided after Motion.
    ("camera",       "Camera",  r"cam|camera|fov|pan|orbit"),
    # 5. Movement / animation. "Zoom Speed" lands here via speed; a bare Zoom is the next rule.
    ("motion",       "Motion",  r"speeds?|rate|time|rot\w*|spin|warp\w*|twist\w*|flow|morph\w*|drift|melt|writhe|churn|scroll|sway|wobble|ripples?|turbulence|anim\w*|motion|oscillat\w*|angle|yaw|pitch|roll|travel|velocity"),
    # 6. A zoom that did not match as a speed/rate is a view zoom (Camera).
    ("camera-zoom",  "Camera",  r"zoom"),
    # 7. Pulse size / density / length are shape; plain pulse strength is a music-driven look.
    ("pulse-shape",  "Shape",   r"pulse\w*(?=.*\b(?:density|length|width|size|count)\b)"),
    ("pulse",        "Audio",   r"pulse\w*"),
    # 8. Debug views and show-normals, before Shape so "debug" is not treated as content.
    ("debug",        "Debug",   r"debug|shownormal|show normals?"),
    # 9. Seeds, toggles and enables stay Other (before Look so Enable Fog is a toggle, not Look).
    ("toggle",       "Other",   r"seed|enable\w*|toggle"),
    # 10. Look and lighting strengths.
    ("look",         "Look",    r"glow\w*|bloom|exposure|fog|haze|mist|sheen|vignette|grain|film|painterl\w*|reflect\w*|refract\w*|shadows?|god rays?|sun|light\w*|ambient|diffuse|specular|gloss\w*|shin\w*|rough\w*|metal\w*|soft\w*|shaft\w*|intensity|threshold|aberration|smooth\w*|sky flash|opacity|alpha|network|flash|trail\w*|fade"),
    # 11. Scene and shape content.
    ("shape",        "Shape",   r"depth|density|count|amount|size|scale|width|thickness|radius|layers?|segments?|dots?|visib\w*|offset|folds?|kaleido\w*|shape|body|packing|complexity|deform\w*|distort\w*|length|height|sharpness|spacing|noise|tex\w*|bands?|bar|heart|edge|reveal"),
]
DEFAULT_GROUP = ("fallback", "Other")

# Per-file exceptions: "path relative to shaders/" -> {uniform name: (group, why)}. Keep it short.
OVERRIDES = {
    "templates/mandelbox_dive_v3.frag": {
        "u_shockIntensity": ("Audio", "shockwave strength is scaled by the beat (react)")},
    "templates/kaleidoscopic_ifs_temple.frag": {
        "u_foldAngleA": ("Shape", "static fold shape, not camera/animation"),
        "u_foldAngleB": ("Shape", "static fold shape, not camera/animation")},
    "templates/organic_fractal_tree.frag": {
        "u_angle": ("Shape", "branch angle is tree shape, not motion")},
    "templates/post_processing/filter_tonemapping.frag": {
        "u_mode": ("Look", "tonemapper choice is part of the look")},
    "templates/post_processing/filter_sharpen.frag": {
        "u_amount": ("Look", "sharpen amount is a look strength, not scene size")},
    "templates/post_processing/filter_grain.frag": {
        "u_size": ("Look", "grain size is a look quality, not scene size")},
    "templates/textured_starter.frag": {
        "u_useTex": ("Other", "procedural-vs-texture switch is a toggle")},
}

# ---------------------------------------------------------------------------------------------
UNIFORM_RE = re.compile(    # identical to UniformRegex() in src/ShaderPreprocess.cpp
    r"uniform\s+(float|int|bool|vec2|vec3|vec4)\s+([a-zA-Z_][a-zA-Z0-9_]*)(?:\s*=\s*([^;]+))?;\s*//\s*(\{.*\})")
VALID_GROUPS = {"colour": "Colour", "color": "Colour", "look": "Look", "shape": "Shape",
                "motion": "Motion", "camera": "Camera", "audio": "Audio",
                "quality": "Quality", "debug": "Debug", "other": "Other"}
COMPILED = [(rid, g, re.compile(r"\b(?:%s)\b" % pat)) for rid, g, pat in RULES]


def tokens(text):
    """Same splitting as the app: non-alphanumerics split, and lower->Upper boundaries split."""
    out, cur, prev_lower = [], "", False
    for ch in text:
        if not ch.isalnum():
            if cur: out.append(cur)
            cur, prev_lower = "", False
            continue
        if ch.isupper() and prev_lower and cur:
            out.append(cur); cur = ""
        cur += ch.lower()
        prev_lower = ch.islower()
    if cur: out.append(cur)
    return out


def rule_tokens(name, label):
    label = re.sub(r"\([^)]*\)", " ", label or "")
    nt = tokens(name)
    if nt and nt[0] == "u": nt = nt[1:]
    return " " + " ".join(tokens(label) + nt) + " "


def decide(rel, name, gtype, meta):
    """-> (group, rule id). Overrides, then colour widget, then the ordered RULES."""
    ov = OVERRIDES.get(rel, {}).get(name)
    if ov: return ov[0], "override: " + ov[1]
    if meta.get("widget") == "color" or meta.get("type") == "color" or meta.get("palette") is True:
        return "Colour", "colour-widget"
    toks = rule_tokens(name, meta.get("label", name))
    for rid, g, rx in COMPILED:
        if rx.search(toks): return g, rid
    return DEFAULT_GROUP[1], DEFAULT_GROUP[0]


def app_guess(name, label, meta):
    """Port of the app's heuristic (SliderGroups.cpp) for the 'app would pick' column.
    Look and Shape are explicit-only in the app: the guess never returns them."""
    if meta.get("widget") == "color" or meta.get("type") == "color" or meta.get("palette") is True:
        return "Colour"
    nl, ll = name.lower(), (label or name).lower()
    tk = tokens(name) + tokens(label or name)
    def has(ws): return any(w in nl or w in ll for w in ws)
    def tok(ws): return any(w in tk for w in ws)
    if has(["colour", "color", "palette", "rgb", "tint", "hue", "saturation", "chroma", "glow"]): return "Colour"
    if has(["debug", "shownormal", "show_normal"]) or (tok(["show"]) and tok(["normal", "normals"])): return "Debug"
    if has(["audio", "bass", "pulse", "beat", "fft", "treble", "volume", "react", "amplitude"]) or tok(["mid", "mids", "amp"]): return "Audio"
    if has(["camera", "fov"]) or tok(["cam"]): return "Camera"
    if has(["speed", "warp", "rotate", "zoom", "spin", "orbit", "twist", "flow", "scroll", "frequency"]) or tok(["time", "pan", "angle"]): return "Motion"
    if has(["steps", "iteration", "quality", "detail", "epsilon", "sample", "march"]) or tok(["lod"]): return "Quality"
    return "Other"



def scan_file(path):
    """Yield (line_index, match, in_block_state) for every active uniform-with-JSON line (comments skipped)."""
    with open(path, encoding="utf-8", newline="") as fh:
        lines = fh.read().split("\n")
    found, in_block = [], False
    for i, line in enumerate(lines):
        started_in_block = in_block
        # naive block-comment tracking (good enough for shader headers)
        scan, pos = line, 0
        while True:
            if in_block:
                e = scan.find("*/", pos)
                if e < 0: break
                in_block, pos = False, e + 2
            else:
                s = scan.find("/*", pos)
                if s < 0: break
                in_block, pos = True, s + 2
        if started_in_block:
            continue
        m = UNIFORM_RE.search(line)
        if not m: continue
        before = line[:m.start()]
        if "//" in before or "/*" in before: continue
        found.append((i, m))
    return lines, found


def insert_group(json_text, group):
    """Insert "group":"X" textually, keeping the file's own spacing. After "widget" if present."""
    wm = re.search(r'"widget"(\s*:\s*)"[^"]*"', json_text)
    if wm:
        colon = wm.group(1)
        after = json_text[wm.end():]
        comma = ", " if re.match(r"\s*,\s+", after) else ","
        return json_text[:wm.end()] + comma + '"group"' + colon + '"%s"' % group + json_text[wm.end():]
    inner = json_text[1:]
    colon = ": " if re.match(r'\s*"[^"]*": ', inner) else ":"
    comma = ", " if re.search(r'",\s+"', json_text) else ","
    body = inner.lstrip()
    lead = inner[:len(inner) - len(body)]
    sep = "" if body.startswith("}") else comma
    return "{" + lead + '"group"' + colon + '"%s"' % group + sep + body


def collect(paths):
    files = []
    for p in paths:
        if os.path.isdir(p):
            for root, _, fs in os.walk(p):
                files += [os.path.join(root, f) for f in fs if f.endswith(".frag")]
        elif p.endswith(".frag"):
            files.append(p)
    return sorted(files)


# Recursion / iteration / kaleidoscope-segment counts that are still ints (or
# are passed to int()) will snap when dragged. --check warns; it does not fail.
# March-step budgets ("Ray Steps", "Max Steps", ...) are not this.
SNAP_COUNT_RE = re.compile(r"(recursion|iterations?|segments?|folds?)", re.I)
SNAP_STEP_BUDGET_RE = re.compile(r"\b(max\s*steps?|ray\s*steps?|shadow\s*steps?|march\s*steps?)\b", re.I)


def smooth_count_warnings(rel, lines, found):
    """Non-failing warnings for fold/iteration counts that still snap."""
    source = "\n".join(lines)
    out = []
    for i, m in found:
        typ, name = m.group(1), m.group(2)
        try:
            label = str((json.loads(m.group(4)) or {}).get("label", "") or "")
        except Exception:
            label = ""
        ident = name + " " + label
        if not SNAP_COUNT_RE.search(ident):
            continue
        if SNAP_STEP_BUDGET_RE.search(ident):
            continue
        as_int = typ == "int" or re.search(r"\bint\s*\(\s*" + re.escape(name) + r"\s*\)", source)
        if as_int:
            why = "is an int slider" if typ == "int" else "is passed to int()"
            out.append("%s:%d %s: %s, so fractional values snap; use a float and a smooth blend (SHADER_TECHNIQUES.md 9.15)" % (rel, i + 1, name, why))
    return out


# Rate sliders multiplied by iTime jump the phase when dragged. --check warns;
# it does not fail. u_speed is already applied to the clock (SHADERS.md 4.4).
# Other rates (camera, pulse, hue, pan, ...) wait for the app's drivesPhase
# integrator; do not remove those multiplies until that exists.
RATE_NAME_RE = re.compile(
    r"(?i)(speed|time[_]?scale|time[_]?factor|time[_]?multiplier|tempo|hueCycle|colorCycle|cloudChurn|linear_velocity)"
)
_IDENT_RE = re.compile(r"\b([A-Za-z_]\w*)\b")
_ASSIGN_RE = re.compile(
    r"^(?:(?:const\s+)?(?:lowp|mediump|highp)\s+)?(?:(?:float|int|bool|vec2|vec3|vec4|mat2|mat3|mat4)\s+)?([A-Za-z_]\w*)\s*=\s*(.+)$"
)
_FUNC_DEF_RE = re.compile(
    r"^(?:void|float|int|bool|vec2|vec3|vec4|mat2|mat3|mat4)\s+([A-Za-z_]\w*)\s*\((.*)\)\s*\{?\s*$"
)
_GLSL_KEYWORDS = {
    "void", "float", "int", "bool", "vec2", "vec3", "vec4", "mat2", "mat3", "mat4",
    "const", "in", "out", "inout", "uniform", "varying", "attribute", "struct",
    "if", "else", "for", "while", "do", "switch", "case", "default", "break",
    "continue", "return", "discard", "true", "false", "layout", "precision",
    "lowp", "mediump", "highp", "invariant", "smooth", "flat",
}
# Descend into these so clamp(u_camSpeed) still sees the uniform. Other calls
# are opaque: iTime passed to a function does not make the result a time alias.
_TRANSPARENT = {
    "clamp", "mix", "min", "max", "abs", "sign", "floor", "ceil", "fract", "mod", "pow",
    "exp", "log", "sin", "cos", "tan", "asin", "acos", "atan", "sqrt", "inversesqrt",
    "length", "distance", "normalize", "dot", "cross", "reflect", "refract",
    "smoothstep", "step", "saturate", "radians", "degrees", "modf", "trunc",
    "float", "int", "vec2", "vec3", "vec4", "bool",
}


def _strip_comment_lines(lines):
    out, in_block = [], False
    for line in lines:
        chars, i, n = [], 0, len(line)
        while i < n:
            if in_block:
                if i + 1 < n and line[i:i+2] == "*/":
                    in_block = False
                    chars.append("  ")
                    i += 2
                else:
                    chars.append(" " if line[i] not in "\n\r" else line[i])
                    i += 1
            elif i + 1 < n and line[i:i+2] == "/*":
                in_block = True
                chars.append("  ")
                i += 2
            elif i + 1 < n and line[i:i+2] == "//":
                chars.append(" " * (n - i))
                break
            else:
                chars.append(line[i])
                i += 1
        out.append("".join(chars))
    return out


def _additive_terms(expr):
    terms, depth, start = [], 0, 0
    for i, c in enumerate(expr):
        if c in "({[":
            depth += 1
        elif c in ")}]":
            depth = max(0, depth - 1)
        elif c in "+-" and depth == 0:
            left = expr[start:i].strip()
            if left:
                terms.append(left)
                start = i + 1
    tail = expr[start:].strip()
    if tail:
        terms.append(tail)
    return terms


def _idents(expr):
    return set(m.group(1) for m in _IDENT_RE.finditer(expr) if m.group(1) not in _GLSL_KEYWORDS)


def _split_args(argstr):
    args, depth, start = [], 0, 0
    for i, c in enumerate(argstr):
        if c in "({[":
            depth += 1
        elif c in ")}]":
            depth = max(0, depth - 1)
        elif c == "," and depth == 0:
            args.append(argstr[start:i].strip())
            start = i + 1
    tail = argstr[start:].strip()
    if tail:
        args.append(tail)
    return args


def _parse_params(paramstr):
    params = []
    for raw in _split_args(paramstr):
        raw = raw.strip()
        if not raw:
            continue
        name = raw.replace(",", " ").split()[-1].lstrip("&*")
        if name and _IDENT_RE.fullmatch(name):
            params.append(name)
    return params


def _matching_paren(s, open_idx):
    depth = 0
    for i in range(open_idx, len(s)):
        if s[i] == "(":
            depth += 1
        elif s[i] == ")":
            depth -= 1
            if depth == 0:
                return i
    return -1


def _top_level_idents(expr):
    """Idents in expr, descending into clamp/mix/etc., skipping other calls."""
    found, i = set(), 0
    while i < len(expr):
        m = _IDENT_RE.search(expr, i)
        if not m:
            break
        name, j = m.group(1), m.end()
        k = j
        while k < len(expr) and expr[k].isspace():
            k += 1
        if k < len(expr) and expr[k] == "(":
            close = _matching_paren(expr, k)
            if close >= 0:
                if name in _TRANSPARENT or name in _GLSL_KEYWORDS:
                    found |= _top_level_idents(expr[k + 1:close])
                i = close + 1
                continue
        if name not in _GLSL_KEYWORDS:
            found.add(name)
        i = j
    return found


def rate_time_warnings(rel, lines, found):
    """Non-failing warnings for rate sliders multiplied by iTime.

    One-hop aliases are followed (glide = k * u_camSpeed, then iTime * glide;
    a function parameter that is passed iTime, then time * u_time_multiplier).
    Literals, #defines, comments, and amount sliders such as u_shockSpeed or
    u_twist are not flagged: they either are not in the rate-name list or are
    never multiplied with iTime. u_speed is always a rate (it already scales
    the clock).
    """
    rates = {}
    for i, m in found:
        typ, name = m.group(1), m.group(2)
        try:
            meta = json.loads(m.group(4))
        except Exception:
            meta = {}
        # Only float sliders can use drivesPhase. A vec2 rate (u_linear_velocity)
        # cannot, and is not flagged here.
        if typ != "float":
            continue
        label = ""
        if isinstance(meta, dict):
            label = str(meta.get("label", "") or "")
        if name == "u_speed" or RATE_NAME_RE.search(name + " " + label):
            rates[name] = i + 1
    if not rates:
        return []

    code = _strip_comment_lines(lines)

    functions = []
    i = 0
    while i < len(code):
        s = code[i].strip()
        joined = s
        if s and not s.endswith("{") and i + 1 < len(code) and code[i + 1].strip() == "{":
            joined = s + " {"
        m = _FUNC_DEF_RE.match(joined)
        if m and "{" in joined:
            fname, params = m.group(1), _parse_params(m.group(2))
            if "{" in code[i]:
                depth = code[i].count("{") - code[i].count("}")
            else:
                depth = 1
            k = i + 1
            while k < len(code) and depth > 0:
                depth += code[k].count("{") - code[k].count("}")
                k += 1
            functions.append((fname, params, i, k))
            i = k
            continue
        i += 1

    def func_at(line_idx):
        for fname, params, a, b in functions:
            if a <= line_idx < b:
                return fname, params
        return None, []

    def params_of(fname):
        params = None
        for fn, ps, a, b in functions:
            if fn == fname:
                params = ps
        return params

    func_time_params = {}
    call_re = re.compile(r"\b([A-Za-z_]\w*)\s*\(")

    def time_names_on_line(li):
        names = set()
        fname, _ = func_at(li)
        if fname and fname in func_time_params:
            names |= func_time_params[fname]
        return names

    changed = True
    while changed:
        changed = False
        for li, raw in enumerate(code):
            for m in call_re.finditer(raw):
                fname = m.group(1)
                if fname in _GLSL_KEYWORDS or fname in _TRANSPARENT:
                    continue
                close = _matching_paren(raw, m.end() - 1)
                if close < 0:
                    continue
                params = params_of(fname)
                if not params:
                    continue
                args = _split_args(raw[m.end():close])
                local_time = time_names_on_line(li)
                for ai, arg in enumerate(args):
                    if ai >= len(params):
                        break
                    top = _top_level_idents(arg)
                    if "iTime" in top or (top & local_time):
                        bucket = func_time_params.setdefault(fname, set())
                        if params[ai] not in bucket:
                            bucket.add(params[ai])
                            changed = True

    time_aliases = set()
    rate_aliases = {}
    for li, raw in enumerate(code):
        stmt = raw.strip().rstrip(";").strip()
        if not stmt or stmt.startswith("#"):
            continue
        m = _ASSIGN_RE.match(stmt)
        if not m:
            continue
        left, rhs = m.group(1), m.group(2).strip()
        has_time = bool(_top_level_idents(rhs) & ({"iTime"} | time_aliases | time_names_on_line(li)))
        direct = set()
        for term in _additive_terms(rhs):
            direct |= _top_level_idents(term) & set(rates)
        if has_time:
            time_aliases.add(left)
        elif direct:
            rate_aliases.setdefault(left, set()).update(direct)

    sites = {}
    for li, raw in enumerate(code):
        stmt = raw.strip()
        if not stmt or stmt.startswith("#"):
            continue
        local_time = {"iTime"} | time_aliases | time_names_on_line(li)
        for term in _additive_terms(re.sub(r"[;=]", " ", stmt)):
            ids = _idents(term)
            if not (ids & local_time):
                continue
            found_rates = ids & set(rates)
            for n in ids:
                if n in rate_aliases:
                    found_rates |= rate_aliases[n]
            for uname in sorted(found_rates):
                hit = sites.setdefault(uname, [])
                if (li + 1) not in hit:
                    hit.append(li + 1)

    out = []
    for uname, lines_hit in sorted(sites.items(), key=lambda kv: (kv[1][0], kv[0])):
        first = lines_hit[0]
        extra = ""
        if len(lines_hit) > 1:
            extra = " (also line%s %s)" % ("s" if len(lines_hit) > 2 else "", ", ".join(str(x) for x in lines_hit[1:]))
        if uname == "u_speed":
            out.append(
                "%s:%d %s: multiplied with iTime, but the app already applies u_speed to the clock; "
                "use iTime alone (SHADERS.md 4.4)%s" % (rel, first, uname, extra)
            )
        else:
            out.append(
                "%s:%d %s: rate × iTime jumps the phase when the slider moves; "
                "use a drivesPhase uniform instead of multiplying iTime "
                "(SHADERS.md 4.4)%s" % (rel, first, uname, extra)
            )
    return out



def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="*", default=["shaders"])
    ap.add_argument("--apply", action="store_true", help="write the group tags into the .frag files")
    ap.add_argument("--check", action="store_true", help="lint: fail if any slider lacks a valid explicit group; also warn (non-failing) on snapping iteration sliders and on rate sliders multiplied by iTime")
    ap.add_argument("--force", action="store_true", help="re-decide sliders that already have a group")
    ap.add_argument("--quiet", action="store_true", help="summary only")
    ap.add_argument("--root", default="shaders", help="folder the per-file override keys are relative to")
    a = ap.parse_args()

    totals = {g: 0 for g in GROUPS}; n_files = n_sliders = n_changed = 0
    problems, rows_by_rule, disagree, snap_warnings, rate_warnings = [], {}, 0, [], []
    for path in collect(a.paths):
        rel = os.path.relpath(path, a.root) if path.startswith(a.root) else path
        lines, found = scan_file(path)
        if not found: continue
        n_files += 1
        if a.check:
            snap_warnings.extend(smooth_count_warnings(rel, lines, found))
            rate_warnings.extend(rate_time_warnings(rel, lines, found))
        printed_header = False
        edited = False
        for i, m in found:
            gtype, name, jtxt = m.group(1), m.group(2), m.group(4)
            n_sliders += 1
            try: meta = json.loads(jtxt)
            except ValueError as e:
                problems.append("%s:%d %s: JSON does not parse (%s)" % (rel, i + 1, name, e)); continue
            if not isinstance(meta, dict):
                problems.append("%s:%d %s: JSON is not an object" % (rel, i + 1, name)); continue
            existing = meta.get("group")
            ex_ok = isinstance(existing, str) and existing.strip().lower() in VALID_GROUPS
            if a.check:
                if existing is None: problems.append("%s:%d %s: no \"group\" (rule would pick %s)" % (rel, i + 1, name, decide(rel, name, gtype, meta)[0]))
                elif not ex_ok: problems.append("%s:%d %s: invalid group %r (use Colour, Look, Shape, Motion, Camera, Audio, Quality, Debug or Other)" % (rel, i + 1, name, existing))
                if ex_ok: totals[VALID_GROUPS[existing.strip().lower()]] += 1
                continue
            keep = existing is not None and ex_ok and not a.force
            if existing is not None and not ex_ok and not a.force:
                problems.append("%s:%d %s: invalid existing group %r left alone (use --force to replace)" % (rel, i + 1, name, existing))
                keep = True
            if keep:
                g, rule = VALID_GROUPS.get(str(existing).strip().lower(), "Other"), "existing"
            else:
                g, rule = decide(rel, name, gtype, meta)
            totals[g] += 1
            rows_by_rule[rule.split(":")[0]] = rows_by_rule.get(rule.split(":")[0], 0) + 1
            app = app_guess(name, meta.get("label", name), meta)
            if app != g: disagree += 1
            if not a.quiet:
                if not printed_header:
                    print("\n== %s" % rel); printed_header = True
                label = str(meta.get("label", ""))[:34]
                print("  %-24s %-34s %-8s %-18s app:%-8s%s" % (name[:24], label, g, rule[:18], app, "" if app == g else "  *"))
            if not keep and a.apply:
                if existing is not None:   # --force over an old value: strip then insert
                    jtxt2 = re.sub(r'\s*"group"\s*:\s*"[^"]*"\s*,?', "", jtxt, count=1)
                    jtxt2 = re.sub(r",\s*}$", "}", jtxt2)
                else:
                    jtxt2 = jtxt
                new_json = insert_group(jtxt2, g)
                try: assert json.loads(new_json)["group"] == g
                except Exception as e:
                    problems.append("%s:%d %s: edit would break JSON (%s)" % (rel, i + 1, name, e)); continue
                line = lines[i]
                lines[i] = line[:m.start(4)] + new_json + line[m.end(4):]
                edited = True; n_changed += 1
        if edited:
            with open(path, "w", encoding="utf-8", newline="") as fh:
                fh.write("\n".join(lines))

    print("\n--- %s: %d shaders with sliders, %d slider uniforms" % ("check" if a.check else ("apply" if a.apply else "dry run"), n_files, n_sliders))
    print("    groups: " + ", ".join("%s %d" % (g, totals[g]) for g in GROUPS))
    if not a.check:
        print("    rules used: " + ", ".join("%s %d" % kv for kv in sorted(rows_by_rule.items(), key=lambda kv: -kv[1])))
        print("    differs from the app's old guess: %d%s" % (disagree, "" if a.quiet else " (marked * above)"))
        if a.apply: print("    tagged %d uniform lines" % n_changed)
        else: print("    (dry run: nothing written; use --apply)")
    for p in problems: print("PROBLEM " + p)
    if a.check:
        for w in snap_warnings + rate_warnings:
            print("WARNING " + w)
        bits = []
        if snap_warnings:
            bits.append("%d recursion/iteration/segment/fold control(s) will snap" % len(snap_warnings))
        if rate_warnings:
            bits.append("%d rate slider(s) multiplied by iTime" % len(rate_warnings))
        if bits:
            print("check warnings: %s (does not fail the check)" % "; ".join(bits))
        print("check " + ("FAILED: %d problem(s)" % len(problems) if problems else "passed"))
    return 1 if (problems and (a.check or any("JSON" in p for p in problems))) else 0


if __name__ == "__main__":
    sys.exit(main())
