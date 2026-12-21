"""Core's site list (src/platform/om5m2/fw1100/sites.c, drv_core_site) against the driver's sources: every code site the
driver jumps from - through drv_code_jump or a helper of it, or from a table of hooks - is listed there, so the broker
holds it before the first extension loads. Standard library only. Run by `make test`, or from OMKit/:

    python3 -m unittest discover -s tests
"""
import re
import unittest
from pathlib import Path

DRV = Path(__file__).resolve().parents[1] / "src" / "platform" / "om5m2" / "fw1100"

JUMP_CALL = re.compile(r"\b(?:drv_code_jump|nd_jump)\(\s*([A-Za-z_][A-Za-z0-9_]*|0x[0-9a-fA-F]+)")
DEFINE = re.compile(r"^#define\s+([A-Z0-9_]+)\s+\(?(0x[0-9a-fA-F]+)u?\)?", re.M)
HOOK_TABLE = re.compile(r"\}\s*(hooks|power_hooks|row_hooks)\[[A-Z_]*\]\s*=\s*\{(.*?)\};", re.S)
LISTED = re.compile(r"\bJ\((0x[0-9a-fA-F]+)\)")


def jump_sites():
    """{address: where} of every jump the driver's sources make"""
    found = {}
    for path in sorted(DRV.glob("*.c")):
        if path.name == "sites.c":
            continue
        text = path.read_text()
        defs = {name: int(value, 16) for name, value in DEFINE.findall(text)}
        for arg in JUMP_CALL.findall(text):
            if arg.startswith("0x"):
                found[int(arg, 16)] = path.name
            elif arg in defs:
                found[defs[arg]] = f"{path.name} {arg}"
        for name, body in HOOK_TABLE.findall(text):
            for line in body.splitlines():
                m = re.search(r"^\s*\{[^{]*?\b(0x6[0-9a-fA-F]{7})\b", line)
                if m:
                    found[int(m.group(1), 16)] = f"{path.name} {name}[]"
    return found


class CoreSitesTest(unittest.TestCase):
    def test_every_jump_listed(self):
        listed = {int(a, 16) for a in LISTED.findall((DRV / "sites.c").read_text())}
        found = jump_sites()
        self.assertGreater(len(found), 40)
        missing = {f"{a:#x} ({w})" for a, w in found.items() if a not in listed}
        self.assertFalse(missing, f"jump sites not in sites.c: {sorted(missing)}")


if __name__ == "__main__":
    unittest.main()
