"""tools/cardini.py: the card bundle's OMKIT.INI out of core's own sources (host only, standard library).

    python3 tests/test_cardini.py
"""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import cardini  # noqa: E402


class CardIni(unittest.TestCase):
    def test_limits_are_those_core_is_built_with(self):
        defined = {}
        for p in [*(ROOT / "src/core").glob("*.c"), *(ROOT / "src/core/include").glob("*.h")]:
            for name, value in re.findall(r"^#define\s+(CFG_MAX|CFG_ENTRIES)\s+(\d+)", p.read_text("utf-8"), re.M):
                self.assertNotIn(name, defined)         # defined once
                defined[name] = int(value)
        self.assertEqual(cardini.limits(), (defined["CFG_MAX"], defined["CFG_ENTRIES"]))

    def test_bundle_of_the_makefile(self):
        mods = re.search(r"^RELEASE_MODULES := (.*)$", (ROOT / "Makefile").read_text("utf-8"), re.M).group(1).split()
        text = cardini.make(mods).decode("ascii")
        entries, bad = cardini.parse(text)
        self.assertEqual(bad, [])
        self.assertIn(("modules", "enabled", "on"), entries)
        for name in cardini.module_names(mods):
            self.assertIn(("modules", name, "on"), entries)


if __name__ == "__main__":
    unittest.main()
