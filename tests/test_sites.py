"""Core's site list (src/platform/om5m2/fw1100/sites.c, drv_core_site) against the driver's sources and fw.ld: the listed
jump sites are exactly the code sites the driver jumps from - through drv_code_jump or a helper of it, or from a table of
hooks - and each is as long as the bytes its trampoline stands in for, so the broker holds all of them before the first
extension loads. A call or a table this test cannot read is a failure, not a site left out. Standard library only. Run by
`make test`, or from OMKit/:

    python3 -m unittest discover -s tests
"""
import re
import unittest
from pathlib import Path

DRV = Path(__file__).resolve().parents[1] / "src" / "platform" / "om5m2" / "fw1100"

HELPERS = ("drv_code_jump", "drv_hook_jump", "nd_jump")
JUMP_CALL = re.compile(r"\b(" + "|".join(HELPERS) + r")\(\s*([^,()]*(?:\([^()]*\))?[^,()]*),")
PROTOTYPE = re.compile(r"^(?:static )?(?:int|void) (?:" + "|".join(HELPERS) + r")\([^;{]*\)\s*[;{]?", re.M)
DEFINE = re.compile(r"^#define\s+([A-Z0-9_]+)\s+\(?(0x[0-9a-fA-F]+)u?\)?", re.M)
HOOK_TABLE = re.compile(r"\}\s*([a-z_]*hooks)\[[A-Z_]*\]\s*=\s*\{(.*?)\};", re.S)
TABLE_FIELD = re.compile(r"^([a-z_]*hooks)\[\w+\]\.\w+$")   # a site taken from such a table
LISTED = re.compile(r"\bJ\((0x[0-9a-fA-F]+),\s*(\d+)\)")
SYMBOL = re.compile(r"^(\w+)\s*=\s*(0x[0-9a-fA-F]+)\s*;", re.M)
JUMP_LEN = 5

# Sites whose trampoline never goes back past the displaced instructions, so fw.ld has no *_back for them: the length from
# the firmware's listing
NO_LABEL = {
    0x6023C858: 10,     # the ND step selector: cmp 3,d0; beq; cmp 4,d0; beq; bra - the whole choice
    0x6034F966: 11,     # LVR: mov (0xa26eca5c),a0; movbu (a0),d0; retf [],0 - the whole leaf
    0x6160A7B7: 6,      # imp_name: mov a2,d0; exthu d0; ret [d2,d3,a2,a3],24 - the function's end
}


def no_comments(text):
    return re.sub(r"/\*.*?\*/", " ", text, flags=re.S)


def jump_sites():
    """({address: where} of every jump the driver's sources make, [what could not be read])"""
    found, unread = {}, []
    for path in sorted(DRV.glob("*.c")):
        if path.name == "sites.c":
            continue
        text = path.read_text()
        defs = {name: int(value, 16) for name, value in DEFINE.findall(text)}
        code = PROTOTYPE.sub(" ", no_comments(text))
        tables = {name: body for name, body in HOOK_TABLE.findall(code)}
        for helper, arg in JUMP_CALL.findall(code):
            arg = arg.strip()
            if re.fullmatch(r"0x[0-9a-fA-F]+u?", arg):
                found[int(arg.rstrip("u"), 16)] = path.name
            elif arg in defs:
                found[defs[arg]] = f"{path.name} {arg}"
            elif not (arg == "site" or (TABLE_FIELD.match(arg) and tables)):     # a helper's own parameter, a table's field
                unread.append(f"{path.name}: {helper}({arg}, ...)")
        for name, body in tables.items():
            rows = re.findall(r"\{[^{}]*\{", body)
            for row in rows:
                m = re.search(r"\b(0x6[0-9a-fA-F]{7})\b", row)
                if m:
                    found[int(m.group(1), 16)] = f"{path.name} {name}[]"
                else:
                    unread.append(f"{path.name} {name}[]: {row.strip()}")
            if not rows:
                unread.append(f"{path.name} {name}[]: no rows")
    return found, unread


class CoreSitesTest(unittest.TestCase):
    def setUp(self):
        rows = LISTED.findall((DRV / "sites.c").read_text())
        self.listed = {int(a, 16): int(n) for a, n in rows}
        self.assertEqual(len(rows), len(self.listed), "a site listed twice")

    def test_sites_are_the_drivers(self):
        """The list and the sources have the same jump sites: none missing, none left over."""
        found, unread = jump_sites()
        self.assertEqual(unread, [])
        self.assertGreater(len(found), 40)
        self.assertEqual(sorted(f"{a:#x} ({w})" for a, w in found.items() if a not in self.listed), [], "not in sites.c")
        self.assertEqual(sorted(hex(a) for a in self.listed if a not in found), [], "in sites.c, no jump in the sources")

    def test_lengths(self):
        """Each length is the way back less the site (fw.ld's first *_back after it), or the listing's (NO_LABEL)."""
        backs = {int(a, 16): n for n, a in SYMBOL.findall((DRV / "fw.ld").read_text()) if n.endswith("_back")}
        sites = sorted(self.listed)
        wrong = []
        for i, site in enumerate(sites):
            after = sites[i + 1] if i + 1 < len(sites) else site + 64
            back = min((a for a in backs if site < a <= min(after, site + 16)), default=None)
            if site in NO_LABEL:
                self.assertIsNone(back, f"{site:#x} has {backs.get(back)}: drop it from NO_LABEL")
                want = NO_LABEL[site]
            else:
                self.assertIsNotNone(back, f"{site:#x}: no *_back in fw.ld and not in NO_LABEL")
                want = back - site
            if self.listed[site] != want or want < JUMP_LEN:
                wrong.append(f"{site:#x}: {self.listed[site]}, {want} displaced")
            if site + self.listed[site] > after:
                wrong.append(f"{site:#x}: runs into {after:#x}")
        self.assertEqual(wrong, [])


if __name__ == "__main__":
    unittest.main()
