"""The emulator tests' check of core's data-cache write-backs (tests/emu/emu.py wbinv_report, cases.py page_words): the
emulator only answers them, so a wrong call must fail here. No emulator is needed."""
import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "emu"))
import cases
import emu

WORDS = cases.page_words()


def session(calls):
    return "12:00:00.000 dcache_wbinv " + json.dumps(calls) + "\n12:00:00.001 patch_audit {}\n"


def good():
    n = {}
    for w in WORDS:
        n[w & ~15] = n.get(w & ~15, 0) + 2
    return [{"addr": f"{a:#010x}", "len": 16, "ret": "0x63481fc8", "from": "0x63440000", "n": k} for a, k in n.items()]


class CacheCalls(unittest.TestCase):
    def wrong(self, calls):
        return emu.wbinv_report(session(calls), WORDS)["wrong"]

    def test_words(self):
        self.assertEqual((len(WORDS), len(set(WORDS))), (38, 38))
        self.assertTrue(all(w % 4 == 0 and not emu.GUARD[0] <= w < emu.GUARD[1] for w in WORDS))

    def test_kept(self):
        """The four words with only the high byte of a count keep their value: core must not write them"""
        kept = {0x60E1A274, 0x60E1A30C, 0x60E1D5E4, 0x60E1E654}
        self.assertFalse(kept & set(WORDS))
        for w in kept:
            calls = good()
            line = next((c for c in calls if int(c["addr"], 16) == w & ~15), None)
            if line:
                line["n"] += 2
            else:
                calls.append(dict(calls[0], addr=f"{w & ~15:#010x}", n=2))
            self.assertTrue(self.wrong(calls), hex(w))

    def test_good(self):
        self.assertEqual(self.wrong(good()), [])
        twice = [dict(c, n=2 * c["n"]) for c in good()]     # the claim written again after the firmware unpacked it anew
        self.assertEqual(self.wrong(twice), [])

    def test_later(self):
        """The counts of the two lists, written once more as each opens"""
        later = cases.page_counts()
        self.assertEqual(len(set(later) - set(WORDS)), 2)
        calls = good()
        for w in later:
            next(c for c in calls if int(c["addr"], 16) == w & ~15)["n"] += 2
        self.assertEqual(emu.wbinv_report(session(calls), WORDS, later)["wrong"], [])
        self.assertTrue(self.wrong(calls))
        self.assertTrue(emu.wbinv_report(session(good()), WORDS, later)["wrong"])

    def test_spoiled(self):
        for what in ({"addr": "0x60e1a200"}, {"addr": "0x60e1a234"}, {"len": 32}, {"len": 0}, {"from": "0x60012344"}, {"n": 1}):
            calls = good()
            calls[0] = dict(calls[0], **what)
            self.assertTrue(self.wrong(calls), what)
        self.assertTrue(self.wrong(good()[1:]))
        self.assertTrue(self.wrong(good() + [dict(good()[0], addr="0x61200000", n=2)]))
        self.assertTrue(self.wrong(good() + [dict(good()[0], addr="0x60001000", n=2)]))
        self.assertTrue(self.wrong([]))
        self.assertTrue(emu.wbinv_report("no such line\n", WORDS)["wrong"])


if __name__ == "__main__":
    unittest.main()
