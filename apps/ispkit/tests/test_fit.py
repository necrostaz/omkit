"""ispkit fitting tests: the .cube look, the photo prior, the training set and a fit (stdlib unittest). Run from the
repository root:

    python -m unittest discover -s OMKit/apps -t OMKit/apps
"""
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

from ispkit import camera, color, cube, fit, ispfile, model, prior, train


def cube_text(fn, n=9, head=""):
    """A .cube of size n with the output fn(rgb) at its nodes (red fastest)."""
    v = np.linspace(0, 1, n)
    b, g, r = np.meshgrid(v, v, v, indexing="ij")
    out = np.clip(fn(np.stack([r.ravel(), g.ravel(), b.ravel()], 1)), 0, 1)
    return head + f"LUT_3D_SIZE {n}\n" + "".join(f"{a:.6f} {c:.6f} {d:.6f}\n" for a, c, d in out)


def warm(rgb):
    y = rgb @ np.array([0.2126, 0.7152, 0.0722])
    s = y[:, None] + (rgb - y[:, None]) * 1.2
    return (0.5 + (s - 0.5) * 1.1) * np.array([1.03, 1.0, 0.94])


class Cube(unittest.TestCase):
    def test_identity(self):
        """An identity LUT with sRGB in and out renders the scene as plain sRGB"""
        t = cube.CubeTarget(text=cube_text(lambda x: x, 17))
        self.assertEqual((t.enc_in, t.enc_out, t.n), ("srgb", "srgb", 17))
        x = np.random.default_rng(0).uniform(0, 1, (500, 3))
        self.assertLess(np.abs(t(x) - color.srgb_encode(x)).max(), 1e-6)

    def test_guess_and_domain(self):
        t = cube.CubeTarget(text=cube_text(lambda x: x, 2, '# Cineon log input, Rec709 output\n'))
        self.assertEqual((t.enc_in, t.enc_out), ("cineon", "bt1886"))
        t = cube.CubeTarget(text=cube_text(lambda x: x, 2, 'TITLE "x"\n# ACEScct\n'))
        self.assertEqual((t.enc_in, t.enc_out, t.title), ("acescct", "srgb", "x"))
        t = cube.CubeTarget(text=cube_text(lambda x: x, 2, "DOMAIN_MIN 0 0 0\nDOMAIN_MAX 2 2 2\n"), enc_in="linear")
        self.assertAlmostEqual(float(t.apply(np.array([[1.0, 1.0, 1.0]]))[0, 0]), 0.5)

    def test_refused(self):
        for text in ("LUT_1D_SIZE 2\n0 0 0\n1 1 1\n", "LUT_3D_SIZE 3\n0 0 0\n", "hello\n",
                     cube_text(lambda x: x, 2, "DOMAIN_MIN 1 1 1\nDOMAIN_MAX 0 0 0\n")):
            with self.assertRaises(ValueError):
                cube.CubeTarget(text=text)
        with self.assertRaises(ValueError):
            cube.CubeTarget(text=cube_text(lambda x: x, 2), enc_in="slog3")


class Prior(unittest.TestCase):
    def test_bundled(self):
        pr = prior.load()
        for b in prior.BINS:
            x, w = pr.cells(b)
            self.assertEqual((x.shape[1], x.dtype, w.dtype), (3, np.float64, np.float64))
            self.assertAlmostEqual(float(w.sum()), 1.0, places=9)
            self.assertTrue(np.all(x >= 0) and np.all(x <= 1))
        self.assertGreater(len(pr.cells(24)[0]), len(pr.cells(16)[0]))

    def test_build_save_load(self):
        rng = np.random.default_rng(3)
        with tempfile.TemporaryDirectory() as tmp:
            for i in range(3):
                a = (rng.uniform(0, 1, (60, 90, 3)) * 255).astype(np.uint8)
                Image.fromarray(a).save(Path(tmp) / f"p{i}.png")
            Path(tmp, "notes.txt").write_text("not a picture")
            paths = prior.pictures_in(tmp)
            self.assertEqual(len(paths), 3)
            imgs = [prior.load_picture(p) for p in paths]
            pr = prior.build(imgs, description="test")
            out = prior.save(pr, Path(tmp) / "mine")
            self.assertEqual(out.suffix, ".npz")
            back = prior.load(out)
            for b in prior.BINS:
                self.assertTrue(np.array_equal(back.cells(b)[0], pr.cells(b)[0]))
                self.assertTrue(np.array_equal(back.cells(b)[1], pr.cells(b)[1]))
            self.assertEqual((back.info["pictures"], back.info["pixels"]), (3, 3 * 60 * 90))
            self.assertEqual(back.digest, pr.digest)
            # one cell per distinct bin: the mean linear colour of a single-colour picture is that colour
            one = prior.bin_pixels([np.full((10, 3), 128, np.uint8)], [1.0], 24)
            self.assertEqual(len(one[0]), 1)
            self.assertAlmostEqual(float(one[0][0, 0]), float(color.srgb_decode(128 / 255)))
            Path(tmp, "bad.npz").write_bytes(b"not a zip")
            with self.assertRaises(ValueError):
                prior.load(Path(tmp) / "bad.npz")


class Fit(unittest.TestCase):
    def test_training_set(self):
        none = (0, 0, 0)
        x, w = train.training_set(quick=True, weights=none)
        x0, w0 = train.training_set(quick=True, prior=False, weights=none)
        n = len(prior.load().cells(16)[0])
        self.assertEqual(len(x), len(x0) + n)
        self.assertAlmostEqual(float(w[len(x0):].sum()), train.PRIOR_WEIGHT, places=6)
        # the patches come last, with their weights
        xp, wp = train.training_set(quick=True, prior=False, weights=(2, 1, 3))
        self.assertTrue(np.array_equal(xp[:len(x0)], x0))
        self.assertEqual(set(np.unique(wp[len(x0):]).tolist()), {1.0, 2.0, 3.0})
        self.assertEqual(int((wp[len(x0):] == 3).sum()), len(train.edge_patches()))
        # a fourth weight is the foliage's; a triple leaves it out, the default has it last
        xf, wf = train.training_set(quick=True, prior=False, weights=(0, 0, 0, 5))
        self.assertTrue(np.array_equal(xf[:len(x0)], x0))
        self.assertEqual(len(xf) - len(x0), 100)
        self.assertTrue(np.all(wf[len(x0):] == 5))
        xd, wd = train.training_set(quick=True, prior=False)
        self.assertTrue(np.all(wd[-100:] == train.FOLIAGE_W))
        self.assertEqual(train.patch_weights((1, 2, 3)), (1, 2, 3, 0.0))
        with self.assertRaises(ValueError):
            train.patch_weights((1, 2))

    def test_patches_held_apart(self):
        """The held-out patches (to measure a fit on) are not the training ones"""
        for f in (train.skin_patches, train.near_neutral_patches, train.edge_patches, train.foliage_patches):
            a, b = f(), f(True)
            self.assertGreater(len(a), 20)
            self.assertGreater(np.abs(a[:, None] - b[None]).sum(axis=2).min(), 1e-3, f.__name__)

    def test_quick_fit(self):
        """A quick fit of a warm look: the copy is close on ColorChecker, the tables write an .isp block"""
        t = cube.CubeTarget(text=cube_text(warm), name="warm")
        info = {}
        hw = train.fit_look(t, "best", quick=True, info=info, log=lambda s: None)
        self.assertEqual(info["mono"], "")
        self.assertEqual(info["stages"], train.plan("best"))
        acc = train.accuracy(t, hw, train.use_of("best"))
        self.assertLess(float(acc["colorchecker"].mean()), 2.0)
        self.assertEqual(len(ispfile.ispb_om5m2(hw)), ispfile.ISPB_SIZE)
        back = train.hardware_of_dict(train.hardware_dict(hw))
        self.assertEqual(ispfile.ispb_om5m2(back), ispfile.ispb_om5m2(hw))

    def test_mono(self):
        t = cube.CubeTarget(text=cube_text(lambda x: np.repeat((x @ np.array([0.3, 0.55, 0.15]))[:, None], 3, 1)))
        info = {}
        hw = train.fit_look(t, "full", quick=True, info=info, log=lambda s: None)
        self.assertEqual((info["mono"], info["stages"]), ("neutral", train.plan("full", mono="neutral")))
        self.assertEqual(hw.k_q, 0)

    def test_polish(self):
        """The refit after quantisation changes only the curves and k, and does not raise the cost"""
        t = cube.CubeTarget(text=cube_text(warm), name="warm")
        ctx = {}
        st = train.fit_state(t, "full", quick=True, prior=False, log=lambda s: None, ctx=ctx)
        hw = model.quantise(st)
        info = {}
        hp = train.polish(hw, st, ctx, train.use_of("full"), "curves_k", iters=5, info=info)
        self.assertLessEqual(info["cost"], info["cost0"])
        for n in ("matrix_q7", "a_sat", "a_hue", "a_lum", "h0", "hw", "c0", "cw", "y0", "yw", "prof"):
            self.assertTrue(np.array_equal(getattr(hp, n), getattr(hw, n)), n)
        self.assertIs(train.polish(hw, st, ctx, train.use_of("full"), ""), hw)

    def test_defaults(self):
        """The fitter's defaults: the target through the camera's stages, the skin and foliage weights, three starts"""
        self.assertEqual((train.SKIN_W, train.NN_W, train.EDGE_W, train.FOLIAGE_W, train.POLISH),
                         (10.0, 4.0, 0.0, 4.0, "curves_k"))
        self.assertEqual((train.CAMERA_STAGES, train.G_POWER, train.STARTS), ("gc6", 0.35, "multi3"))
        self.assertEqual(set(train.fit_stages()), {"six_g", "chroma", "ccap"})
        self.assertIsNone(train.fit_stages(""))

    def test_stage_target(self):
        """The target through the stages: greys unchanged, low chroma in the shadows lowered (less with g^0.35), g^0 -
        only the limit"""
        stg = train.fit_stages("gc6")
        grey = np.full((4, 3), [[0.05], [0.2], [0.5], [0.9]])
        self.assertTrue(np.allclose(model.stage_target(grey, stg), grey))
        dark = np.array([[0.12, 0.10, 0.10]])
        c = lambda v: np.hypot(*color.lab(v)[:, 1:].T)[0]     # noqa: E731
        full, part = (model.stage_target(dark, train.target_stages(stg, g)) for g in (1.0, 0.35))
        self.assertLess(c(full), c(part))
        self.assertLess(c(part), c(dark))
        self.assertTrue(np.allclose(model.stage_target(dark, train.target_stages(stg, 0.0)), dark))
        self.assertIsNone(model.STAGES)

    def test_starts(self):
        """Three starts, the one with the lowest cost kept; the stages are in the model only during the fit; the
        progress plan counts every stage that runs"""
        t = cube.CubeTarget(text=cube_text(warm), name="warm")
        ctx, info, n = {}, {}, []

        def log(s):
            if s.strip().startswith("iter 0"):
                n.append(1)
        train.fit_look(t, "full", quick=True, prior=False, log=log, ctx=ctx, info=info)
        self.assertIsNone(model.STAGES)
        st = ctx["starts"]
        self.assertEqual(set(st) - {"taken"}, {"first", "curves", "plain"})
        self.assertEqual(st["taken"], min((k for k in st if k != "taken"), key=st.get))
        self.assertEqual(info["stages"], train.plan("full"))
        self.assertEqual(len(n), info["stages"])

    def test_earlier_fitter(self):
        """The earlier fitter (no camera stages, one start, no extra patches) is a choice of the arguments"""
        t = cube.CubeTarget(text=cube_text(warm), name="warm")
        ctx = {}
        hw = train.fit_look(t, "full", quick=True, prior=False, log=lambda s: None, camera_stages="", starts="greys",
                            weights=(0, 0, 0), ctx=ctx)
        self.assertNotIn("starts", ctx)
        self.assertEqual(len(ispfile.ispb_om5m2(hw)), ispfile.ISPB_SIZE)

    def test_foliage(self):
        """The foliage patches lie in the greens of foliage (hue 90-140 degrees), inside sRGB; without them (the earlier
        fitter) the tables differ"""
        for held in (False, True):
            p = train.foliage_patches(held)
            self.assertTrue(((p >= 0) & (p <= 1)).all())
            lab = color.lab(color.srgb_encode(p))
            h = np.degrees(np.arctan2(lab[:, 2], lab[:, 1])) % 360
            self.assertTrue(((h > 90) & (h < 140)).all())
        t = cube.CubeTarget(text=cube_text(warm), name="warm")
        a = train.fit_look(t, "full", quick=True, prior=False, log=lambda s: None)
        b = train.fit_look(t, "full", quick=True, prior=False, log=lambda s: None, weights=(None, None, None, 0))
        self.assertNotEqual(train.hardware_dict(a), train.hardware_dict(b))

    def test_camera_target(self):
        """The metered grey of the camera reaches the look as the scene's 0.18"""
        t = cube.CubeTarget(text=cube_text(lambda x: x, 33), enc_in="linear")
        ct = train.camera_target(t)
        got = ct(camera.table_of_scene(np.full((1, 3), 0.18)))
        self.assertLess(abs(float(got[0, 1]) - 0.18), 2e-3)


class Speed(unittest.TestCase):
    """The faster paths of the fit give the same numbers as the plain ones, to the bit"""

    def test_reg_jac_groups(self):
        """The regulariser's Jacobian by groups of columns = column by column, for every recipe stage, black-and-white
        looks and the refit of the curves after quantisation"""
        rng = np.random.default_rng(5)
        st0 = model.State(gamma=np.tile(np.linspace(0, 1, model.KG) ** 0.6, (3, 1)), tone=np.linspace(0, 1, model.KT),
                          k=1.6)
        st0.A = rng.normal(0, 0.1, (3, 12))
        cases = [(cfg, model.Packer(cfg, st0), cfg) for variant in train.RECIPES for matrix in (True, False)
                 for cfg in train.stages_of(variant, matrix)]
        cases += [(c, model.Packer(c, st0), c) for c in (model.Cfg(sat=False, sectors=False, mono="neutral"),
                                                          model.Cfg(sat=False, sectors=False, mono="toned"))]
        for with_k in (True, False):
            run = model.Cfg()
            cases.append((run, fit.CurvesPacker(run, st0, with_k), model.Cfg(matrix=False, sat=with_k, sectors=False)))
        for cfg, pk, reg_cfg in cases:
            reg = fit.make_reg(reg_cfg, st0)
            for t in range(2):
                v = pk.vector(st0) + (rng.normal(0, 0.02, pk.n) if t else 0)
                rr = reg(pk.state(v, st0))
                self.assertTrue(np.array_equal(fit.reg_jac(reg, pk, v, st0, rr), fit.reg_jac_cols(reg, pk, v, st0, rr)),
                                (cfg, type(pk).__name__))

    def test_lab_jac(self):
        """lab_jac's Jacobian = the einsum of its four factors"""
        rgb = np.random.default_rng(1).uniform(-0.1, 1.1, (5000, 3))
        lab, J = fit.lab_jac(rgb)
        v = np.clip(rgb, 0, 1)
        dlin = np.where(v <= 0.04045, 1 / 12.92, 2.4 / 1.055 * np.power((v + 0.055) / 1.055, 1.4))
        xyz = color.srgb_decode(v) @ color.M709.T / color.WHITE_D65
        dfx = np.where(xyz > 216 / 24389, 1 / 3 * np.cbrt(np.maximum(xyz, 1e-12)) ** -2, 24389 / 27 / 116)
        Lf = np.array([[0, 116, 0], [500, -500, 0], [0, 200, -200]], float)
        self.assertTrue(np.array_equal(J, np.einsum("ij,nj,jk,nk->nik", Lf, dfx, color.M709 / color.WHITE_D65[:, None],
                                                    dlin)))
        self.assertTrue(np.array_equal(lab, color.lab(rgb)))


if __name__ == "__main__":
    unittest.main()
