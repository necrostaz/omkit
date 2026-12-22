"""The fitting recipe: the training set, its weights, the recipes and their stages, and the fitter's version.

A look is fitted independently of any one picture, as the camera's tables are: on a training set of colours in the
table signal (camera.py), with the cost CIEDE2000 between what the look wants and what the tables give (fit.py). The
result is the quantised table set (model.Hardware) that an .isp file carries (ispfile.ispb_om5m2).

    fit_look(look, recipe)      a look (a function of the scene, e.g. cube.CubeTarget) -> model.Hardware
    training_set(quick, prior)  the colours and weights fitted on
    polish(hw, st, ctx, use)    the curves refitted after quantisation (fit_look runs it)
    evaluate(look, hw, x)       what the look wants and what the tables give, for scene colours
    mono_kind(out)              whether a look is black and white (neutral or toned)

The fitter's version (version()) is a hash of the sources the fit depends on: an app keeps fits per (look, options,
version, prior), so a changed fitter never serves an old fit."""
from __future__ import annotations

import hashlib
from contextlib import contextmanager
from dataclasses import replace
from pathlib import Path

import numpy as np

from . import __version__, camera, color, fit, model
from . import prior as prior_mod

HERE = Path(__file__).resolve().parent
SOURCES = ("color.py", "model.py", "fit.py", "train.py", "cube.py", "camera.py", "backend.py", "prior.py")

# The recipes - what a fit varies, in stages; the look's own 3x3 matrix is an option of every recipe (the camera then
# applies one matrix: the look's times its own). name: (label, description, blocks the tables are run with without the
# matrix, stages - model.Cfg with the matrix off; a stage starts from the previous one's result). All but "curves" start
# with the global part (gamma, tone, k and the matrix when on); the sectors then take only what it leaves.
_GLOBAL = model.Cfg(sectors=False, matrix=False)
RECIPES = {
    "curves": ("1. Curves", "Only the gamma curves R, G, B and the tone curve on luma (with the matrix: a 3x3 matrix "
               "before them). The fastest; holds tone and overall colour balance, not single hues.", (),
               [model.Cfg(matrix=False, sat=False, sectors=False)]),
    "curves+sat": ("2. Curves + saturation", "The curves plus the saturation factor k (one gain of the colour "
                   "difference signals). No hue sectors.", ("sat",), [model.Cfg(sectors=False, matrix=False)]),
    "full": ("3. Full", "Then the 12 hue sectors with the camera's own windows: each sector's chroma, hue and luma "
             "additions are fitted; how they fade with chroma stays the camera's own.", ("sat", "sectors"),
             [_GLOBAL, model.Cfg(matrix=False)]),
    "full+profiles": ("4. Full + profiles", "As Full, plus how each operation fades with chroma (one profile per "
                      "operation, shared by all sectors).", ("sat", "sectors"),
                      [_GLOBAL, model.Cfg(pc="shared", matrix=False)]),
    "best": ("5. Best", "As Full + profiles, then a chroma profile for every sector and free hue windows (position and "
             "width). The default: with the matrix the most accurate and the most robust.", ("sat", "sectors"),
             [_GLOBAL, model.Cfg(pc="shared", matrix=False), model.Cfg(pc="sector", win_h=True, matrix=False)]),
    "best+all": ("6. Best + all", "Everything in the sectors is free: hue and luma profiles of every sector, chroma and "
                 "luma windows. Many parameters: with the matrix it usually lands worse than Best.",
                 ("sat", "sectors"),
                 [_GLOBAL, model.Cfg(pc="shared", matrix=False),
                  model.Cfg(pc="sector", ph="sector_op", py="sector", win_h=True, win_c=True, win_y=True, matrix=False)]),
}
DEFAULT = "best"
MATRIX = True                # the matrix option by default
STALL = 2.0                  # fit_state: the first stage ending this many times above the curves stage is stuck
# A black-and-white look (mono_kind): on the training set the target's a*b* depend on L* alone - within MONO_DEV of
# their mean at the same L* (99th percentile; black-and-white film looks 0.00-0.20, colour looks 50-75); neutral when
# its chroma C*ab stays below MONO_C as well (a toned print: about 1). Every recipe is then one stage, model.Cfg(mono=...)
MONO_DEV = 1.0
MONO_C = 0.25
DOMAIN = "lin"               # the gamma curves' node domain: linear (model.DOMAINS)

CC_SRGB = np.array([[115, 82, 68], [194, 150, 130], [98, 122, 157], [87, 108, 67], [133, 128, 177], [103, 189, 170],
                    [214, 126, 44], [80, 91, 166], [193, 90, 99], [94, 60, 108], [157, 188, 64], [224, 163, 46],
                    [56, 61, 150], [70, 148, 73], [175, 54, 60], [231, 199, 31], [187, 86, 149], [8, 133, 161],
                    [243, 243, 242], [200, 200, 200], [160, 160, 160], [122, 122, 121], [85, 85, 85], [52, 52, 52]]) / 255.0
PRIOR_WEIGHT = 1000.0      # the photo prior's total weight (about the weight of the RGB cube)
# The weight of every skin, near-neutral and gamut-edge patch (skin_patches, near_neutral_patches, edge_patches; 0 - the
# patches are left out) and the refit after quantisation (polish: "" - none, "curves" - the gamma and tone curves,
# "curves_k" - and k). Chosen on a bench of 50 looks, held-out photographs and patches, with a paired rule over the
# corpus (a group may not get worse over the corpus beyond the noise of the fit, nor a single look by a visible amount):
# skin 10 and near-neutrals 4 make skin tones on photographs better by about 0.14 dE over the corpus with no look
# visibly worse; the gamut edge stays off (it trades the photographs for the edge).
# Foliage (foliage_patches, FOLIAGE_W): the rest of the training set barely holds dark greens of low and middle chroma
# (half a percent of its weight), while grass and leaves in real frames are mostly that (C*ab about 14, L* about 35, hue
# about 111 degrees). With the skin weights and the target through the camera's stages, some colour-negative film looks
# then went to the saturation factor's limit with negative sector additions that darkened the grass and turned it olive.
# 100 foliage patches of weight 4 fix it: on nine real RAW frames the greens of the worst look 1.90 -> 0.97 dE; over 31
# film looks the greens of the frames 1.00 -> 0.89, no look worse by 0.3 in any group; on the bench of 50 looks the
# paired rule passes (photographs -0.014, greens -0.051, no look vetoed)
SKIN_W = 10.0
NN_W = 4.0
EDGE_W = 0.0
FOLIAGE_W = 4.0
POLISH = "curves_k"
POLISH_ITERS = 20
# The target through the camera's stages. The camera runs the common stages (model.common_stages: the G axis of its
# six-axis colour stage, the chroma gain g(Y8, C8) that lowers low chroma in the shadows, the |Cb|, |Cr| limit) on every
# look after its tables. The fit runs them in the model (model.STAGES) and asks for the target through g^G_POWER and the
# limit (model.stage_target): the tables compensate 65 % of the suppression of low chroma (g^0.35). On the bench of 50
# looks (with the skin weights and STARTS, against the earlier fitter): photographs -0.15 dE, shadows -0.32, greens
# -0.29, skin -0.12 over the corpus, no look worse by more than 0.13. On the camera (half and full compensation, three
# looks) better in every group, the shadows gaining 35-90 % of what the model predicts, skin tones not worse. CAMERA_STAGES: "" - none, the plain target (the earlier
# fitter); "gc" - g and the limit in the model, the target through them; "gc6" - and the G axis in the model; "st" - all
# the stages in the model, the plain target (full compensation)
CAMERA_STAGES = "gc6"
G_POWER = 0.35
STAGE_SETS = {"gc": ("chroma", "ccap"), "gc6": ("six_g", "chroma", "ccap"), "st": ("six_g", "chroma", "ccap")}
MAPPED = ("gc", "gc6")       # the target goes through the stages after the sectors
# Starts of a recipe's stages (fit_state); the result whose last stage ends at the lowest cost (the same target, stages
# and regulariser for all) is kept. "greys" - from the neutral axis, the curves stage only as the safeguard (STALL);
# "multi" - and always from the curves stage; "multi3" - and from the fit without the camera stages (the plain target,
# its last stage refitted with the stages); "plain2" - from the neutral axis and from the fit without the stages. With
# the target through the stages a single start lands in a second, worse minimum of some looks (a look that desaturates
# its highlights: the saturation factor a quarter lower, greens 1.4-1.75 dE instead of 0.9, in half of the fits); the
# fit without the stages does not. On the bench "multi3" keeps the start from the plain fit at about half of the looks,
# from curves at a sixth; that look's greens come back to 0.72 dE, no look gets worse; a fit takes about 3x the time
STARTS = "multi3"


def use_of(variant, matrix=MATRIX):
    """The blocks the tables are run with (model.run_hardware(..., use))."""
    return (("matrix",) if matrix else ()) + RECIPES[variant][2]


def stages_of(variant, matrix=MATRIX):
    return [replace(c, matrix=matrix) for c in RECIPES[variant][3]]


def version():
    """The fitter's version: ispkit's version and a hash of the fit's sources with the line ends as in git (LF)."""
    h = hashlib.sha256()
    for name in SOURCES:
        h.update((HERE / name).read_bytes().replace(b"\r\n", b"\n"))
    return f"{__version__}-{h.hexdigest()[:8]}"


def grid(n):
    v = color.srgb_decode(np.linspace(0, 1, n))
    r, g, b = np.meshgrid(v, v, v, indexing="ij")
    return np.stack([r.ravel(), g.ravel(), b.ravel()], axis=1)


def _prior(prior):
    """True - the bundled prior; a path - that file; a prior.Prior - itself; None / False - none."""
    if prior is True:
        return prior_mod.load()
    if prior is None or prior is False:
        return None
    if isinstance(prior, prior_mod.Prior):
        return prior
    return prior_mod.load(prior)


def linear_of_lab(lab):
    """CIELAB (D65) -> linear BT.709 (the scene: L* 50 ~ grey 0.18), not clipped."""
    lab = np.asarray(lab, float).reshape(-1, 3)
    fy = (lab[:, 0] + 16) / 116
    fx, fz = fy + lab[:, 1] / 500, fy - lab[:, 2] / 200
    e, k = 216 / 24389, 24389 / 27
    inv = lambda f: np.where(f ** 3 > e, f ** 3, (116 * f - 16) / k)   # noqa: E731
    xyz = np.stack([inv(fx), np.where(lab[:, 0] > k * e, fy ** 3, lab[:, 0] / k), inv(fz)], 1) * color.WHITE_D65
    return xyz @ np.linalg.inv(color.M709).T


def _lab_grid(Ls, Cs, hs):
    L, C, h = np.meshgrid(Ls, Cs, hs, indexing="ij")
    L, C, h = L.ravel(), C.ravel(), np.radians(h.ravel())
    return np.stack([L, C * np.cos(h), C * np.sin(h)], 1)


def _in_gamut(lin):
    return lin[(lin.min(axis=1) >= 0) & (lin.max(axis=1) <= 1)]


def skin_patches(held=False):
    """Skin tones (the linear scene): a grid of L* 30-80, C* 12-28, h 30-60 degrees within the sRGB gamut; held - a
    shifted grid (L* 35-75, C* 16-32, h 25-65) kept out of the training set to measure a fit on."""
    if held:
        lab = _lab_grid([35, 45, 55, 65, 75], [16, 24, 32], [25, 35, 45, 55, 65])
    else:
        lab = _lab_grid([30, 40, 50, 60, 70, 80], [12, 20, 28], [30, 40, 50, 60])
    return _in_gamut(linear_of_lab(lab))


def near_neutral_patches(held=False):
    """Near-neutrals (the linear scene): C* 2, 4, 6 on eight hues 45 degrees apart; held - C* 3, 5, 7 on hues shifted
    by 22.5 degrees, other L*."""
    if held:
        lab = _lab_grid([27, 42, 57, 72, 87], [3, 5, 7], np.arange(8) * 45 + 22.5)
    else:
        lab = _lab_grid([20, 35, 50, 65, 80, 92], [2, 4, 6], np.arange(8) * 45.0)
    return _in_gamut(linear_of_lab(lab))


def hsv_edge(hues_deg, s=1.0):
    """Linear sRGB colours of HSV with the hue in degrees, saturation s and value 1."""
    hh = (np.asarray(hues_deg, float) / 60.0) % 6
    k = lambda n: (n + hh) % 6                                       # noqa: E731
    f = lambda n: 1 - s * np.clip(np.minimum(k(n), 4 - k(n)), 0, 1)  # noqa: E731
    return color.srgb_decode(np.stack([f(5), f(3), f(1)], 1))


def edge_patches(held=False):
    """The gamut's edge (the linear scene): 24 hues 15 degrees apart, saturation 1 and 0.8, the scene x0.35, x0.7 and
    x1.4 (144 patches); held - the hues from 0 degrees, saturation 1, the scene x0.25, x0.5 and x1 (72)."""
    if held:
        rgb = hsv_edge(np.arange(24) * 15.0)
        return np.concatenate([rgb * k for k in (0.25, 0.5, 1.0)])
    rgb = np.concatenate([hsv_edge(np.arange(24) * 15.0 + 7.5, s) for s in (1.0, 0.8)])
    return np.concatenate([rgb * k for k in (0.35, 0.7, 1.4)])


def foliage_patches(held=False):
    """Foliage and grass (the linear scene): a grid of L* 25-65, C* 10-34, h 95-135 degrees within the sRGB gamut (100
    patches) - dark olive and yellow-green colours of middle chroma that the prior and the cube hardly hold; held - a
    shifted grid (L* 30-60, C* 14-30, h 100-125) kept out of the training set to measure a fit on."""
    if held:
        lab = _lab_grid([30, 40, 50, 60], [14, 22, 30], [100, 112.5, 125])
    else:
        lab = _lab_grid([25, 35, 45, 55, 65], [10, 18, 26, 34], [95, 105, 115, 125, 135])
    return _in_gamut(linear_of_lab(lab))


def patches(skin_w=None, nn_w=None, edge_w=None, foliage_w=None):
    """The patches of the training set in the table signal and their weights (SKIN_W, NN_W, EDGE_W, FOLIAGE_W when
    None): skin, near-neutrals and foliage within 0..1 (as ColorChecker), the gamut's edge as the sensor delivers it
    (camera.sensor - not clipped after the camera's matrix, as the prior: saturated colours leave 0..1 there). The order
    - skin, near-neutrals, edge, foliage - is part of the fit (the sums run in it)."""
    skin_w = SKIN_W if skin_w is None else skin_w
    nn_w = NN_W if nn_w is None else nn_w
    edge_w = EDGE_W if edge_w is None else edge_w
    foliage_w = FOLIAGE_W if foliage_w is None else foliage_w
    xs, ws = [], []
    for weight, lin in ((skin_w, skin_patches), (nn_w, near_neutral_patches)):
        if weight:
            p = camera.table_of_scene(lin())
            p = p[(p.max(axis=1) <= 1) & (p.min(axis=1) >= 0)]
            xs.append(p)
            ws.append(np.full(len(p), float(weight)))
    if edge_w:
        p = camera.sensor(camera.table_of_scene(edge_patches()))
        xs.append(p)
        ws.append(np.full(len(p), float(edge_w)))
    if foliage_w:
        p = camera.table_of_scene(foliage_patches())
        p = p[(p.max(axis=1) <= 1) & (p.min(axis=1) >= 0)]
        xs.append(p)
        ws.append(np.full(len(p), float(foliage_w)))
    return xs, ws


def patch_weights(weights=None):
    """(skin, near-neutral, edge, foliage) of training_set's weights: None - the defaults; a triple (skin, near-neutral,
    edge) - a fitter before the foliage patches, foliage 0."""
    w = tuple(weights) if weights else (None, None, None, None)
    if len(w) == 3:
        w += (0.0,)
    if len(w) != 4:
        raise ValueError(f"weights {weights!r}: (skin, near-neutral, edge[, foliage])")
    return w


def training_set(quick=False, prior=True, weights=None):
    """The colours fitted on, in the table signal (camera.py), and their weights:
    - the RGB cube of the table signal (13^3, quick 9^3), weighted down with chroma (1 at grey, 1/2 at C*ab = 35):
      photographs hold few strongly saturated colours;
    - ColorChecker's 24 patches at exposures from -4 to +3 stops around the metered one (those within the signal's
      0..1), weight 4 each;
    - the neutral axis from 2^-12 to the full scale, 64 points of weight 200: it carries the look's tone and exposure;
    - the photo prior (prior.py; 24^3 cells, quick 16^3) with the total weight PRIOR_WEIGHT, its colours brought to the
      signal as metered scenes - what the sensor delivers, not clipped after the camera's matrix: saturated colours
      leave 0..1 there, and the look's matrix gets them as the camera's does;
    - then the skin, near-neutral, gamut-edge and foliage patches (patches; weights - (skin, near-neutral, edge,
      foliage), the defaults SKIN_W, NN_W, EDGE_W, FOLIAGE_W when None; a triple leaves the foliage out -
      patch_weights)."""
    cube = grid(9 if quick else 13)
    lab = color.lab(color.srgb_encode(cube))
    x = [cube]
    w = [1 / (1 + (np.hypot(lab[:, 1], lab[:, 2]) / 35) ** 2)]
    cc = np.concatenate([camera.table_of_scene(color.srgb_decode(CC_SRGB) * 2.0 ** k) for k in range(-4, 4)])
    cc = cc[(cc.max(axis=1) <= 1) & (cc.min(axis=1) >= 0)]
    x.append(cc)
    w.append(np.full(len(cc), 4.0))
    greys = np.repeat(np.concatenate([[0], np.geomspace(2.0 ** -12, 1, 63)])[:, None], 3, axis=1)
    x.append(greys)
    w.append(np.full(len(greys), 200.0))
    pr = _prior(prior)
    if pr is not None:
        xp, wp = pr.cells(16 if quick else 24)
        if len(xp):
            xs = camera.sensor(camera.table_of_scene(xp))
            x.append(xs)
            w.append(wp * PRIOR_WEIGHT)
    xs, ws = patches(*patch_weights(weights))
    return np.concatenate(x + xs), np.concatenate(w + ws)


def camera_target(look):
    """The look as the camera should render it, on the table signal (camera.CameraTarget; one per look)."""
    ct = getattr(look, "_camera_target", None)
    if ct is None:
        ct = camera.CameraTarget(look)
        look._camera_target = ct
    return ct


def evaluate(look, hw, x709, domain=DOMAIN, use=None, camera_stages=None):
    """Scene colours (linear BT.709, grey 0.18) through the camera: (what the look wants, what the tables give).
    The tables run with all the camera's stages (model.common_stages) when the fitter fits with them (camera_stages,
    CAMERA_STAGES when None), as the camera runs them; without - when it does not. The renders run the tables so too
    (model.run_camera)."""
    s = camera.table_of_scene(x709)
    camera_stages = CAMERA_STAGES if camera_stages is None else camera_stages
    got = model.run_camera(s, hw, domain, use if use is not None else use_of(DEFAULT), stages=bool(camera_stages))
    return camera_target(look)(s), got


def accuracy(look, hw, use, domain=DOMAIN):
    """CIEDE2000 between the look and the tables on ColorChecker's 24 patches and on the RGB cube (17^3, every colour
    of the sRGB gamut's corners included): {"colorchecker": de, "cube": de}."""
    out = {}
    for k, x in (("colorchecker", color.srgb_decode(CC_SRGB)), ("cube", grid(17))):
        out[k] = color.de2000(*(color.lab(v) for v in evaluate(look, hw, x, domain, use)))
    return out


def mono_kind(out):
    """The target's display RGB on the training set: "neutral", "toned" (a black-and-white look) or "" (MONO_DEV, MONO_C)."""
    lab = color.lab(out)
    b = np.clip((lab[:, 0] / 2).astype(int), 0, 50)
    n = np.maximum(np.bincount(b, minlength=51), 1)
    mean = np.stack([np.bincount(b, lab[:, i], 51) / n for i in (1, 2)], 1)
    if np.percentile(np.hypot(*(lab[:, 1:] - mean[b]).T), 99) >= MONO_DEV:
        return ""
    return "neutral" if np.percentile(np.hypot(lab[:, 1], lab[:, 2]), 99) < MONO_C else "toned"


def plan(variant=DEFAULT, matrix=MATRIX, mono="", camera_stages=None, starts=None):
    """How many fit stages a recipe runs (at least; a stuck first stage adds a rerun), the starts (STARTS) and polish
    included: for the progress shown."""
    if mono:
        return 1 + bool(POLISH)
    camera_stages = CAMERA_STAGES if camera_stages is None else camera_stages
    starts = STARTS if starts is None else starts
    stages = stages_of(variant, matrix)
    safe = stages[0] != replace(RECIPES["curves"][3][0], matrix=matrix)
    n = len(stages) + safe
    if safe and starts in ("multi", "multi3"):
        n += len(stages)
    if camera_stages and starts in ("multi3", "plain2"):
        n += len(stages) + safe + 1
    return n + bool(POLISH)


def fit_stages(camera_stages=None):
    """model.STAGES of a fit with camera_stages (CAMERA_STAGES when None) or None."""
    camera_stages = CAMERA_STAGES if camera_stages is None else camera_stages
    if not camera_stages:
        return None
    stg = model.common_stages()
    return {k: stg[k] for k in STAGE_SETS[camera_stages]}


def target_stages(stg, g_power):
    """The stages the target goes through: stg with g^g_power."""
    if g_power != 1.0:
        ys, cs, G = stg["chroma"]
        stg = {**stg, "chroma": (ys, cs, (np.asarray(G, float) ** g_power).tolist())}
    return stg


@contextmanager
def staged(stg):
    """model.STAGES = stg inside the block (unchanged when stg is None), the previous value after."""
    old = model.STAGES
    if stg is not None:
        model.STAGES = stg
    try:
        yield
    finally:
        model.STAGES = old


def fit_state(target, variant=DEFAULT, domain=DOMAIN, quick=False, log=None, k_max=fit.K_MAX, prior=True, matrix=MATRIX,
              info=None, ctx=None, camera_stages=None, g_power=None, starts=None, weights=None):
    """The continuous State after the recipe's stages (with or without the look's matrix); target: a look on the scene -
    fitted through the camera (camera_target). A black-and-white look (mono_kind) gets one stage in every recipe
    (model.Cfg mono): the tone curve at the identity, with the matrix one weighted sum of the channels (like a film's
    sensitivity), k = 0 and one gamma curve for a neutral look, k = 1 and the tint from the gamma curves for a toned one.
    info (a dict, optional) gets "mono" (mono_kind) and "stages" (plan) before the first stage starts; ctx (a dict,
    optional) - what polish needs: the training set, the target's output on it, the look's kind, the starts' costs.
    camera_stages, g_power, starts - CAMERA_STAGES, G_POWER, STARTS when None; weights - training_set's."""
    camera_stages = CAMERA_STAGES if camera_stages is None else camera_stages
    with staged(fit_stages(camera_stages)):
        return _fit_state(target, variant, domain, quick, log, k_max, prior, matrix, info, ctx, camera_stages,
                          G_POWER if g_power is None else g_power, STARTS if starts is None else starts, weights)


def _fit_state(target, variant, domain, quick, log, k_max, prior, matrix, info, ctx, camera_stages, g_power, starts,
               weights):
    ct = camera_target(target)
    x, w = training_set(quick, prior, weights)
    out = ct(x)
    kind = mono_kind(out)
    if camera_stages in MAPPED:
        # the target through the stages after the sectors; the start (the neutral axis) does not depend on them
        out = model.stage_target(out, target_stages(fit_stages(camera_stages), g_power))
    st0 = fit.init_state(ct, domain)
    iters = 12 if quick else 40
    if ctx is not None:
        ctx.update(x=x, w=w, out=out, kind=kind, k_max=k_max, domain=domain)
    if info is not None:
        info.update(mono=kind, stages=plan(variant, matrix, kind, camera_stages, starts), iters=iters)
    if kind:
        cfg = model.Cfg(matrix=matrix, sat=False, sectors=False, mono=kind)
        if matrix:      # start within the constraint: every row the luma weights (the gamma's start is the neutral axis)
            st0.off = model.off_of(np.tile([0.299, 0.587, 0.114], (3, 1)))
        st = fit.fit(out, x, st0, cfg, domain, w, iters=iters, reg=fit.make_reg(cfg, st0, k_max=k_max), log=log)
        st.k = 0.0 if kind == "neutral" else 1.0
        return st
    stages = stages_of(variant, matrix)
    curves = replace(RECIPES["curves"][3][0], matrix=matrix)

    def run(st, cfgs, first=None):
        """The stages from st; returns the State and the last stage's cost (regulariser included)."""
        info_ = {}
        for j, cfg in enumerate(cfgs):
            if j == 0 and first is not None:
                st, info_ = first
                continue
            info_ = {}
            st = fit.fit(out, x, st, cfg, domain, w, iters=iters, reg=fit.make_reg(cfg, st, k_max=k_max), log=log,
                         info=info_)
        return st, info_.get("cost", np.inf)

    cfg1 = stages[0]
    info1 = {}
    st1 = fit.fit(out, x, st0, cfg1, domain, w, iters=iters, reg=fit.make_reg(cfg1, st0, k_max=k_max), log=log, info=info1)
    st, cost = run(st0, stages, first=(st1, info1))
    costs = {"first": float(cost)}
    if cfg1 != curves:
        # Safeguard for the first stage, which starts from the identity: a look that swaps the colour channels can
        # stop the first stage far from the answer while "curves" alone gets close. The "curves" stage is fitted from
        # the same start; when the first stage - though it varies more - ends STALL times higher than it (stuck: 40 to
        # 120 times; working looks 1.0-1.4), or takes no step, the stages are run again from the curves result and the
        # result whose last stage ends lower is kept. Where the first stage works nothing changes. STARTS "multi",
        # "multi3": always
        infoc = {}
        stc = fit.fit(out, x, st0, curves, domain, w, iters=iters, reg=fit.make_reg(curves, st0, k_max=k_max), log=log,
                      info=infoc)
        multi = starts in ("multi", "multi3")
        if multi or info1["steps"] == 0 or info1["cost"] > STALL * infoc["cost"]:
            if info is not None and not multi:
                info["stages"] += len(stages)
            st2, cost2 = run(stc, stages)
            costs["curves"] = float(cost2)
            if not multi:
                (log or print)(f"fit_state: {variant}: stage 1 ended at {info1['cost']:.1f} ({info1['steps']} steps), "
                               f"the curves stage at {infoc['cost']:.1f}; last stage {cost:.1f}, from the curves result "
                               f"{cost2:.1f} - {'taken' if cost2 < cost else 'the first kept'}")
            if cost2 < cost:
                st, cost = st2, cost2
    if starts in ("multi3", "plain2") and camera_stages:
        # The start from the fit without the camera stages (the plain target, model.STAGES None, the same weights): its
        # last stage is refitted with this fit's target and stages, so its cost compares with the other starts'
        old = model.STAGES
        model.STAGES = None
        try:
            stp = _fit_state(target, variant, domain, quick, log, k_max, prior, matrix, None, None, "", 1.0, "greys",
                             weights)
        finally:
            model.STAGES = old
        cfg = stages[-1]
        info3 = {}
        st3 = fit.fit(out, x, stp, cfg, domain, w, iters=iters, reg=fit.make_reg(cfg, stp, k_max=k_max), log=log,
                      info=info3)
        costs["plain"] = float(info3["cost"])
        if info3["cost"] < cost:
            st, cost = st3, float(info3["cost"])
    if ctx is not None and len(costs) > 1:
        ctx["starts"] = dict(costs, taken=min(costs, key=costs.get))
    return st


def polish(hw: model.Hardware, st: model.State, ctx, use, mode=POLISH, iters=POLISH_ITERS, log=None, info=None):
    """The refit after quantisation: the curves (the gamma and tone knots of the continuous fit; mode "curves_k" - and
    k) are fitted again with the other tables quantised and run as the camera runs them (model.hardware_state: the
    look's matrix composed with the camera's in Q7, the windows with their effective widths), then quantised.
    Quantisation loses about 0.05 dE on skin tones in the median of the bench's looks; the curves win part of it back.
    Returns the new tables (only gamma12, tone10 and with k - k_q change)."""
    if not mode:
        return hw
    sh, use2 = model.hardware_state(hw, use)
    sh.gamma, sh.tone = st.gamma.copy(), st.tone.copy()
    run_cfg = model.cfg_of_use(use2)
    kind = ctx["kind"]
    with_k = mode == "curves_k" and run_cfg.sat and not kind
    if with_k:
        sh.k = st.k
    if kind == "neutral":
        run_cfg = replace(run_cfg, mono="neutral")
    pk = fit.CurvesPacker(run_cfg, sh, with_k)
    reg_cfg = model.Cfg(matrix=False, sat=with_k, sectors=False, mono=kind)
    sp = fit.fit(ctx["out"], ctx["x"], sh, run_cfg, ctx["domain"], ctx["w"], iters=iters,
                 reg=fit.make_reg(reg_cfg, sh, k_max=ctx["k_max"]), log=log, info=info, packer=pk)
    q = model.quantise(sp)
    out = model.Hardware(**{**hw.__dict__})
    out.gamma12, out.tone10 = q.gamma12, q.tone10
    if with_k:
        out.k_q = q.k_q
    return out


def fit_look(target, variant=DEFAULT, domain=DOMAIN, quick=False, log=None, matrix=MATRIX, prior=True, info=None,
             polish_mode=POLISH, camera_stages=None, g_power=None, starts=None, weights=None, ctx=None):
    """A look -> the quantised tables (model.Hardware): fit_state, quantisation and polish (polish_mode), both with the
    camera stages of camera_stages in the model. The fitter before the stages: camera_stages="", starts="greys",
    weights=(0, 0, 0); the fitter before the foliage patches: weights=(None, None, None, 0). ctx (a dict, optional)
    gets fit_state's."""
    ctx = {} if ctx is None else ctx
    camera_stages = CAMERA_STAGES if camera_stages is None else camera_stages
    with staged(fit_stages(camera_stages)):
        st = fit_state(target, variant, domain, quick, log, prior=prior, matrix=matrix, info=info, ctx=ctx,
                       camera_stages=camera_stages, g_power=g_power, starts=starts, weights=weights)
        return polish(model.quantise(st), st, ctx, use_of(variant, matrix), polish_mode, log=log)


# ------------------------------------------------------------------ the tables as plain data (the fit cache)
_HW_ARRAYS = ("matrix_q7", "gamma12", "tone10", "a_sat", "a_hue", "a_lum", "h0", "hw", "c0", "cw", "y0", "yw", "prof")


def hardware_dict(hw: model.Hardware) -> dict:
    """The tables as JSON-able integers (every field of model.Hardware)."""
    return {**{k: np.asarray(getattr(hw, k)).astype(int).tolist() for k in _HW_ARRAYS}, "k_q": int(hw.k_q),
            "mask": int(hw.mask)}


def hardware_of_dict(d: dict) -> model.Hardware:
    a = {k: np.array(d[k], dtype=int) for k in _HW_ARRAYS}
    return model.Hardware(a["matrix_q7"], a["gamma12"], a["tone10"], int(d["k_q"]), a["a_sat"], a["a_hue"], a["a_lum"],
                          a["h0"], a["hw"], a["c0"], a["cw"], a["y0"], a["yw"], a["prof"], int(d["mask"]))
