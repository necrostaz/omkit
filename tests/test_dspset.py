"""Tests of tools/dspset.py and of the bundled raw phase programs and lens tables. Run by `make -C OMKit test`, or from
OMKit/:

    python3 -m unittest discover -s tests

Standard library only.
"""
import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

OMKIT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(OMKIT / "tools"))
import dspset  # noqa: E402


def names_in(path: Path, pattern: str) -> set[str]:
    return set(re.findall(pattern, path.read_text(encoding="ascii")))


class BundledSetsTest(unittest.TestCase):
    def test_sets_check(self):
        self.assertEqual(len(dspset.check("dsp")), 14)
        self.assertEqual(len(dspset.check("lens")), 6)

    def test_programs_are_the_ones_core_loads(self):
        # omk_fxset.h names each program of the raw phase in a #define <X>_FILE "<X>.DSP"
        want = names_in(OMKIT / "src" / "core" / "include" / "omk_fxset.h", r'#define FX\w*_FILE "(\w+\.DSP)"')
        self.assertEqual({e["file"] for e in dspset.check("dsp")}, want)

    def test_tables_are_the_ones_core_loads(self):
        # lens.c lists the lens types with their table files
        want = names_in(OMKIT / "src" / "core" / "lens.c", r'"(\w+\.LNS)"')
        self.assertEqual({e["file"] for e in dspset.check("lens")}, want)


class CheckTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)

    def copy_set(self, kind: str) -> Path:
        d = self.tmp / kind
        shutil.copytree(dspset.SETS[kind]["dir"], d)
        return d

    def test_changed_byte_fails(self):
        for kind, name in (("dsp", "FXA.DSP"), ("lens", "SOFT.LNS")):
            d = self.copy_set(kind)
            p = d / name
            b = bytearray(p.read_bytes())
            b[-48] ^= 1
            p.write_bytes(bytes(b))
            with self.assertRaises(SystemExit):
                dspset.check(kind, d)

    def test_file_not_in_manifest_fails(self):
        d = self.copy_set("dsp")
        shutil.copyfile(d / "FXA.DSP", d / "EXTRA.DSP")
        with self.assertRaises(SystemExit):
            dspset.check("dsp", d)

    def test_parse_refuses_a_bad_crc(self):
        data = bytearray((dspset.SETS["dsp"]["dir"] / "FXC.DSP").read_bytes())
        data[0x24] ^= 0xFF
        with self.assertRaisesRegex(ValueError, "CRC"):
            dspset.parse_dsp(bytes(data))
        data = bytearray((dspset.SETS["lens"]["dir"] / "PINHOLE.LNS").read_bytes())
        data[28] ^= 0xFF
        with self.assertRaisesRegex(ValueError, "CRC"):
            dspset.parse_lens(bytes(data))

    def test_copy_writes_the_listed_files_and_keeps_others(self):
        dest = self.tmp / "card" / "DSP"
        dest.mkdir(parents=True)
        (dest / "MINE.DSP").write_bytes(b"x")
        entries = dspset.copy("dsp", dest)
        self.assertEqual({p.name for p in dest.iterdir()}, {e["file"] for e in entries} | {"MINE.DSP"})


if __name__ == "__main__":
    unittest.main()
