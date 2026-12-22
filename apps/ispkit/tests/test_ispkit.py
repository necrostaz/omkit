"""ispkit unit tests (stdlib unittest). Run from the repository root:

    python -m unittest discover -s OMKit/apps -t OMKit/apps
"""
import io
import struct
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

from ispkit import camera, cani, canister, editors, gpu, ispfile, model, picture, render

PRESETS = Path(__file__).resolve().parents[3] / "resources" / "modules" / "filmlook" / "presets"


def _presets():
    return sorted(PRESETS.glob("*.ISP"))


def _tiff_with_color_matrix(cm):
    """A minimal little-endian TIFF as the camera writes its MakerNote: IFD0 -> Exif IFD -> MakerNote ("OM SYSTEM"
    header, offsets from its own start) -> ImageProcessing (0x2040) -> ColorMatrix (0x0200, nine int16)"""
    def ifd(entries):
        return struct.pack("<H", len(entries)) + b"".join(struct.pack("<HHII", *e) for e in entries) + struct.pack("<I", 0)
    mn_head = b"OM SYSTEM\0\0\0II\x04\0"
    ip_at = len(mn_head) + 2 + 12 + 4
    cm_at = ip_at + 2 + 12 + 4
    mn = (mn_head + ifd([(0x2040, 13, 1, ip_at)]) + ifd([(0x0200, 3, 9, cm_at)])
          + struct.pack("<9h", *np.asarray(cm).ravel().tolist()))
    exif_at = 8 + 2 + 12 + 4
    mn_at = exif_at + 2 + 12 + 4
    return (b"II*\0" + struct.pack("<I", 8) + ifd([(0x8769, 4, 1, exif_at)])
            + ifd([(0x927C, 7, len(mn), mn_at)]) + mn)


def _neutral_tables():
    """A plain table set: linear gamma, a gentle tone, no sectors"""
    st = model.State(gamma=np.tile(np.linspace(0, 1, model.KG) ** 0.6, (3, 1)), tone=np.linspace(0, 1, model.KT))
    return model.quantise(st)


class IspFile(unittest.TestCase):
    def test_round_trip(self):
        hw = _neutral_tables()
        hw.a_sat[3] = 120
        hw.a_hue[7] = -455
        data = ispfile.write("Round Trip 100", "OM5M2", ispfile.ispb_om5m2(hw), meta={"domain": "lin"},
                             extra=[(b"CANI", cani.generic(1, "Round Trip 100", "100"))])
        f = ispfile.read(data)
        self.assertEqual((f["name"], f["platform"], f["version"]), ("Round Trip 100", "OM5M2", (1, 0)))
        self.assertEqual(sorted(f["sections"]), ["CANI", "ISPB", "META"])
        back = ispfile.hardware_from_ispb(f["sections"]["ISPB"])
        for k in ("matrix_q7", "gamma12", "tone10", "a_sat", "a_hue", "a_lum", "h0", "hw", "c0", "cw", "y0", "yw", "prof"):
            self.assertTrue(np.array_equal(getattr(back, k), getattr(hw, k)), k)
        self.assertEqual(ispfile.meta_of(f["sections"]["META"]), {"domain": "lin"})
        self.assertEqual(ispfile.peek_header(data)["name"], "Round Trip 100")
        self.assertTrue(all(s["ok"] for s in ispfile.list_sections(data)))

    def test_damage_is_found(self):
        data = bytearray(ispfile.write("X", "OM5M2", ispfile.ispb_om5m2(_neutral_tables())))
        data[200] ^= 0xFF
        with self.assertRaises(ValueError):
            ispfile.read(bytes(data))
        self.assertFalse(ispfile.list_sections(bytes(data))[0]["ok"])
        with self.assertRaises(ValueError):
            ispfile.read(b"not an isp file" * 8)

    def test_use_of_present(self):
        self.assertEqual(ispfile.use_of_present(0x1F), ("matrix", "sat", "sectors"))
        self.assertEqual(ispfile.use_of_present(ispfile.PRESENT_GAMMA | ispfile.PRESENT_TONE), ())

    @unittest.skipUnless(_presets(), "no bundled presets")
    def test_bundled_presets(self):
        for p in _presets():
            f = ispfile.read(p.read_bytes())
            b = f["sections"]["ISPB"]
            self.assertEqual(len(b), ispfile.ISPB_SIZE, p.name)
            hw = ispfile.hardware_from_ispb(b)
            present = struct.unpack_from("<H", b, 2)[0]
            again = ispfile.ispb_om5m2(hw, struct.unpack_from("<H", b, 4)[0], bool(present & ispfile.PRESENT_MATRIX))
            self.assertEqual(again[:2] + again[4:], b[:2] + b[4:], p.name)
            info = cani.parse(f["sections"]["CANI"])
            self.assertEqual(info["kind"], cani.KIND_DRAW)
            self.assertEqual(len(editors.show(b)["curve"]), 64)


class Cassettes(unittest.TestCase):
    def test_generics(self):
        self.assertEqual(len(cani.GENERICS), len(canister.GENERICS))
        for i in range(len(cani.GENERICS)):
            blob = cani.generic(i, "Some Film 400", "400")
            info = cani.parse(blob)
            self.assertEqual((info["name"], info["iso"]), ("Some Film 400", "400"))
            self.assertTrue(canister.limits(blob)["ok"])
        png = canister.render_png(cani.generic(0, "Some Film 400", "400"))
        self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")

    def test_generic_choice(self):
        self.assertEqual(cani.GENERICS[cani.default_generic("Ilford HP5 400")][0], "bw")
        self.assertEqual(cani.GENERICS[cani.default_generic("Something Else")][0], "filmlook")
        self.assertEqual(cani.guess_iso("Vision3 500T"), "500T")

    def test_refuses_kind_3(self):
        blob = bytearray(cani.generic(0))
        blob[2] = cani.KIND_GENERIC
        with self.assertRaises(ValueError):
            cani.parse(bytes(blob))


class Model(unittest.TestCase):
    def test_grey_stays_grey(self):
        hw = _neutral_tables()
        s = camera.table_of_scene(np.linspace(0, 1, 50)[:, None] * np.ones(3) * 0.18 * 4)
        out = model.run_hardware(s, hw, "lin", ())
        self.assertTrue(np.all((out >= 0) & (out <= 1)))
        self.assertTrue(np.allclose(out * 255, np.round(out * 255)))            # 8-bit output
        self.assertLessEqual(np.abs(out - out.mean(axis=1, keepdims=True)).max() * 255, 1.0 + 1e-9)
        self.assertTrue(np.all(np.diff(out[:, 1]) >= 0))                         # monotone in the light

    def test_sector_hue_shift_moves_hue(self):
        hw = _neutral_tables()
        hw.prof[:, model.PROFILE_ORDER.index("c_hue")] = model.PROF_ONE           # the hue shift at full strength
        s = camera.table_of_scene(np.array([[1.0, 0.05, 0.05]]))
        base = model.run_hardware(s, hw, "lin", ("sectors",))
        hw.a_hue[:] = 2731                                                         # +30 degrees in every sector
        moved = model.run_hardware(s, hw, "lin", ("sectors",))
        self.assertGreater(np.abs(moved - base).max(), 0.02)

    def test_frame_matrix(self):
        """A shot's own S+80 from its MakerNote; a look's matrix composed with it, as the camera does"""
        m3000 = np.array([[160, -12, -20], [-40, 170, -2], [-1, -72, 201]])           # a 3000 K shot's S+80, Q7
        data = _tiff_with_color_matrix(2 * m3000)
        self.assertTrue(np.array_equal(camera.matrix_of_orf(data), m3000 / 128.0))
        jpeg = b"\xff\xd8\xff\xe1" + struct.pack(">H", len(data) + 8) + b"Exif\0\0" + data
        self.assertTrue(np.array_equal(camera.matrix_of_orf(jpeg), m3000 / 128.0))
        self.assertIsNone(camera.matrix_of_orf(b"II*\0" + bytes(12)))
        self.assertIs(camera.frame_matrix(b"not a shot"), camera.S80)
        hw = _neutral_tables()
        hw.matrix_q7 = np.array([[100, 20, 8], [10, 110, 8], [4, 24, 100]])
        raw = np.random.default_rng(2).uniform(0, 1, (500, 3))
        use = ("matrix", "sat", "sectors")
        self.assertTrue(np.array_equal(model.run_hardware(camera.table_of_raw(raw), hw, "lin", use),
                                       model.run_hardware(camera.table_of_raw(raw, camera.S80), hw, "lin", use, camera.S80)))
        m = m3000 / 128.0
        got = model.run_hardware(camera.table_of_raw(raw, m), hw, "lin", use, m)
        want = model.run_hardware(raw @ (model.compose_q7(hw.matrix_q7, m3000) / 128.0).T / camera.FULL_SCALE,
                                  hw, "lin", ("sat", "sectors"))
        self.assertLessEqual(np.abs(got - want).max() * 255, 1.0 + 1e-9)

    @unittest.skipUnless(gpu.available(), "no torch with CUDA")
    def test_gpu_copy(self):
        hw = _neutral_tables()
        hw.a_sat[2], hw.a_hue[5], hw.a_lum[8] = 200, 1500, 50
        rng = np.random.default_rng(1)
        s = rng.uniform(-0.05, 1.1, (20000, 3))
        cpu = model.run_hardware(s, hw, "lin", ("matrix", "sat", "sectors"))
        dev = gpu.run_hardware(s, hw, "lin", ("matrix", "sat", "sectors"))
        self.assertIsNotNone(dev)
        self.assertLessEqual(np.abs(cpu - dev).max() * 255, 1.0 + 1e-9)


class CameraRender(unittest.TestCase):
    """Renders run the tables as the camera does: with the camera's stages after them (model.run_camera), the same as
    train.evaluate scores a fit; stages=False - the tables alone"""

    USE = ("matrix", "sat", "sectors")

    @staticmethod
    def _case():
        hw = _neutral_tables()
        hw.a_sat[2], hw.a_hue[5], hw.k_q = 200, 1500, 170
        rng = np.random.default_rng(4)
        x = rng.uniform(0, 1.6, (6000, 3)) ** 2.2
        x[:2000] *= 0.06                    # shadows of low chroma: there the stages act the most
        return hw, x

    def test_run_camera_is_evaluate(self):
        from ispkit import cube, train
        hw, x = self._case()
        s = camera.table_of_scene(x)
        ident = "LUT_3D_SIZE 2\n" + "".join(f"{r} {g} {b}\n" for b in (0, 1) for g in (0, 1) for r in (0, 1))
        _, got = train.evaluate(cube.CubeTarget(text=ident), hw, x, use=self.USE)
        self.assertTrue(np.array_equal(model.run_camera(s, hw, "lin", self.USE), got))
        raw = model.run_camera(s, hw, "lin", self.USE, stages=False)
        self.assertTrue(np.array_equal(raw, model.run_hardware(s, hw, "lin", self.USE)))
        self.assertGreater(np.abs(raw - got).max() * 255, 10)
        dark = (got.max(1) < 0.3) & (np.ptp(got, 1) > 0)
        self.assertGreater(np.ptp(raw[dark], 1).mean(), np.ptp(got[dark], 1).mean())    # shadows: more chroma without

    def test_explicit_stages_ignore_the_fit(self):
        """A render while a fit on another thread holds its stages in model.STAGES is the same"""
        from unittest import mock
        hw, x = self._case()
        s = camera.table_of_scene(x)
        want = model.run_camera(s, hw, "lin", self.USE)
        raw = model.run_camera(s, hw, "lin", self.USE, stages=False)
        with mock.patch.object(model, "STAGES", model.common_stages()):
            self.assertTrue(np.array_equal(model.run_camera(s, hw, "lin", self.USE), want))
            self.assertTrue(np.array_equal(model.run_camera(s, hw, "lin", self.USE, stages=False), raw))
            self.assertTrue(np.array_equal(model.run_hardware(s, hw, "lin", self.USE), want))  # the default: the fit's

    def test_run_tables(self):
        hw, x = self._case()
        s = camera.table_of_scene(x)
        mm, used = render.run_tables(s, hw, "lin", self.USE, use_gpu=False)
        self.assertEqual(used, "cpu")
        self.assertTrue(np.array_equal(mm, model.run_camera(s, hw, "lin", self.USE)))
        mm, _ = render.run_tables(s, hw, "lin", self.USE, use_gpu=False, stages=False)
        self.assertTrue(np.array_equal(mm, model.run_hardware(s, hw, "lin", self.USE)))

    @unittest.skipUnless(gpu.available(), "no torch with CUDA")
    def test_gpu_stages(self):
        hw, x = self._case()
        s = camera.table_of_scene(x)
        stg = model.camera_stages()
        dev = gpu.run_hardware(s, hw, "lin", self.USE, stages=stg)
        self.assertIsNotNone(dev)
        self.assertLessEqual(np.abs(dev - model.run_camera(s, hw, "lin", self.USE)).max() * 255, 1.0 + 1e-9)
        mm, used = render.run_tables(s, hw, "lin", self.USE)
        self.assertEqual(used, "gpu")
        self.assertLessEqual(np.abs(mm - model.run_camera(s, hw, "lin", self.USE)).max() * 255, 1.0 + 1e-9)


class Pictures(unittest.TestCase):
    def test_load_and_render(self):
        y, x = np.mgrid[0:60, 0:90]
        a = np.stack([x / 90, y / 60, 0.5 + 0.4 * np.sin(x / 5.0)], -1)
        buf = io.BytesIO()
        Image.fromarray((a * 255).astype(np.uint8)).save(buf, "PNG")
        rec, info = picture.load_image(buf.getvalue(), "pic.png")
        self.assertEqual((info["w"], info["h"], info["space"]), (90, 60, "srgb"))
        self.assertEqual(len(rec["inv"]), 90 * 60)
        x_, s = render.signal(rec, 0.0)
        mm, backend = render.run_tables(s, _neutral_tables(), "lin", ())
        self.assertEqual(mm.shape, rec["lin"].shape)
        png = render.png_bytes(mm, rec["inv"], rec["shape"])
        self.assertEqual(Image.open(io.BytesIO(png)).size, (90, 60))
        with self.assertRaises(ValueError):
            picture.load_image(buf.getvalue(), "pic.png", "no-such-space")

    def test_distinct(self):
        a = np.array([[1, 2, 3], [0, 0, 0], [1, 2, 3]], float)
        u, inv, first = picture.distinct(a)
        self.assertEqual(len(u), 2)
        self.assertTrue(np.array_equal(u[inv], a))

    def test_rows_is_per_row(self):
        a = np.random.default_rng(0).uniform(0, 1, (render.CHUNK * 2 + 17, 3))
        self.assertTrue(np.array_equal(render.rows(lambda v: v * 2 + 1, a), a * 2 + 1))


if __name__ == "__main__":
    unittest.main()
