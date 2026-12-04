#!/usr/bin/env python3
"""Verify the generated texture library (numpy + Pillow only).

Checks:
  * manifest <-> files: every file exists, size/channels match, power-of-two dimensions
  * seamless tiling of every tileable texture (wrap-edge difference vs interior difference)
  * Shadertoy noise layout: G(p)=R(p-(37,17)), A=B shifted likewise (GL space; iq z-continuity emulated), uniform histograms
  * blue noise: low-frequency suppression, uniform rank histogram, RGBA channel independence
  * Bayer matrices are exact permutations
  * cubemaps: 6 square faces, matching edges across all 12 cube edges (also for *_blur)
  * 3D volume atlases: dimensions, round-trip layout, tiling in x, y and z
  * total size budget

Usage:
    python3 tools/verify_textures.py [--dir textures] [--budget-mb 15] [--strict-hash] [--selftest] [--regen-check]
Exit code 0 = all checks passed.
"""
import argparse, hashlib, json, os, sys, tempfile
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_textures as G   # reuse face_dirs / cube_sample / atlas_unpack so the tests use the same conventions

RESULTS = []   # (status, id, message)

def rec(status, id, msg):
    RESULTS.append((status, id, msg))
    print(f"[{status}] {id:36s} {msg}")

def load(path):
    im = Image.open(path)
    return np.asarray(im)

def is_pow2(n):
    return n > 0 and (n & (n - 1)) == 0

# ---------------- tiling ----------------
def _pair_means(a, axis):
    """Mean |difference| between neighbouring columns (axis=1) / rows (axis=0), per pair, for interior pairs,
    plus the wrap-around pair (last vs first)."""
    d = np.abs(np.diff(a, axis=axis))
    inner = d.mean(axis=1 - axis)                         # one value per interior boundary
    wrap = np.abs(np.take(a, -1, axis=axis) - np.take(a, 0, axis=axis)).mean()
    return inner, wrap

def seam_metrics(a, axes="xy"):
    """axis -> (wrap / mean interior, wrap / max interior). A seamless texture has its wrap boundary inside the
    distribution of interior boundaries (ratio to max <= ~1); a real seam is an outlier (ratio >> 1)."""
    a = a.astype(np.float32)
    if a.ndim == 3: a = a.mean(axis=2)
    out = {}
    for ax, name in ((1, "x"), (0, "y")):
        if name in axes:
            inner, wrap = _pair_means(a, ax)
            out[name] = (wrap / (inner.mean() + 1e-6), wrap / (inner.max() + 1e-6))
    return out

def check_tiling(id, a, axes, thr=1.10):
    m = seam_metrics(a, axes)
    worst = max(v[1] for v in m.values())
    desc = " ".join(f"{k}:{v[0]:.2f}(max {v[1]:.2f})" for k, v in m.items())
    rec("PASS" if worst <= thr else "FAIL", id, f"tiling: wrap-boundary diff / mean interior diff {desc}; pass if <= {thr} x worst interior boundary")
    return worst <= thr

# ---------------- cubemaps ----------------
def cube_edge_ratio(faces):
    """For each face edge, compare the edge pixel with the neighbouring face's texel at the same direction
    (one pixel beyond the edge); normalised by the typical difference between adjacent pixels inside a face."""
    n = faces["px"].shape[0]
    src = {f: faces[f].astype(np.float32) for f in G.FACES}
    inner = np.mean([np.abs(np.diff(src[f], axis=1)).mean() + np.abs(np.diff(src[f], axis=0)).mean() for f in G.FACES]) / 2 + 1e-6
    i = (np.arange(n, dtype=np.float32) + 0.5) / n * 2 - 1
    ext = 1 + 1.0 / n                 # pixel centre just outside the face
    diffs = []
    for f in G.FACES:
        for edge in ("l", "r", "t", "b"):
            if edge == "l": s, t, px_ = np.full(n, -ext, np.float32), i, (slice(None), 0)
            elif edge == "r": s, t, px_ = np.full(n, ext, np.float32), i, (slice(None), n - 1)
            elif edge == "t": s, t, px_ = i, np.full(n, -ext, np.float32), (0, slice(None))
            else: s, t, px_ = i, np.full(n, ext, np.float32), (n - 1, slice(None))
            o = np.ones_like(s)
            d = {"px": (o, -t, -s), "nx": (-o, -t, s), "py": (s, o, t), "ny": (s, -o, -t), "pz": (s, -t, o), "nz": (-s, -t, -o)}[f]
            d = np.stack(d, -1); d /= np.linalg.norm(d, axis=-1, keepdims=True)
            nb = G.cube_sample(src, d)
            mine = src[f][px_]
            diffs.append(np.abs(nb - mine).mean())
    return float(np.mean(diffs) / inner), float(np.max(diffs) / inner)

# ---------------- main verification ----------------
def verify(root, budget_mb, strict_hash):
    mpath = os.path.join(root, "manifest.json")
    if not os.path.exists(mpath):
        rec("FAIL", "manifest", f"{mpath} missing"); return
    man = json.load(open(mpath))
    ids = {t["id"]: t for t in man["textures"]}
    for rid in G.REG:
        if rid not in ids:
            rec("FAIL", rid, "registered but missing from manifest/disk (run gen_textures.py)")
    total = 0
    cache = {}
    for id, t in ids.items():
        files = t["files"] if t["kind"] == "cube" else {"image": t["file"]}
        arrays = {}
        ok = True; tot = 0
        for k, rel in files.items():
            p = os.path.join(root, rel)
            if not os.path.exists(p):
                rec("FAIL", id, f"missing file {rel}"); ok = False; continue
            tot += os.path.getsize(p)
            a = load(p); arrays[k] = a
            h, w = a.shape[:2]; ch = 1 if a.ndim == 2 else a.shape[2]
            if (w, h, ch) != (t["width"], t["height"], t["channels"]):
                rec("FAIL", id, f"{rel}: size/channels {w}x{h}x{ch} != manifest {t['width']}x{t['height']}x{t['channels']}"); ok = False
            if not (is_pow2(w) and is_pow2(h)):
                rec("FAIL", id, f"{rel}: {w}x{h} not power-of-two"); ok = False
        total += tot
        if not ok: continue
        sha = hashlib.sha256()
        for k in sorted(files): sha.update(open(os.path.join(root, files[k]), "rb").read())
        if sha.hexdigest() != t["sha256"]:
            rec("FAIL" if strict_hash else "WARN", id, "sha256 differs from manifest (regenerated with another zlib/PIL version, or edited)")
        cache[id] = arrays

        if t["kind"] == "2d":
            a = arrays["image"]
            if t["tileable"]:
                check_tiling(id, a, t.get("tile_axes", "xy"))
        elif t["kind"] == "cube":
            faces = arrays
            sq = all(f.shape[0] == f.shape[1] == t["width"] for f in faces.values())
            mean_r, max_r = cube_edge_ratio(faces)
            good = sq and mean_r <= 1.5
            rec("PASS" if good else "FAIL", id, f"6 faces {t['width']}px, cube-edge continuity ratio mean {mean_r:.2f} / worst edge {max_r:.2f} (limit mean 1.5)")
        elif t["kind"] == "volume":
            v = t["volume"]; a = arrays["image"]
            S, D, C, R = v["size"], v["depth"], v["atlas_cols"], v["atlas_rows"]
            dims_ok = a.shape[0] == R * S and a.shape[1] == C * S and C * R >= D
            vol = G.atlas_unpack(a, S, C, D)
            rt_ok = np.array_equal(G.atlas_pack(vol, C), a)
            rec("PASS" if dims_ok and rt_ok else "FAIL", id, f"atlas {a.shape[1]}x{a.shape[0]} = {C}x{R} slices of {S}px, depth {D}; layout round-trip {'ok' if rt_ok else 'BAD'}")
            if t["tileable"]:
                vf = vol.astype(np.float32)
                if vf.ndim == 4: vf = vf.mean(axis=3)
                worst = 0.0; parts = []
                for name, ax in (("z", 0), ("y", 1), ("x", 2)):
                    inner = np.abs(np.diff(vf, axis=ax)).mean(axis=tuple(k for k in range(3) if k != ax))
                    wrap = np.abs(np.take(vf, -1, axis=ax) - np.take(vf, 0, axis=ax)).mean()
                    worst = max(worst, wrap / (inner.max() + 1e-6)); parts.append(f"{name}:{wrap / (inner.mean() + 1e-6):.2f}(max {wrap / (inner.max() + 1e-6):.2f})")
                rec("PASS" if worst <= 1.10 else "FAIL", id, "3D tiling wrap/mean interior " + " ".join(parts) + "; pass if <= 1.10 x worst interior slice pair")

    # ---- Shadertoy noise layout ----
    for id in ("noise/rgba_64", "noise/rgba_256"):
        if id not in cache: continue
        a = cache[id]["image"][::-1]       # flip: GL texel space (v up), as the app loads it
        R, Gc, B, A = (a[..., k].astype(np.int32) for k in range(4))
        sh = lambda x: np.roll(np.roll(x, 37, 1), 17, 0)      # x(p - (37,17)) in GL space
        ok = np.array_equal(Gc, sh(R)) and np.array_equal(A, sh(B))
        indep = abs(np.corrcoef(R.ravel(), B.ravel())[0, 1]) < 0.05
        rec("PASS" if ok and indep else "FAIL", id, f"Shadertoy layout G(p)=R(p-(37,17)), A=B shifted: {'exact' if ok else 'MISMATCH'}; R/B independent={indep}")
        # independent behavioural check: iq's one-fetch 3D noise (.yx swizzle), emulated with bilinear + REPEAT,
        # must be continuous across integer z. (A wrong-sign layout passes a naive offset check and fails this.)
        j = iq_noise_z_jump(a)
        rec("PASS" if j < 0.02 else "FAIL", id, f"iq 3D value noise continuous across integer z: max jump {j:.4f} (inside a cell {iq_noise_step(a):.4f})")
    for id in ("noise/gray_64", "noise/gray_256", "noise/rgba_64", "noise/rgba_256"):
        if id not in cache: continue
        a = cache[id]["image"].astype(np.float32); m, s = a.mean(), a.std()
        ok = abs(m - 127.5) < 3.0 and abs(s - 73.9) < 3.0
        rec("PASS" if ok else "FAIL", id, f"uniform noise stats mean {m:.1f} (127.5) std {s:.1f} (73.9)")

    # ---- blue noise ----
    for id in ("noise/blue_64", "noise/blue_128", "noise/blue_256", "noise/blue_512", "noise/blue_rgba_128"):
        if id not in cache: continue
        a = cache[id]["image"]
        chans = [a] if a.ndim == 2 else [a[..., k] for k in range(a.shape[2])]
        n = chans[0].shape[0]
        worst_lo = 0
        for c in chans:
            f = c.astype(np.float64); P = np.abs(np.fft.fftshift(np.fft.fft2(f - f.mean()))) ** 2
            fy, fx = np.indices(P.shape); r = np.hypot(fy - n // 2, fx - n // 2)
            lo = P[(r > 0) & (r < n * 0.08)].mean(); hi = P[(r > n * 0.3) & (r < n * 0.5)].mean()
            worst_lo = max(worst_lo, lo / hi)
        cnt = np.bincount(chans[0].ravel(), minlength=256); uni = cnt.max() / max(cnt.min(), 1)
        extra = ""
        ok = worst_lo < 0.01 and uni < 1.6
        if len(chans) > 1:
            cc = max(abs(np.corrcoef(chans[i].ravel(), chans[j].ravel())[0, 1]) for i in range(4) for j in range(i + 1, 4))
            extra = f", max channel correlation {cc:.3f}"; ok = ok and cc < 0.08
        rec("PASS" if ok else "FAIL", id, f"blue spectrum low/high power {worst_lo:.5f} (white noise ~1; limit 0.01), histogram max/min {uni:.2f}{extra}")

    # ---- Bayer ----
    for id, n in (("noise/bayer_8", 8), ("noise/bayer_16", 16)):
        if id not in cache: continue
        a = cache[id]["image"].astype(np.int32)
        want = np.round(np.sort(G.bayer(n).ravel() * 255)).astype(np.int32)
        ok = np.array_equal(np.sort(a.ravel()), want) and len(np.unique(a)) == n * n
        rec("PASS" if ok else "FAIL", id, f"Bayer {n}x{n}: {len(np.unique(a))} distinct levels, exact permutation={ok}")

    mb = total / 1e6
    rec("PASS" if mb <= budget_mb else "FAIL", "budget", f"total PNG size {mb:.2f} MB (budget {budget_mb} MB), {len(ids)} textures")

def _bilerp(tex, u, v):
    """Bilinear sample with REPEAT; tex is [rows(v), cols(u), C] in GL texel space, u,v in texels (centres at +0.5)."""
    h, w = tex.shape[:2]
    u = u - 0.5; v = v - 0.5
    u0 = np.floor(u).astype(int); v0 = np.floor(v).astype(int); fu = (u - u0)[:, None]; fv = (v - v0)[:, None]
    g = lambda dv, du: tex[(v0 + dv) % h, (u0 + du) % w].astype(np.float64)
    return (g(0, 0) * (1 - fu) + g(0, 1) * fu) * (1 - fv) + (g(1, 0) * (1 - fu) + g(1, 1) * fu) * fv

def _iq_noise(tex, x, y, z):
    px, py, pz = np.floor(x), np.floor(y), np.floor(z)
    fx, fy, fz = (t - np.floor(t) for t in (x, y, z))
    sm = lambda f: f * f * (3 - 2 * f)
    fx, fy, fz = sm(fx), sm(fy), sm(fz)
    u = px + 37.0 * pz + fx + 0.5; v = py + 17.0 * pz + fy + 0.5
    rg = _bilerp(tex, u, v)[:, [1, 0]] / 255.0           # .yx
    return rg[:, 0] + (rg[:, 1] - rg[:, 0]) * fz

def iq_noise_z_jump(gl_tex, n=1500, seed=5):
    rng = np.random.default_rng(seed)
    x = rng.uniform(0, 40, n); y = rng.uniform(0, 40, n); z = rng.integers(1, 9, n).astype(float)
    return float(np.abs(_iq_noise(gl_tex, x, y, z - 1e-4) - _iq_noise(gl_tex, x, y, z + 1e-4)).max())

def iq_noise_step(gl_tex, n=1500, seed=6):
    rng = np.random.default_rng(seed)
    x = rng.uniform(0, 40, n); y = rng.uniform(0, 40, n); z = rng.uniform(1.2, 8.8, n)
    return float(np.abs(_iq_noise(gl_tex, x, y, z) - _iq_noise(gl_tex, x, y, z + 2e-4)).max())

def selftest():
    """Prove the checks can actually fail: a non-tileable ramp must be flagged, a broken cube edge must be flagged."""
    ramp = np.tile(np.linspace(0, 255, 256, dtype=np.float32), (256, 1))
    m = seam_metrics(ramp)
    ok1 = max(v[1] for v in m.values()) > 5
    # a subtle seam: two different fBm halves joined at the wrap edge must also be flagged
    ua, va = G.grid(256); fa = G.fbm(ua, va, 4, 6, 0.5, 1); fb = G.fbm(ua, va, 4, 6, 0.5, 2)
    joined = np.roll(np.concatenate([fa[:, :128], fb[:, 128:]], axis=1), 128, axis=1) * 255
    sub = seam_metrics(joined)["x"][1]
    ok1 = ok1 and sub > 1.10
    ctrl = seam_metrics(fa * 255)["x"][1]
    faces = {f: (G.face_dirs(f, 64) * 0.5 + 0.5) * 255 for f in G.FACES}       # continuous: direction as colour
    good, _ = cube_edge_ratio({k: v.astype(np.uint8) for k, v in faces.items()})
    bad_faces = {k: v.copy() for k, v in faces.items()}; bad_faces["px"] = np.flipud(bad_faces["px"])   # flipped face
    bad, _ = cube_edge_ratio({k: v.astype(np.uint8) for k, v in bad_faces.items()})
    ok2 = good < 1.5 < bad
    # the old wrong-sign noise layout G(p)=R(p+(37,17)) must be flagged by the iq z-continuity check
    rng = np.random.default_rng(1); r = rng.integers(0, 256, (64, 64)).astype(np.uint8); b = rng.integers(0, 256, (64, 64)).astype(np.uint8)
    mk = lambda s: np.dstack([r, np.roll(np.roll(r, s * 37, 1), s * 17, 0), b, np.roll(np.roll(b, s * 37, 1), s * 17, 0)])
    j_good, j_bad = iq_noise_z_jump(mk(1)), iq_noise_z_jump(mk(-1))
    ok3 = j_good < 0.02 < j_bad
    print(f"selftest: iq noise z-jump correct layout {j_good:.4f} vs wrong-sign layout {j_bad:.3f} (flagged={ok3})")
    print(f"selftest: ramp wrap/max-interior {max(v[1] for v in m.values()):.0f}, subtle-seam {sub:.2f} vs seamless control {ctrl:.2f} (flagged={ok1}); cube edge ratio continuous {good:.2f} vs flipped face {bad:.2f} (flagged={ok2})")
    return ok1 and ok2 and ok3

def regen_check(root):
    """Regenerate everything to a temp dir and compare pixel data with `root` (reproducibility)."""
    with tempfile.TemporaryDirectory() as tmp:
        G.main(["--out", tmp, "--jobs", "4"])
        bad = 0
        for id in sorted(G.REG):
            for rel in G.entry_files(id, G.REG[id]["meta"]).values():
                a = load(os.path.join(root, rel)); b = load(os.path.join(tmp, rel))
                if not np.array_equal(a, b):
                    rec("FAIL", id, f"{rel} differs on regeneration"); bad += 1
        rec("PASS" if bad == 0 else "FAIL", "regen-check", f"regenerated {len(G.REG)} textures; {bad} differ from {root}")

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dir", default=G.DEFAULT_OUT)
    ap.add_argument("--budget-mb", type=float, default=15.0)
    ap.add_argument("--strict-hash", action="store_true", help="treat sha256 mismatches as failures (default: warning)")
    ap.add_argument("--selftest", action="store_true", help="also prove the seam/edge checks can fail")
    ap.add_argument("--regen-check", action="store_true", help="also regenerate everything to a temp dir and compare pixels (slow)")
    a = ap.parse_args()
    if a.selftest and not selftest():
        print("SELFTEST FAILED"); return 2
    verify(a.dir, a.budget_mb, a.strict_hash)
    if a.regen_check: regen_check(a.dir)
    fails = [r for r in RESULTS if r[0] == "FAIL"]; warns = [r for r in RESULTS if r[0] == "WARN"]
    print(f"\n{len(RESULTS) - len(fails) - len(warns)} passed, {len(warns)} warnings, {len(fails)} failed")
    return 1 if fails else 0

if __name__ == "__main__":
    sys.exit(main())
