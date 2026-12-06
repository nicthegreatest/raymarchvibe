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
    python3 tools/tag_slider_groups.py shaders/foo.frag ... # limit to some files/dirs (default: shaders/)
Add --quiet to print only the summary (and problems).
Exit code 0 = fine (in --check mode: every slider has a valid group).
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


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="*", default=["shaders"])
    ap.add_argument("--apply", action="store_true", help="write the group tags into the .frag files")
    ap.add_argument("--check", action="store_true", help="lint: fail if any slider lacks a valid explicit group")
    ap.add_argument("--force", action="store_true", help="re-decide sliders that already have a group")
    ap.add_argument("--quiet", action="store_true", help="summary only")
    ap.add_argument("--root", default="shaders", help="folder the per-file override keys are relative to")
    a = ap.parse_args()

    totals = {g: 0 for g in GROUPS}; n_files = n_sliders = n_changed = 0
    problems, rows_by_rule, disagree = [], {}, 0
    for path in collect(a.paths):
        rel = os.path.relpath(path, a.root) if path.startswith(a.root) else path
        lines, found = scan_file(path)
        if not found: continue
        n_files += 1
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
        print("check " + ("FAILED: %d problem(s)" % len(problems) if problems else "passed"))
    return 1 if (problems and (a.check or any("JSON" in p for p in problems))) else 0


if __name__ == "__main__":
    sys.exit(main())
