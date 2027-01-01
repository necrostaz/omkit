"""Tests of the module builder tools/mkmod.py. Run by `make -C OMKit test`, or from OMKit/:

    python3 -m unittest discover -s tests

OMKIT_TEST_MODULES names a folder with HELLO.OMM and hello.elf built by src/modules/Makefile (the make target builds
them when the MN10300 toolchain is there); without it the tests of a real module are skipped. Standard library only.
"""
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path

OMKIT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(OMKIT / "tools"))
import mkmod  # noqa: E402

MODULES = Path(os.environ["OMKIT_TEST_MODULES"]) if os.environ.get("OMKIT_TEST_MODULES") else None
HELLO_RES = OMKIT / "src" / "modules" / "hello" / "res"


def built(name: str) -> Path:
    return MODULES / name if MODULES else Path("/nonexistent") / name


class HelloExtensionTest(unittest.TestCase):
    def setUp(self):
        if not built("hellox.elf").is_file():
            self.skipTest("no hellox.elf (OMKIT_TEST_MODULES; needs the MN10300 toolchain)")

    def test_output(self):
        """HELLOX.OMX: magic, platform tag, the platform's extension API level (omk_om5m2.h), the firmware call in the
        second list, the CRC over the tag."""
        elf = built("hellox.elf").read_bytes()
        self.assertEqual(mkmod.ext_level("om5m2 fw1100"), 1)
        with self.assertRaises(mkmod.ModError):
            mkmod.ext_level("nosuch fw1")
        res = Path(__file__).resolve().parents[1] / "src/platform/om5m2/fw1100/ext/hellox/res"   # its claims
        data = mkmod.build(elf, "HELLOX", (1, 0), res, mkmod.api_version(), ext="om5m2 fw1100",
                           ext_api=mkmod.ext_level("om5m2 fw1100") | mkmod.EXT_THIRD_PARTY)
        # the platform's internal symbols: HELLOX links none of them; one that did is refused, by name or by pattern
        internal = mkmod.internal_names("om5m2 fw1100", None)
        self.assertIn("f_setting_write", internal)
        self.assertIn("c3d_back", internal)                  # fw.ld's own trampoline returns, by the pattern
        self.assertNotIn("*_back", internal)
        self.assertNotIn("scp_pm_back", internal)            # not fw.ld's: an extension's own is its business
        mkmod.build(elf, "HELLOX", (1, 0), res, mkmod.api_version(), ext="om5m2 fw1100", ext_api=1, internal=internal)
        with self.assertRaisesRegex(mkmod.ModError, "uses f_sleep, a firmware function or address core keeps"):
            mkmod.build(elf, "HELLOX", (1, 0), res, mkmod.api_version(), ext="om5m2 fw1100", ext_api=1,
                        internal={"f_sl*"})
        h = mkmod.parse(data)
        self.assertEqual((h["magic"], h["ext"], h["platform"], h["name"]), (mkmod.EXT_MAGIC, True, "om5m2 fw1100", "HELLOX"))
        self.assertTrue(h["crc_ok"])
        self.assertEqual((h["pcrels"], h["ext_api"]), (1, 1 | mkmod.EXT_THIRD_PARTY))
        body = 64 + mkmod.EXT_TAG
        (field,) = struct.unpack_from("<I", data, body + h["image"] + 4 * h["relocs"])
        # the call's field, linked at 0: the firmware's sleep (fw.ld f_sleep, + 1 for the opcode) less its offset
        (value,) = struct.unpack_from("<I", data, body + field)
        self.assertEqual((value + field) & 0xFFFFFFFF, 0x60051A2B + 1)
        self.assertGreater(len(data), body + h["image"] + 4 * (h["relocs"] + h["pcrels"]))   # + its claims resource

    def test_refusals(self):
        """No ext_init in a module's ELF; a platform tag too long."""
        if not built("hello.elf").is_file():
            self.skipTest("no hello.elf")
        with self.assertRaisesRegex(mkmod.ModError, "no ext_init"):
            mkmod.build(built("hello.elf").read_bytes(), "HELLO", (1, 0), None, 23, ext="om5m2 fw1100")
        with self.assertRaisesRegex(mkmod.ModError, "platform tag"):
            mkmod.build(built("hellox.elf").read_bytes(), "HELLOX", (1, 0), None, 23, ext="x" * 16)


class HelloModuleTest(unittest.TestCase):
    def setUp(self):
        if not built("HELLO.OMM").is_file() or not built("hello.elf").is_file():
            self.skipTest("no HELLO.OMM and hello.elf (OMKIT_TEST_MODULES; needs the MN10300 toolchain)")

    def test_output(self):
        """HELLO.OMM: header, CRC, relocations point into the image, the entry is in the image, the sizes add up."""
        data = built("HELLO.OMM").read_bytes()
        h = mkmod.parse(data)
        self.assertEqual((h["magic"], h["format"], h["name"], h["version"]), (mkmod.MAGIC, 1, "HELLO", 1 << 16))
        self.assertTrue(h["crc_ok"])
        self.assertEqual(h["api"], mkmod.api_version())
        self.assertLess(h["entry"], h["image"])
        offs = struct.unpack_from(f"<{h['relocs']}I", data, 64 + h["image"])
        self.assertEqual(list(offs), sorted(set(offs)))
        for o in offs:
            value = struct.unpack_from("<I", data, 64 + o)[0]
            self.assertLess(value, h["image"] + h["bss"], hex(o))
        self.assertEqual(len(data), 64 + h["image"] + 4 * h["relocs"] + 16 * h["res_count"] + h["res_bytes"] + h["res_disk"])
        self.assertEqual(h["res_disk"], 5000)

    def test_res_over(self):
        """--res-over: a resource of the same type and id replaces the module's own, a new one is added; both are listed."""
        elf = built("hello.elf").read_bytes()
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "1_1.txt").write_bytes(b"replaced")
            (Path(d) / "2_5.bin").write_bytes(b"added")
            notes: list = []
            data = mkmod.build(elf, "HELLO", (1, 0), HELLO_RES, mkmod.api_version(), Path(d), None, notes)
            own = mkmod.build(elf, "HELLO", (1, 0), HELLO_RES, mkmod.api_version())
        self.assertIn(b"replaced", data)
        self.assertIn(b"added", data)
        self.assertNotIn(b"Text resource of HELLO", data)
        self.assertIn(b"Text resource of HELLO", own)
        self.assertEqual(len(notes), 2, notes)
        self.assertTrue(any("1/1" in n and "replaces" in n for n in notes), notes)


class NameTest(unittest.TestCase):
    def test_core_names(self):
        """A module's name: 1-8 of A-Z 0-9 _, and none of the names core keeps (refused before the ELF is read)."""
        for bad in ("CORE", "EXT", "GRAIN", "DSP", "OMKIT", "DEBUG", "lower", "TOOLONGNAME", ""):
            with self.assertRaises(mkmod.ModError, msg=bad):
                mkmod.build(b"", bad, (1, 0), None, 21)
        with self.assertRaises(mkmod.ModError) as e:
            mkmod.build(b"", "LENS", (1, 0), None, 21)
        self.assertIn("core's", str(e.exception))
        self.assertEqual(len(mkmod.CORE_NAMES), 13)
        with self.assertRaises(mkmod.ModError) as e:     # the platform's name: its driver's services (API 23)
            mkmod.build(b"", "OM5M2", (1, 0), None, 21)
        self.assertIn("platform driver's", str(e.exception))


class StringsTest(unittest.TestCase):
    def test_strings_table(self):
        """Strings: printable ASCII only, unique names, identical texts stored once, ids in line order."""
        blob, names = mkmod.compile_strings("# c\n; c\nA = Hi\nB = There\nC = Hi\nD =\n")
        self.assertEqual(names, ["A", "B", "C", "D"])
        count, zero, *offs = struct.unpack_from("<HH4H", blob)
        self.assertEqual((count, zero), (4, 0))
        self.assertEqual(offs[0], offs[2])
        self.assertEqual(blob[offs[1]:offs[1] + 6], b"There\0")
        self.assertEqual(blob[offs[3]], 0)
        self.assertEqual(len(blob), 12 + 3 + 6 + 1)
        self.assertEqual(blob[-1], 0)
        for bad in ("A = caf\xe9","A = tab\there", "a = lower name", "A = 1\nA = 2", "just text"):
            with self.assertRaises(mkmod.ModError, msg=bad):
                mkmod.compile_strings(bad)
        empty, none = mkmod.compile_strings("")
        self.assertEqual((empty, none), (b"\0\0\0\0\0", []))
        self.assertIn("#define STR_B 1", mkmod.strings_header(names))
        self.assertIn("#define STR_COUNT 4", mkmod.strings_header(names))

    def test_settings(self):
        """res/settings.txt: omk_mod.h omm_setting; what core or the page could not take is refused here"""
        blob = mkmod.compile_settings("# c\ngreet = Greet in log, on\n; c\nx_1=Fourteen chars,off\n")
        self.assertEqual(blob, struct.pack("<HH", 1, 2) +
                         b"\1\1\0\0" + b"greet".ljust(16, b"\0") + b"Greet in log".ljust(20, b"\0") +
                         b"\1\0\0\0" + b"x_1".ljust(16, b"\0") + b"Fourteen chars".ljust(20, b"\0"))
        many = "".join(f"k{i} = L, on\n" for i in range(8))
        self.assertEqual(len(mkmod.parse_settings(many)), 8)
        for bad in ("", "# none", many + "k8 = L, on", "a = L", "a = L, maybe", "a = , on", "a b = L, on", "= L, on",
                    "a = Fifteen  chars!, on", "a = caf\xe9, on", "a = L, on\nA = M, on", "memory = L, on",
                    "EVENT_s1_api = L, on", "abcdefghijklmnop = L, on", "a = L, M, on", "\u0430 = L, on"):
            with self.assertRaises(mkmod.ModError, msg=bad):
                mkmod.compile_settings(bad)

    def test_settings_limits_are_cores(self):
        head = (OMKIT / "src/core/include/omk_mod.h").read_text("utf-8")
        for name, value in (("OMM_SETS", mkmod.MAX_SETTINGS), ("OMM_SET_LABEL", mkmod.MAX_LABEL), ("OMK_RES_SETTINGS", "0x8002")):
            self.assertRegex(head, rf"#define {name} {value}\b")
        self.assertEqual(mkmod.RES_SETTINGS, 0x8002)


if __name__ == "__main__":
    unittest.main()
