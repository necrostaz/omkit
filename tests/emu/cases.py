"""The emulator tests' cases (tests/emu/emu.py runs them; docs/emulator.md): what each puts on the card, what it does in
the session and what it expects of core's log, of memory and of the camera's menus.

The addresses below are of the camera's firmware 1.1 as om-emu runs it (the same as on the camera) and of core's
build for the emulator (its map, Ctx.symbol). Picture numbers are the UI's picture table's; item numbers (2148 the item
under the cursor, 111 the picture mode, 5029, 5374, 5375 ... the editors' items) are the UI's cells (GET:<id>).
"""
import json
import re
import struct
import zlib
from pathlib import Path

from card import Card

CRLF = bytes([13, 10])
TREE = Path(__file__).resolve().parents[2]  # the OMKit tree (its resources: presets, grain tiles)


def ini(*lines: str) -> bytes:
    """OMKIT.INI of these lines, CR LF as written on a computer"""
    return CRLF.join(x.encode() for x in lines) + CRLF


MOD_INI = ini("[core]", "log_level = debug", "[modules]", "HELLO = on", "[HELLO]", "greeting = privet")
K2_CHAIN = 0x61E497D8                       # *(+0xd8) -> *(+0x70) -> +172: the application state K2
GUI_STATE = 0xA234F838                      # 0x0108 - the shooting screen


# The lines of the debug level that the cases expect: a release build's log has none of them, so there they are not
# asked for; and whole expectations of a debug build alone (the list of presets by file)
DEBUG_LINES = [b" pictures set, ", b"look: entry ", b"look: edit group ", b"look: dial ", b"profiles: shot ", b"look: shot ",
               b"event pictmode_check: 3 calls", b"power: 5 of 5 hooks installed", b"boot: ",
               b"group 4 index ", b" pictures set", b"grain: allocator mode ", b"group 0 ", b" fast, on",
               b"look: 3 entries, entry", b"mode 1; calls on other CPUs", b"CREATPRF: monochrome filter ",
               b", in force 1"]
DEBUG_EXACT = {b"FILMLOOK: preset 1: "}
# What a release build's log must not have: a line of the debug level, the debug service, the probe line, the task dump,
# the test scenario
RELEASE_ABSENT = [b" D ", b" debug: ", b"power probe", b"I taskdump ", b"W taskdump ", b" shoot: ", b"power: rescue"]


def debug_line(e: bytes) -> bool:
    return e in DEBUG_EXACT or any(d in e for d in DEBUG_LINES)


def names(kind: str) -> list[str]:
    """The cases of a kind, in order (a case's "kinds" limits it)"""
    return [n for n, c in CASES.items() if kind in c.get("kinds", ("debug", "release"))]


def module(ctx, name: str, what: str = "good") -> bytes:
    """A module of the build of the run's kind (build/emu/<kind>/modules); "crc": one byte of it changed"""
    b = bytearray((ctx.modules / f"{name}.OMM").read_bytes())
    if what == "crc":
        b[100] ^= 1
    return bytes(b)


def corrupt(ctx, what: str) -> bytes:
    """CORE.BIN of the build, good or damaged as the loader's refusal cases want it"""
    good = bytearray(ctx.core.read_bytes())
    if what == "magic":
        good[0] ^= 1
    elif what == "sum":
        good[-1] ^= 1
    elif what == "abi":
        good[12] = 2
    elif what == "short":
        return bytes(good[:-8])
    elif what == "unaligned":
        return bytes(good[:16]) + bytes(good[16:-1])
    elif what == "empty":
        return b""
    elif what == "header":
        return bytes(good[:16])
    elif what == "long":
        return bytes(good) + bytes(16)
    return bytes(good)


def source(ctx, path: str) -> bytes:
    """A file for the card: "bundle:<path>" - of the card's data as a release ships it (build/emu/bundle/OMKIT), else a
    path in the tree"""
    if path.startswith("bundle:"):
        return (ctx.bundle / path[7:]).read_bytes()
    return (ctx.root / path).read_bytes()


def fill_card(ctx, case: dict, card: Card) -> None:
    card.rm("", "MKITCOR.BIN")
    if case.get("ini_file"):                # a card's own OMKIT.INI
        card.put("OMKIT", "OMKIT.INI", source(ctx, case["ini_file"]))
    elif case.get("ini"):
        card.put("OMKIT", "OMKIT.INI", case["ini"])
    for folder in case.get("dirs", []):
        card.dir_cluster(folder, True)
    for where in case.get("card_rm", []):   # files a card of an earlier case has, gone before this one
        folder, _, fname = where.rpartition("/")
        assert card.rm(folder, fname), where
    for where, src in case.get("card_files", {}).items():
        folder, _, fname = where.rpartition("/")
        card.put(folder, fname, source(ctx, src))
    for where, (src, what) in case.get("isp_edits", {}).items():
        folder, _, fname = where.rpartition("/")
        card.put(folder, fname, isp_edit(source(ctx, src), what))
    for where, data in case.get("card_bytes", {}).items():
        folder, _, fname = where.rpartition("/")
        card.put(folder, fname, data)
    for ext_name in case.get("extensions", []):     # the build's (build/emu/<kind>/ext)
        card.put("OMKIT/EXT", ext_name + ".OMX", (ctx.out / "ext" / f"{ext_name}.OMX").read_bytes())
    for mod_name, what in case.get("modules", {}).items():
        card.put("OMKIT/MODULES", mod_name + ".OMM", module(ctx, "HELLO" if mod_name == "BAD" else mod_name, what))
    if case["file"] is not None:
        card.put("OMKIT", "CORE.BIN", corrupt(ctx, case["file"]))
        card.put("OMKIT", "RUNS.BIN", struct.pack("<I", 41))     # the log will show 0x2a: core reads the counter from the card
    else:
        card.dir_cluster("OMKIT", True)


def page_ini(load: str, hello: str) -> bytes:
    """OMKIT.INI of the cases of MODPAGE: the page always there, these two switches"""
    return ini("[core]", "log_level = debug", "[modules]", f"enabled = {load}", f"HELLO = {hello}", "[extensions]", "MODPAGE = always")


def page_words() -> list[int]:
    """The firmware words MODPAGE changes (its claim, modpage.c plan()): the readers' code words, and the words of the
    Gear tab, the record and the text descriptors and the shared list. A code word that only takes the high byte of a
    16-bit count (a reader's last byte in its word) keeps its value: claimed, but core has nothing to write there"""
    d = TREE / "src/platform/om5m2/fw1100/ext/modpage"
    fw, c = ((d / n).read_text(encoding="utf-8") for n in ("modpage_fw.h", "modpage.c"))
    num = lambda text, name: int(re.search(rf"#define {name} (0x[0-9a-f]+|\d+)u?\b", text)[1], 0)
    code = [int(a, 16) for a in re.findall(r"\{(0x[0-9a-f]{8}), 0x[0-9a-f]{8}\}", fw.split("#define CODE_WORDS")[1])]
    counts = [int(a, 16) for a in re.findall(r"\{(0x[0-9a-f]{8}), 2, \w+, \w+ \+ \w+\}", c.split("readers[] = {")[1].split("};")[0])]
    high = {a + 1 for a in counts if a & 3 == 3}
    code = [a for a in code if a not in high]
    tab, rec, trans = (num(c, n) for n in ("GEAR_TAB", "REC_DESC", "TRANS_DESC"))
    entry, mods, sets = (num(c, "SUB_LISTS") + 12 * num(fw, n) + 4 for n in ("LIST_ENTRY", "MODS_ENTRY", "SETS_ENTRY"))
    # mods + 4 and sets + 4, the counts of the two lists of the settings, keep their value until a list opens (page_counts)
    return code + [tab, tab + 4, tab + 8, rec, rec + 4, trans + 4, trans + 8, entry, entry + 4, mods, sets]


def page_counts() -> list[int]:
    """The words MODPAGE writes when the lists of the settings open: with one module and one setting, each once"""
    d = TREE / "src/platform/om5m2/fw1100/ext/modpage"
    fw, c = ((d / n).read_text(encoding="utf-8") for n in ("modpage_fw.h", "modpage.c"))
    num = lambda text, name: int(re.search(rf"#define {name} (0x[0-9a-f]+|\d+)u?\b", text)[1], 0)
    return [num(c, "SUB_LISTS") + 12 * num(fw, n) + 8 for n in ("MODS_ENTRY", "SETS_ENTRY")]


# From our page to the Gear tab's first one, its first row's list and out of it, and back to ours: 12 keys
AROUND = [("left", 1000)] * 5 + [("ok", 1500), ("menu", 1500)] + [("right", 1000)] * 5


def sets_ini(greet: str) -> bytes:
    return page_ini("on ", "on ") + ini("[HELLO]", f"greet = {greet}")


# Two more names in [modules], off and with no file: three rows in the list (the stock list has two, a count core would not
# have to write), and no line for HELLO's setting
LINE_INI = ini("[core]", "log_level = debug", "[modules]", "enabled = on ", "HELLO = on ", "AAA = off", "BBB = off",
               "[extensions]", "MODPAGE = always")


# The image engine's safe program (emu.py SAFE): where a case puts it before core starts - a debug build built with
# OMK_EMU takes it from 0xa375f900 (its mailbox), a release build's flash read answers 0xa377fa00 (emu.py emu_flash_read)
SAFE_DEBUG = (0xA375F900, "safe")
SAFE_RELEASE = (0xA377FA00, "safe")
# The emulator's end of a session after a call to CPU 1 (the firmware's post to its ring, 0x60056454): the emulated
# banks 1..3 have no CPU, so the emulator stops at the end of the step that rang one - by design, not a failure
DOORBELL1 = r"unserviced inter-CPU doorbell: pending \W+0x0\W+0x8\W+0x0\W+0x0\W.*\[\[1\W+0x8\W+0x60056454\W+\]\]$"
# The loader's words (src/stub/platform/om5m2/fw1100/gen.py): DONE its state word, BUF where it reads CORE.BIN to
LOADER_DONE, LOADER_BUF = 0x615EE7C0, 0xA345A000
# The loader's word of the firmware's sections (gen.py omk_sections): the loader waits until its bits say the sections
# are in place; the session sets them (0x3ff) unless the case tests the wait
SECTIONS = 0xA26E2698
# The image engine's programs of the effects in RAW as the bundle has them: a release build turns the effects (and with
# them the look's Bloom and Halation rows) off without them; a debug build for the emulator does not need them
FX_PROGRAMS = {f"OMKIT/DSP/{n}.DSP": f"bundle:DSP/{n}.DSP"
               for n in ("FXA", "FXB", "FXC", "FXD", "FXG", "FXGM", "FXH", "FXK", "FXL", "FXM", "FXO", "FXP", "FXU", "FXW")}

# core.draw's cases: what a snapshot of the picture mode screen must show (draw_check). kind: every one of the five display
# tables on this C3D kind for the strip; list: a drawing published; mode: the renderer's (EDP_MODE: 11 core.draw's); item:
# the item under the cursor (-111: not the strip); state: the GUI's
STOCK_STRIP = {"kind": 1, "list": 0, "mode": 0, "full": 0, "item": 111, "state": 0x418}
OURS_STRIP = {"kind": 1, "list": 1, "mode": 11, "full": 0, "item": 111, "state": 0x418}
OURS_FULL = {"kind": 7, "list": 1, "mode": 11, "full": 1, "item": 111, "state": 0x418}
LEFT = {"kind": 1, "list": 0, "full": 0, "state": 0x108}


def preset_crc(name: str) -> bytes:
    """The CRC FILMLOOK logs of a bundled preset: of the whole file"""
    path = Path(__file__).resolve().parents[2] / "resources/modules/filmlook/presets" / f"{name}.ISP"
    return b"%08x" % zlib.crc32(path.read_bytes())


def draw_ini(screen: str, *more: str) -> bytes:
    return ini("[core]", "log_level = debug", "[extensions]", "DRAWX = on", "[DRAWX]", f"screen = {screen}", *more)


# The DSP cases' release run: the service is a debug build's alone - no line, no symbol, no string of it
DSP_RELEASE = {"expect": [], "sequence": [], "absent": [b" dsp: "], "map_absent": r"dsp_bench|dsp_probe|drv_dsp_emu"}
# The test scenario's cases ([shoot]): three presets of FILMLOOK on the card
SHOOT_PRESETS = {f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                 for n in ("PORTRA400", "TRIX", "ULTRAMAX")}


def shoot_ini(trigger: str, steps: str = "look:1, look:Kodak Tri-X 400", delay: int = 3000) -> bytes:
    return ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "exif = on",
               "[shoot]", "run = boot", f"start_delay = {delay}", f"steps = {steps}", "shots = 1", "interval = 1000",
               "settle = 1500", f"trigger = {trigger}", "write = 5000")


SHOOT_EXPECT = [b"shoot: 2 steps, 1 pictures each", b"shoot: step 1: look entry 1 (0)", b"shoot: step 2: look entry 2 (0)",
                b"look: the user turned it on", b"FILMLOOK: look on, preset 1 of 3", b"FILMLOOK: preset 2 'Kodak Tri-X",
                b"shoot: half-press down (0)", b"shoot: full press down (0)", b"shoot: full press up (0)",
                b"shoot: half-press up (0)", b"shoot: done: 0 of 2 pictures made"]


def isp_edit(data: bytes, cani: str) -> bytes:
    """A preset (.isp, format 1: tools/presetset.py) with its cassette picture taken out ("none") or with the picture's
    first record's operation 9, which core refuses ("bad"); the section and header CRCs made again"""
    count, diroff = struct.unpack_from("<H", data, 16)[0], struct.unpack_from("<I", data, 24)[0]
    secs = []
    for k in range(count):
        tag, off, n, _ = struct.unpack_from("<4sIII", data, diroff + 16 * k)
        body = data[off:off + n]
        if tag == b"CANI" and cani == "none":
            continue
        if tag == b"CANI" and cani == "bad":
            body = body[:64] + bytes([9]) + body[65:]
        secs.append((tag, body))
    at, dir_, out = diroff + 16 * len(secs), b"", b""
    for tag, body in secs:
        out += bytes(-(at + len(out)) % 16)
        dir_ += struct.pack("<4sIII", tag, at + len(out), len(body), zlib.crc32(body))
        out += body
    head = bytearray(data[:diroff])
    struct.pack_into("<HHII", head, 16, len(secs), 0, diroff + len(dir_) + len(out), diroff)
    struct.pack_into("<I", head, 28, 0)
    struct.pack_into("<I", head, 28, zlib.crc32(bytes(head[:28]) + bytes(4) + bytes(head[32:]) + dir_))
    return bytes(head) + dir_ + out


# The ui script of the case uiscript (OMKIT\UI\UIT.TXT)
UIT_SCRIPT = (b'press ok 1500\n'
              b'press ok 1500\n'
              b'dial sub 1 900\n'
              b'dial sub 1 2500       ; Natural -> Vivid -> the slot (Ektar)\n'
              b'press down 1500\n'
              b'expect item 5029\n'
              b'expect entry 1\n'
              b'dial sub -1 3000\n'
              b'dial sub -1 3000      ; Portra 400, Tri-X\n'
              b'expect entry 3\n'
              b'press down 1500\n'
              b'expect item 5356\n'
              b'dial sub -1 2000      ; Ye 2\n'
              b'press up 1500\n'
              b'expect item 5029\n'
              b'press info 2500      ; added: the row 5354 above\n'
              b'peek 0x610c1868\n'
              b'find item 5354 up 2\n'
              b'log fav\n'
              b'press ok 2000\n')

# The ui script of the case uiplay (OMKIT\UI\UIP.TXT): to the playback and back, the screens read and checked (in the
# emulator the shooting screen is 0x0108 after the start and 0x0104 after the playback, the playback 0x0505)
UIP_SCRIPT = (b'log shoot\n'
              b'expect gui 0x0108\n'
              b'press play 3000\n'
              b'log play\n'
              b'expect gui 0x0505\n'
              b'press play 200\n'
              b'await gui 0x0104 10000\n'
              b'log back\n')

# The hints built from the camera's font (pictprof.c hint_font_build): its log line in the emulator (English, the
# font's record at 0xa3fdf540). The fallback's case makes the INFO key icon's entry (the icon table of record 0, slot
# 0x12) the one of icon 0xa039, 130 columns wide
HINTS_CAMERA = (b"look: hints in the camera's font (font at a3fdf540, line 48 px): Add 140, Del 128, Full 70, "
                b"Added 112 columns")
ICON_INFO_SLOT, ICON_WIDE = 0xA3091008 + 4 * 0x12, 0xA344D658

CASES = {
    "good": {"file": "good", "log": True},
    "nofile": {"file": None, "log": False},
    "magic": {"file": "magic", "log": False},
    "sum": {"file": "sum", "log": False},
    "abi": {"file": "abi", "log": False},
    "short": {"file": "short", "log": False},
    "unaligned": {"file": "unaligned", "log": False},
    "empty": {"file": "empty", "log": False},
    "header": {"file": "header", "log": False},
    "long": {"file": "long", "log": False},
    "okheld": {"file": "good", "log": False, "hold_ok": True},
    "nosections": {"file": "good", "log": False, "sections": False},
    "latebits": {"file": "good", "log": True, "sections": "late"},
    # modules
    "mod": {"file": "good", "log": True, "ini": MOD_INI, "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"],
            "expect": [b"module HELLO 1.0:", b"HELLO: privet, boot 1", b"HELLO: words one two three, last three, ops 42 80, season spring",
                       b"HELLO: resource 1/1: 24 bytes, 'Text resource of HELLO'", b"HELLO: file HELLO.TXT written",
                       b"HELLO: strings 4: 'Hello from OMKit', 'Have a nice shot', same stored once yes, empty '', missing ''",
                       b"HELLO: disk resource 2/1: 5000 bytes, in memory no, at 4000: 8 bytes 63 6a 94",
                       b"HELLO: disk resource tail: 3 bytes",
                       b"belongs to nobody", b"an 8.3 name of A-Z 0-9 _ (r or w) or a long name (r)", b"modules: 1 running, 0 failed"]},
    # MODPAGE: the page after the Gear tab's last (MENU, left; the cursor on its first row). HELLO off in the list, then
    # Load at startup off, each saved by itself: only the switches' words change in OMKIT.INI, in their length
    # (the rows are logged as the page loads, before any module runs; the frames show them as they are later)
    "modpage": {"file": "good", "log": True, "extensions": ["MODPAGE"], "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"],
                "ini": page_ini("on ", "on "), "ini_after": page_ini("0  ", "0  "), "cache_words": page_words,
                "keys": [("menu", 1500), ("left", 1500), ("down", 800), ("down", 800), ("ok", 1500), ("ok", 3000), ("menu", 1500),
                         ("up", 800), ("ok", 3000), ("menu", 1500)],
                "expect": [b" of the Gear tab: 4 rows, 1 modules, ", b"MODPAGE: row 0: Now: HELLO not running", b"MODPAGE: row 1: Load at startup: On",
                           b"MODPAGE: row 2: Choose modules (1/1)", b"extensions: 1 running, 0 failed", b"modules: 1 running, 0 failed"],
                "sequence": [b"config: [modules] HELLO = off from the next start", b"config: [modules] enabled = off from the next start"],
                "absent": [b"OMKIT.INI not saved", b"MODPAGE: no page"]},
    # The next power-on of that card: no module, the page still there ("always"); Load at startup on again
    "modpagenext": {"file": "good", "log": True, "sessions": ["modpage"], "ini_after": page_ini("1  ", "0  "),
                    "cache_words": page_words,
                    "keys": [("menu", 1500), ("left", 1500), ("down", 800), ("ok", 3000), ("menu", 1500)],
                    "expect": [b"extensions: only those set to always loaded ([modules] enabled = off)", b"MODPAGE: row 0: Now: no module running",
                               b"MODPAGE: row 1: Load at startup: Off", b"config: [modules] enabled = on from the next start"],
                    "absent_run": [b"module HELLO", b"OMKIT.INI not saved"]},
    # The settings of a module: Module settings, HELLO, its one row switched off and saved. The Gear tab's own pages and a
    # plain list of the first one (key 7: page 1, 8: the list) are opened before it and after it, and are the same
    "modpagesets": {"file": "good", "log": True, "extensions": ["MODPAGE"], "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"],
                    "ini": sets_ini("on "), "ini_after": sets_ini("0  "), "cache_words": page_words, "cache_later": page_counts,
                    "keys": [("menu", 1500), ("left", 1500)] + AROUND + [("down", 800)] * 3 + [("ok", 1500), ("ok", 1500), ("ok", 3000)] +
                            [("menu", 1500)] * 2 + AROUND + [("right", 1000), ("menu", 1500)],
                    "same": [(1, 35)] + [(n, n + 20) for n in range(3, 14)],
                    "differ": [(7, 8), (14, 17), (17, 18), (18, 19), (19, 20), (18, 20)],
                    "expect": [b"MODPAGE: row 3: Module settings: none", b"HELLO: hello, boot 1", b"modules: 1 running, 0 failed",
                               b"config: chosen: HELLO greet = off", b"config: [HELLO] greet = off from the next start"],
                    "absent": [b"OMKIT.INI not saved", b"the menu cannot change it"]},
    "modpagesetsnext": {"file": "good", "log": True, "sessions": ["modpagesets"], "ini_after": sets_ini("0  "),
                        "keys": [("menu", 1500), ("left", 1500), ("down", 800), ("down", 800), ("down", 800), ("ok", 1500), ("ok", 1500), ("menu", 1500),
                                 ("menu", 1500), ("menu", 1500)],
                        "expect": [b"modules: 1 running, 0 failed"], "absent_run": [b", boot 2", b"OMKIT.INI not saved"]},
    # A list of three rows, and a setting without its line in OMKIT.INI: its row (key 9) says so, OK on it changes nothing
    "modpageline": {"file": "good", "log": True, "extensions": ["MODPAGE"], "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"],
                    "ini": LINE_INI, "ini_after": LINE_INI, "cache_words": page_words, "cache_later": page_counts,
                    "keys": [("menu", 1500), ("left", 1500), ("down", 800), ("down", 800), ("ok", 1500), ("menu", 1500), ("down", 800),
                             ("ok", 1500), ("ok", 1500), ("ok", 3000)] + [("menu", 1500)] * 3,
                    "same": [(4, 6), (7, 12), (8, 11), (9, 10)], "differ": [(4, 5), (5, 8), (7, 8), (8, 9)],
                    "expect": [b"MODPAGE: row 2: Choose modules (1/3)", b"modules: 1 running, 0 failed",
                               b"config: [HELLO] greet: the menu cannot change it"],
                    "absent": [b"config: chosen", b"OMKIT.INI saved", b"OMKIT.INI not saved"]},
    # The page is never the one the camera remembers (settings 1909 and 1910, both from 1): the menu closed on it by MENU, a
    # half-press and the playback leaves the Gear tab's last own page, 5; closed on another tab, that one. The camera keeps
    # these settings, the page only with its card: "modpagegone" opens the menu without it, "modpagenone" without core too, as with no card
    "modpagekept": {"file": "good", "log": True, "extensions": ["MODPAGE"], "ini": page_ini("on ", "on "), "cache_words": page_words,
                    # after a half-press or the playback MENU goes back to where it was, on ours too: the firmware's own memory
                    "place": [(["menu", "left"], None), (["menu"], (6, 5)),
                              (["menu"], None), (["s1"], (6, 5)), (["menu"], None), (["play"], (6, 5)), (["s1"], (6, 5)),    # closed on ours: there again
                              (["menu"], None), (["menu"], (6, 5)),
                              (["menu", "right"], None), (["menu"], (7, 1)), (["menu"], None),      # closed on another tab, on another page: not on ours
                              (["left", "left", "menu"], (6, 5)), (["menu"], None), (["menu"], (6, 5)),
                              # its last own page has six rows, ours four, and Page Cursor Position (1906) keeps the row
                              ({1906: 1}, None), (["menu"] + ["down"] * 5, None), (["right"], None), (["menu"], (6, 5)),
                              (["menu"], None), (["menu"], (6, 5))],
                    "expect": [b"extensions: 1 running, 0 failed"], "absent": [b"OMKIT.INI saved"]},
    "modpagegone": {"file": "good", "log": True, "place": [({1909: 6, 1910: 5}, (6, 5)), (["menu"], (6, 5)), (["left", "right", "right", "menu"], (7, 1))]},
    "modpagenone": {"file": None, "log": False, "place": [({1909: 6, 1910: 5}, (6, 5)), (["menu"], (6, 5)), (["left", "right", "right", "menu"], (7, 1))]},
    # events: the picture mode direct selection screen opens with OK, OK
    "modev": {"file": "good", "log": True, "screen": True, "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"],
              "ini": ini("[core]", "log_level = debug", "[modules]", "HELLO = on", "[HELLO]", "hide = 0"),
              "expect": [b"event pictmode_check: hook installed, 3 handlers", b"HELLO: events: 0 0 0 0, filter_before -2, unknown -1, hide 0",
                         b"event pictmode_check: 1. HELLO replace priority 5", b"HELLO: pictmode checks 41 (replace 41)"]},
    "modev2": {"file": "good", "log": True, "screen": True, "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"],
               "ini": ini("[modules]", "HELLO = on"), "expect": [b"HELLO: pictmode checks 41 (replace 41), allowed 41, modes 7..63"]},
    "modev3": {"file": "good", "log": True, "screen": True, "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"],
               "ini": ini("[modules]", "HELLO = on", "[HELLO]", "event_pictmode_check = off"),
               "expect": [b"event pictmode_check: HELLO handler off in OMKIT.INI"]},
    # power lever flag already set when core starts: no modules, power-off state; the camera
    # stays alive, so after 5 s core goes on, ignores the flag and loads the modules. The lever stays off:
    # no card writes until the flag clears (12 s later here) - then the lines that waited, in order
    "pending": {"file": "good", "log": True, "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"], "pre_write": [(0x61E41990, 1)],
                "post_write": [(12000, 0x61E41990, 0)],
                "ini": ini("[core]", "log_level = debug", "[modules]", "HELLO = on"),
                "expect": [b"power: power-off already under way at start, modules wait", b"power-off: power lever before core started",
                           b"power-off did not happen, running again", b"power: lever flag still set, ignored until it clears",
                           b"module HELLO 1.0:"],
                "sequence": [b"power-off did not happen, running again",
                             b"power: the lever is off but the camera did not go off: no card writes until the lever is on again",
                             b"module HELLO 1.0:", b"power: the lever is on again, card writes again after "],
                "absent": [b"power: rescue"]},
    # core alone, the debug service on, modules off; the lever off for 12 s without a
    # power-off - the lever hold (no card writes: the stores and the log wait), no rescue (the application is not stuck in
    # the emulator: K2 is 0x5100), the lines written once the lever is on again
    "leverhold": {"kinds": ["debug"], "file": "good", "log": True, "pre_write": [(0x61E41990, 1)], "post_write": [(12000, 0x61E41990, 0)],
                  "ini": ini("[core]", "log_level = debug", "taskdump = on", "[debug]", "enabled = on", "[modules]", "enabled = off"),
                  "expect": [b"modules: disabled in OMKIT.INI", b"debug: on, RAM log bank 0"],
                  "sequence": [b"power-off: power lever before core started", b"power-off did not happen, running again",
                               b"power: the lever is off but the camera did not go off: no card writes until the lever is on again",
                               b"power: the lever is on again, card writes again after "],
                  "absent": [b"power: rescue", b"log: cannot open"]},
    # picture profiles (API 6, CREATPRF): picture mode screen, the dial to colour profile 1 - the UI sees the profile, the
    # stored picture mode stays Natural (GET:111 = 1)
    "prof": {"file": "good", "log": True, "modules": {"CREATPRF": "good"}, "prof": True,
             "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
             "expect": [b"profiles: 3 colour and 3 monochrome, owned by CREATPRF; stored picture mode", b"profiles: the user chose colour 1",
                        b"CREATPRF: colour profile 1 chosen", b"CREATPRF: 40 pictures set, 1 not in the module file, 0 failed"]},
    # more power-ons of prof's card (run prof first): INFO held - safe mode, the last run's profile not set, no hook of its
    # own, nothing loaded; then without INFO - the profile in force from the start again, taken over by CREATPRF
    "profsafe": {"file": "good", "log": True, "sessions": ["prof"], "hold": "info",
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "expect": [b"safe mode: the last run's profile not set at the start (kept for the next)",
                            b"modules: none loaded this start (safe mode)"],
                 "absent_run": [b"in force from the start", b"profiles: installing hooks"]},
    "profback": {"file": "good", "log": True, "sessions": ["profsafe"],
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "expect": [b"profiles: the last run's colour profile 1 in force from the start, until its owner CREATPRF takes"],
                 # A fast first shot: one card write before the hooks (the start record with the run's count), no more
                 "saves_before": (b"profiles: installing hooks", 1)},
    # CREATPRF's store gone from the card, core's still names the profile: the module's word counts, the profile goes off
    # (one write of it in prof, so no .STB yet)
    "profgone": {"file": "good", "log": True, "sessions": ["prof"], "card_rm": ["OMKIT/STORE/CREATPRF.STA"],
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "expect": [b"profiles: the last run's colour profile 1 in force from the start, until its owner CREATPRF takes",
                            b"CREATPRF: no saved profile, colour profile 1 of core's start is off", b"profiles: stock profile 0 set by CREATPRF"],
                 "absent_run": [b"colour profile 1 restored"]},
    # CREATPRF after FILMLOOK: the GUI's first read of 111 comes before the profile's sign is set. It is answered Natural
    # until then, and the sign is on the shooting screen all the same (shooting.png); emu_load_wait makes the loading as
    # long as a camera's
    "proforder": {"kinds": ["debug"], "file": "good", "shooting": True, "log": True, "sessions": ["prof"], "modules": {"CREATPRF": "good", "FILMLOOK": "good"},
                  "dirs": ["OMKIT/FILMLOOK"], "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "CREATPRF = on",
                             "[debug]", "emu_load_wait = 2000"),
                  "expect": [b"profiles: the last run's colour profile 1 in force from the start, until its owner CREATPRF takes",
                             b"CREATPRF: colour profile 1 restored", b"modules: 2 running, 0 failed"]},
    # [CREATPRF] pictures = later: no profile active at start, so every picture from the core loop after ready, from the
    # copy in memory (no read of the module file then); the picture mode screen opened right after loading sees the first
    # sets go through (a first set never waits), and the count line comes once all are set
    "proflater": {"kinds": ["debug"], "file": "good", "log": True, "modules": {"CREATPRF": "good"}, "prof": True,
                  "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on", "[CREATPRF]", "pictures = later"),
                  "expect": [b"CREATPRF: pictures: 40 copied", b"CREATPRF: profiles service enabled, the other pictures from the core loop after ready",
                             b"CREATPRF: colour profile 1 chosen", b"CREATPRF: 40 pictures set, 1 not in the module file, 0 failed"],
                  "absent": [b"CREATPRF: pictures wait while a screen"]},
    # the profile editors after the look's editors came (the shared UI hooks): colour profile 1, Color/Vivid "all" +1 and the
    # curve's Hi -1, Sh -1 reach the profile's cells
    "profedit": {"file": "good", "log": True, "modules": {"CREATPRF": "good"}, "prof": True, "profedit": True,
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "cells_expect": {**{928 + i: 1 for i in range(12)}, 976: -1, 978: -1, 977: 0},
                 "expect": [b"profiles: the user chose colour 1", b"CREATPRF: colour profile 1 chosen"]},
    # monochrome profile 1: the allocator setup sees the profile's type and takes the large layout (mode 1); its editors
    # Color/Level shows the camera's "Color" (4221) and the module's "Level" (4224), the curve "Sh" and "Hi"
    "profmono": {"file": "good", "log": True, "modules": {"CREATPRF": "good"}, "prof": True, "prof_steps": 11, "monoedit": True,
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "expect": [b"profiles: the user chose monochrome 1", b"mode 1; calls on other CPUs"]},
    # mono_filters = alternative: CREATPRF computes the softer matrices from the camera's own (read through core, API 18) and
    # they replace the camera's; the values are the expected matrices
    "profalt": {"file": "good", "log": True, "modules": {"CREATPRF": "good"},
                "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on", "[CREATPRF]", "mono_filters = alternative"),
                "expect": [b"CREATPRF: monochrome filter 3 level 2: 370 -173 59 / 146 172 -62 / 174 -54 136",
                           b"CREATPRF: monochrome filter 3 level 3: 408 -230 78 / 194 144 -82 / 232 -72 96",
                           b"CREATPRF: monochrome filter 6 level 2: 273 -185 168 / 101 114 41 / 236 -231 251",
                           b"CREATPRF: monochrome filter 7 level 2: 136 -54 174 / -62 172 146 / 59 -173 370",
                           b"CREATPRF: monochrome filter 8 level 2: 73 -26 209 / -77 214 119 / -102 92 266",
                           b"CREATPRF: monochrome filters: alternative, 8 of 8 matrices set",
                           b"CREATPRF: 40 pictures set, 1 not in the module file, 0 failed", b"modules: 1 running, 0 failed"],
                "absent": [b"matrix not set", b"not readable", b"refused"]},
    # mono_filters: the value in any case (CREATPRF 1.3); an unknown value - a warning and the camera's own filters
    "profaltcase": {"file": "good", "log": True, "modules": {"CREATPRF": "good"},
                    "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on", "[CREATPRF]", "mono_filters = Alternative"),
                    "expect": [b"CREATPRF: monochrome filters: alternative, 8 of 8 matrices set", b"modules: 1 running, 0 failed"]},
    "profaltbad": {"file": "good", "log": True, "modules": {"CREATPRF": "good"},
                   "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on", "[CREATPRF]", "mono_filters = softer"),
                   "expect": [b"CREATPRF: mono_filters = softer: not original or alternative - original", b"modules: 1 running, 0 failed"],
                   "absent": [b"monochrome filters: alternative"]},
    # the same card again: the profile chosen last time (colour 1) is restored at power-on, the stored mode is Natural
    "profagain": {"file": "good", "log": True, "sessions": ["prof"],
                  "expect": [b"stored picture mode 2", b"profiles: colour profile 1 set by CREATPRF", b"CREATPRF: colour profile 1 restored"]},
    "modagain": {"file": "good", "log": True, "sessions": ["mod"], "expect": [b"HELLO: privet, boot 2", b"season summer"]},
    "modfail": {"file": "good", "log": True, "modules": {"HELLO": "good", "BAD": "crc"},
                "ini": ini("[modules]", "NOPE = on", "BAD = on", "HELLO = on", "later = maybe", "[HELLO]", "fail = on"),
                "expect": [b"module NOPE: no file MODULES" + bytes([92]) + b"NOPE.OMM", b"module BAD: name in the file differs",
                           b"HELLO: fail = on, returning an error", b"module HELLO: module_init returned 7, unloaded",
                           b"[modules] later = maybe, expected on or off", b"modules: 0 running, 1 failed"]},
    "modcrc": {"file": "good", "log": True, "modules": {"HELLO": "crc"}, "ini": ini("[modules]", "HELLO = on"),
               "expect": [b"module HELLO: checksum mismatch, not loaded"]},
    "modoff": {"file": "good", "log": True, "modules": {"HELLO": "good"}, "ini": ini("[modules]", "enabled = off", "HELLO = on"),
               "expect": [b"modules: disabled in OMKIT.INI"]},
    # the same card: OMKIT.INI and the store from the previous run, which the emulator stopped without a power-off
    # The debug service: on, with the RAM log and its USB operations registered (USB is not run here); and
    # without card writes - no log, no store on the card, the RAM bank's header and its first record read at the end
    "debugon": {"kinds": ["debug"], "file": "good", "log": True, "ini": ini("[core]", "log_level = debug", "[debug]", "enabled = on", "write = on"),
                "expect": [b"debug: on, RAM log bank 0 (power-on 1) of 65536 bytes, level 4, files and restart over USB allowed",
                           b"debug: no RAM log of a run before", b"debug: USB operations 9e00..9e02 ready (MTP mode)"],
                "absent": [b"[debug] ", b"debug: USB operations not installed"],
                "reads": [("bank0", 0xA375FF00, 64), ("data0", 0xA375FF80, 64)]},
    "debugnocard": {"kinds": ["debug"], "file": "good", "log": False, "ini": ini("[core]", "log_level = debug", "[debug]", "enabled = on",
                                                              "card_writes = off"),
                    "files_absent": [("OMKIT/STORE", "CORE.STA"), ("OMKIT/STORE", "CORE.STB"), ("OMKIT/LOG", "CORE.LOG")],
                    "reads": [("bank0", 0xA375FF00, 64), ("data0", 0xA375FF80, 64)]},
    # One CORE.LOG for all power-ons: the run before stays in the same file - its lines (boot 1, the sample
    # written) and this run's (boot 2, the file read) are both there; the line "keeps the previous run's log" is gone
    "again": {"file": "good", "log": True, "sessions": ["good"], "expect": [b"boot 2 since the store was created",
                                                                       b"did not end with a power-off",
                                                                       b"config: no OMKIT.INI, template written",
                                                                       b"config OMKIT.INI",
                                                                       b"boot 1 since the store was created"],
              "sequence": [b"boot 1 since the store was created", b"boot 2 since the store was created"],
              "counts": {b"======== OMKit core ": 2}},
    "ini": {"file": "good", "log": True, "sessions": ["again"],
            "ini": b"[core]\r\nlog_level = debug\r\nrun_logs = on\r\ncolour = red\r\nnot a setting\r\n"},
    "latefile": {"file": "good", "log": True, "path_ms": 3000},
    "exhaust": {"file": "good", "log": False, "path_ms": 14000},
    # A release build (OMK_BUILD=release) with the settings of a debug build in OMKIT.INI: one warning for the sections of
    # the debug build, the debug level refused, the debug build's keys of [core] unknown; no debug service, no scenario
    "relkeys": {"file": "good", "log": True, "modules": {"HELLO": "good"}, "dirs": ["OMKIT/HELLO"], "kinds": ["release"],
                "ini": ini("[core]", "log_level = debug", "taskdump = on", "power_rescue = on", "[debug]", "enabled = on",
                           "write = on", "[shoot]", "run = boot", "steps = stock", "[modules]", "HELLO = on"),
                "expect": [b"config: log_level = debug is only in a debug build, using info",
                           b"config: 4 keys are only in a debug build and are not read (the first: [debug] enabled)",
                           b"config: [core] taskdump unknown", b"config: [core] power_rescue unknown", b"module HELLO 1.0:",
                           b"modules: 1 running, 0 failed"],
                "files_absent": [("OMKIT", "SHOOT.END")]},
    # An extension (HELLOX): loaded before the modules, its firmware call, its memory
    "ext": {"file": "good", "log": True, "extensions": ["HELLOX"],
            "ini": ini("[extensions]", "HELLOX = on", "[HELLOX]", "nap = 20"),
            "expect": [b"extension HELLOX 1.0:", b"the firmware slept ", b"hello from a platform extension on CPU 0",
                       b"extensions: 1 running, 0 failed"]},
    # core.draw (DRAWX on the picture mode screen). The emulator has no CPU 1, so no C3D drawing runs: its running id
    # (C3D_ID) stays as the case writes it, and what is checked is the side of CPU 0 - the drawing published and taken
    # down, the renderer's mode, the five kind tables. tests/emu "draw": draw_steps(), draw_check()
    "drawstrip": {"file": "good", "log": True, "extensions": ["DRAWX"], "ini": draw_ini("strip"),
                  "draw": [("open",), ("snap", "before", STOCK_STRIP), ("key", "info", 800), ("snap", "on", OURS_STRIP),
                           ("key", "right", 800), ("snap", "moved", OURS_STRIP), ("key", "info", 800),
                           ("snap", "off", STOCK_STRIP), ("key", "info", 800), ("key", "down", 1200),
                           ("snap", "away", {"mode": 0, "kind": 1, "item": -111}), ("key", "up", 1200),
                           ("snap", "back", OURS_STRIP), ("key", "ok", 2500), ("snap", "left", LEFT)],
                  "expect": [b"DRAWX: strip drawing: 0", b"DRAWX: drawing off, 0 key events kept", b"DRAWX: the screen was left"],
                  "absent": [b"ui: full screen"]},
    # A key soon after the drawing went down, its own C3D drawing over: DRAWX has the display put back at that key and
    # gives it to the screen, not only 1.5 s later
    "drawkey": {"file": "good", "log": True, "extensions": ["DRAWX"], "ini": draw_ini("full"),
                "draw": [("open",), ("key", "info", 300), ("c3d", 8), ("wait", 500), ("snap", "on", OURS_FULL),
                         ("key", "info", 100), ("c3d", 0), ("wait", 700), ("key", "right", 300), ("snap", "off", STOCK_STRIP),
                         ("key", "ok", 3000), ("snap", "left", LEFT)],
                "sequence": [b"DRAWX: whole-screen drawing: 0", b"DRAWX: drawing off", b"ui: full screen over: kind tables back"]},
    "drawfull": {"file": "good", "log": True, "extensions": ["DRAWX"], "ini": draw_ini("full"),
                 "draw": [("open",), ("snap", "before", STOCK_STRIP), ("key", "info", 300), ("c3d", 8), ("wait", 500),
                          ("snap", "on", OURS_FULL), ("key", "right", 500), ("key", "down", 500),
                          ("snap", "kept", OURS_FULL), ("key", "info", 300),
                          ("snap", "ending", {"list": 0, "kind": 7, "item": 111}),       # its kind-7 drawing still runs
                          ("c3d", 0), ("wait", 2000), ("key", "right", 800), ("snap", "off", STOCK_STRIP),
                          ("key", "info", 800), ("snap", "again", OURS_FULL), ("key", "info", 2500),
                          ("key", "ok", 3000), ("snap", "left", LEFT)],
                 "sequence": [b"DRAWX: whole-screen drawing: 0", b"DRAWX: drawing off, 4 key events kept",
                              b"ui: full screen over: kind tables back", b"DRAWX: whole-screen drawing: 0",
                              b"ui: full screen over: kind tables back"],
                 "absent": [b"taken down"]},
    # The same with the profiles on the card: their hooks go in after core.draw's (an extension starts first)
    "drawprof": {"file": "good", "log": True, "extensions": ["DRAWX"], "modules": {"CREATPRF": "good"},
                 "ini": draw_ini("full", "[modules]", "CREATPRF = on"),
                 "draw": [("open",), ("snap", "before", STOCK_STRIP), ("key", "info", 300), ("c3d", 8), ("wait", 500),
                          ("snap", "on", OURS_FULL), ("key", "info", 300), ("c3d", 0), ("wait", 2000), ("key", "right", 800),
                          ("snap", "off", STOCK_STRIP), ("key", "ok", 2500), ("snap", "left", LEFT)],
                 "expect": [b"module CREATPRF ", b"DRAWX: whole-screen drawing: 0", b"modules: 1 running, 0 failed"],
                 "absent": [b"no graphic editors", b"not as expected", b"no drawing on the strip"]},
    # Another C3D drawing runs: the whole-screen one is refused (-3) and the tables stay; later, up,
    # it goes down at the screen's own timeout
    "drawbusy": {"file": "good", "log": True, "extensions": ["DRAWX"], "ini": draw_ini("full"),
                 "draw": [("open",), ("c3d", 2), ("key", "info", 800), ("snap", "refused", STOCK_STRIP), ("c3d", 0),
                          ("key", "info", 800), ("snap", "on", OURS_FULL), ("wait", 11500), ("snap", "left", LEFT)],
                 "sequence": [b"DRAWX: whole-screen drawing: -3", b"DRAWX: whole-screen drawing: 0",
                              b"DRAWX: drawing off, 0 key events kept", b"ui: full screen over: kind tables back"]},
    # A second whole-screen drawing while the tables are still over from the first, and off before its start was seen: what
    # was seen of the first must not end the wait of the second (it did, "0 ms after the end"). The waits are short: the
    # screen closes itself 8 s after the last key it saw, and DRAWX keeps the keys. A half-press right after
    # the drawing went down leaves the screen (drawendhalf)
    "drawtwice": {"file": "good", "log": True, "extensions": ["DRAWX"], "ini": draw_ini("full"),
                  "draw": [("open",), ("key", "info", 300), ("c3d", 8), ("wait", 200), ("snap", "first", OURS_FULL),
                           ("key", "info", 1600), ("snap", "over", {"list": 0, "kind": 7, "item": 111}), ("c3d", 0),
                           ("wait", 450), ("key", "info", 500), ("snap", "second", OURS_FULL), ("key", "info", 500),
                           ("snap", "waits", {"list": 0, "kind": 7, "item": 111}), ("wait", 1700), ("key", "right", 800),
                           ("snap", "off", STOCK_STRIP), ("key", "ok", 3000), ("snap", "left", LEFT)],
                  "sequence": [b"DRAWX: whole-screen drawing: 0", b"DRAWX: drawing off, 0 key events kept",
                               b"DRAWX: whole-screen drawing: 0", b"DRAWX: drawing off, 0 key events kept",
                               b"ui: full screen over: kind tables back"],
                  "absent": [b" 0 ms after the end"]},
    "drawendhalf": {"file": "good", "log": True, "extensions": ["DRAWX"], "ini": draw_ini("full"),
                    "draw": [("open",), ("key", "info", 300), ("c3d", 8), ("wait", 500), ("snap", "on", OURS_FULL),
                             ("key", "info", 100), ("hold", "s1", 700, 200), ("c3d", 0), ("wait", 4000),
                             ("snap", "left", LEFT), ("open",), ("snap", "reopened", STOCK_STRIP)],
                    "sequence": [b"DRAWX: drawing off, 0 key events kept", b"ui: full screen over: kind tables back"]},
    # The cursor leaves the strip under a whole-screen drawing (an owner that lets the keys through): core takes it down
    "drawfocus": {"file": "good", "log": True, "extensions": ["DRAWX"], "ini": draw_ini("full", "keys = off"),
                  "draw": [("open",), ("key", "info", 300), ("c3d", 8), ("wait", 500), ("snap", "on", OURS_FULL),
                           ("key", "down", 1000), ("snap", "away", {"list": 0, "kind": 7, "item": -111}), ("c3d", 0),
                           ("wait", 2000), ("key", "up", 1000), ("snap", "back", STOCK_STRIP), ("key", "info", 800),
                           ("snap", "again", OURS_FULL), ("key", "info", 2500), ("key", "ok", 3000), ("snap", "left", LEFT)],
                  "sequence": [b"ui: full screen: taken down, the strip is not the current item any more",
                               b"ui: full screen over: kind tables back"]},
    # The same onto the column's last item, the look's Halation row: 2148 stores the strip (111) for a row of ours
    "drawrow": {"file": "good", "log": True, "extensions": ["DRAWX"], "modules": {"FILMLOOK": "good"},
                "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP"],
                "card_files": {**FX_PROGRAMS, **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                                 for n in ("EKTAR", "PORTRA400", "TRIX")}},
                "ini": draw_ini("full", "keys = off", "[modules]", "FILMLOOK = on"),
                "draw": [("open",), ("turn", "sub", 1, 900), ("turn", "sub", 1, 2500), ("key", "info", 300), ("c3d", 8), ("wait", 500),
                         ("snap", "on", OURS_FULL), ("key", "up", 1000), ("snap", "away", {"list": 0, "kind": 7, "mode": 0, "item": 111}),
                         ("c3d", 0), ("wait", 2000), ("key", "down", 1000), ("snap", "back", STOCK_STRIP), ("key", "ok", 3000),
                         ("snap", "left", LEFT)],
                "expect": [b"look: optics rows in place", b"look: the user turned it on", b"modules: 1 running, 0 failed"],
                "sequence": [b"ui: full screen: taken down, the strip is not the current item any more",
                             b"ui: full screen over: kind tables back"]},
    # A half-press leaves the screen under a whole-screen drawing: the tables go back in shooting (the core task)
    "drawhalf": {"file": "good", "log": True, "extensions": ["DRAWX"], "ini": draw_ini("full"),
                 "draw": [("open",), ("key", "info", 300), ("c3d", 8), ("wait", 500), ("snap", "on", OURS_FULL),
                          ("hold", "s1", 1200, 200), ("c3d", 0), ("wait", 4000), ("snap", "left", LEFT), ("open",),
                          ("snap", "reopened", STOCK_STRIP)],
                 "sequence": [b"DRAWX: the screen was left: drawing off", b"ui: full screen over: kind tables back"]},
    # the film look (API 14, FILMLOOK): the slot i-Enhance shows the look, its column is the Color Creator's [111, 5029], the
    # dials on the item step the presets (615/616 swallowed, the stored mode stays Natural)
    "film": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "film": True,
             "card_files": {f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP" for n in ("PORTRA400", "TRIX", "ULTRAMAX")},
             "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "exif = on"),
             "expect": [b"FILMLOOK: 3 presets in OMKIT\\FILMLOOK\\",b"look: owned by FILMLOOK, in the place of picture mode 7",
                        b" pictures set, 0 not in the module file, 0 failed", b"look: the user turned it on", b"look: entry 1 of 3 chosen", b"look: entry 2 of 3 chosen",
                        b"FILMLOOK: preset 2 'Kodak Tri-X 400'", b"isp: override on", b"modules: 1 running, 0 failed"]},
    # both: the profiles (CREATPRF, loaded first) and the look share the UI hooks; the look's slot works as alone
    "filmprof": {"file": "good", "log": True, "modules": {"CREATPRF": "good", "FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"],
                 "film": True, "card_files": {"OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP",
                                              "OMKIT/FILMLOOK/ULTRAMAX.ISP": "resources/modules/filmlook/presets/ULTRAMAX.ISP"},
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on", "FILMLOOK = on"),
                 "expect": [b"profiles: 3 colour and 3 monochrome, owned by CREATPRF", b"look: owned by FILMLOOK",
                            b"look: the user turned it on", b"look: entry 1 of 2 chosen", b"modules: 2 running, 0 failed"]},
    # the same card again: the look and the preset chosen last time (UltraMax) are back at power-on, the tables on at once:
    # the stored preset's tables go to the ISP service before the presets are read (one "override on": the first tick
    # gives the same tables), the look is turned on once, the preset's "on" line comes last
    "filmagain": {"file": "good", "log": True, "sessions": ["film"],
                  "expect": [b"FILMLOOK: look restored, preset 3 'Kodak UltraMax 400'", b"look: on by FILMLOOK",
                             b"FILMLOOK: preset 3 'Kodak UltraMax 400' (ULTRAMAX.ISP"],
                  "sequence": [b"look: owned by FILMLOOK", b"look: on by FILMLOOK", b"isp: override on",
                               b"FILMLOOK: ULTRAMAX.ISP (CRC ", b"its tables are on, before the presets are read",
                               b"FILMLOOK: preset 1: ", b"FILMLOOK: 3 presets in OMKIT", b"look: 3 entries, entry 2 chosen",
                               b"FILMLOOK: look restored, preset 3 'Kodak UltraMax 400'", b" ready, api ",
                               b"FILMLOOK: preset 3 'Kodak UltraMax 400' (ULTRAMAX.ISP"],
                  # the log holds both runs (the first one did not end with a power-off): 5 + 1 and 2 + 1
                  "counts": {b"isp: override on": 6, b"look: on by FILMLOOK": 1, b"FILMLOOK: preset 3 'Kodak UltraMax 400' (": 3},
                  "absent": [b"look turned off while the presets were read"]},
    # long preset names (API 15, file_list_long): one with spaces, one 8.3, one long; a name of 44 characters is skipped
    "filmlong": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "film": True,
                 "card_files": {"OMKIT/FILMLOOK/Kodak Tri-X 400.isp": "resources/modules/filmlook/presets/TRIX.ISP",
                                "OMKIT/FILMLOOK/PORTRA400.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
                                "OMKIT/FILMLOOK/wong_kar_wai.isp": "resources/modules/filmlook/presets/ULTRAMAX.ISP",
                                "OMKIT/FILMLOOK/a_preset_name_much_longer_than_the_limit.isp": "resources/modules/filmlook/presets/EKTAR.ISP"},
                 "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "exif = on"),
                 "expect": [b"FILMLOOK: file_list(*.ISP): 1 names skipped (longer than 39",
                            b"FILMLOOK: 3 presets in OMKIT\\FILMLOOK\\", b"FILMLOOK: 3 cassette pictures, 0 presets without one",
                            b"look: the user turned it on", b"FILMLOOK: preset 1 'Kodak Tri-X 400' (Kodak Tri-X 400.isp",
                            b"look: entry 2 of 3 chosen", b"FILMLOOK: preset 2 'Kodak Portra 400' (PORTRA400.ISP",
                            b"isp: override on", b"modules: 1 running, 0 failed"]},
    # the same card again: the preset chosen last (a long name) is back from the store at power-on
    "filmlongagain": {"file": "good", "log": True, "sessions": ["filmlong"],
                      "expect": [b"FILMLOOK: look restored, preset 3 'Kodak UltraMax 400'",
                                 b"FILMLOOK: preset 3 'Kodak UltraMax 400' (wong_kar_wai.isp",
                                 b"FILMLOOK: wong_kar_wai.isp (CRC "],     # a long name read first, by the store's name
                      "sequence": [b"its tables are on, before the presets are read", b"FILMLOOK: preset 1: ",
                                   b"FILMLOOK: look restored, preset 3 'Kodak UltraMax 400'"],
                      "counts": {b"isp: override on": 6}},      # both runs in the log: 5 + 1
    # the release preset set (resources/modules/filmlook/presets): FILMLOOK lists all 32,
    # each with its cassette picture, long names among them (E100NIGHT.ISP, OLDORTHOUXP.ISP, XTRA400SCAN.ISP)
    "presets": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "film": True,
                "card_files": {f"OMKIT/FILMLOOK/{p.name}": f"resources/modules/filmlook/presets/{p.name}"
                               for p in sorted((TREE / "resources/modules/filmlook/presets/").glob("*.ISP"))},
                "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on"),
                "expect": [b"FILMLOOK: 32 presets in OMKIT", b"FILMLOOK: 32 cassette pictures, 0 presets without one",
                           b"look: the user turned it on", b"modules: 1 running, 0 failed"],
                "absent": [b"skipped", b"refused"]},
    # more than 64 .ISP files in the folder: 64 listed and a warning; scope in another case (Stills)
    "film65": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "film": True,
               "card_files": {f"OMKIT/FILMLOOK/P{k:02d}.ISP": "resources/modules/filmlook/presets/TRIX.ISP"
                              for k in range(65)},
               "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "scope = Stills"),
               "expect": [b"FILMLOOK: more than 64 .ISP files in OMKIT", b"FILMLOOK: 64 presets in OMKIT",
                          b"isp: tables for stills", b"modules: 1 running, 0 failed"],
               "absent": [b"scope = Stills: not"]},
    "filmscope": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "film": True,
                  "card_files": {"OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP"},
                  "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "scope = pictures"),
                  "expect": [b"FILMLOOK: scope = pictures: not both, stills or live - both", b"isp: tables for live view stills",
                             b"modules: 1 running, 0 failed"]},
    # a module that fails module_init after it took the ISP service (FILMLOOK with a slot that does not exist:
    # isp_scope, then look_enable refuses) - the service is released, the camera's own tables are asked back
    "filmbadslot": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"],
                    "card_files": {"OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP"},
                    "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "slot = nosuch"),
                    "expect": [b"isp: colour path hooks installed, owned by FILMLOOK", b"look: no slot 'nosuch' here",
                               b"FILMLOOK: the film look is not available in slot nosuch",
                               b"module FILMLOOK: module_init returned 4, unloaded",
                               b"isp: FILMLOOK failed to start, the service is free", b"modules: 0 running, 1 failed"],
                    "absent": [b"isp: override on", b"plain sleep from now on"]},
    # fast dials on the look's item: how many writes the UI makes of 8 detents 120 ms apart
    "filmfast": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "film": True,
                 "fast": True, "card_files": {f"OMKIT/FILMLOOK/{p.name}": f"resources/modules/filmlook/presets/{p.name}"
                                              for p in sorted((TREE / "resources/modules/filmlook/presets/").glob("*.ISP"))},
                 "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on"),
                 "expect": [b"look: the user turned it on", b"modules: 1 running, 0 failed"]},
    # The look's grain (API 17): three tiles and a bad one; the column [111, 5029, 5375, 5372, 5370, 5374], the grain item
    # on 5374 (the column's last): the front dial (main) steps the tile, the rear (sub) the strength, a long OK - Off; the
    # stored cells untouched; the allocator is in mode 1 from the start (the look's stills have the effects in RAW)
    "filmgrain": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/GRAIN", "OMKIT/DSP"],
                  "filmgrain": True, "timeout": 300,
                  "card_files": {**FX_PROGRAMS, "OMKIT/FILMLOOK/PORTRA400.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
                                 "OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP",
                                 "OMKIT/GRAIN/CLASS400.GRN": "resources/modules/filmlook/grain/CLASS400.GRN",
                                 "OMKIT/GRAIN/FINE100.GRN": "resources/modules/filmlook/grain/FINE100.GRN",
                                 "OMKIT/GRAIN/COLOR400.GRN": "resources/modules/filmlook/grain/COLOR400.GRN"},
                  "card_bytes": {"OMKIT/GRAIN/BROKEN.GRN": b"OMGR" + bytes(60)},
                  "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "grain_tile = CLASS400"),
                  "cells": [111, 615, 616, 901, 7, 8, 59] + list(range(928, 940)) + list(range(2197, 2205)),
                  "expect": [b"grain: BROKEN.GRN: not version 2, left out", b"grain: tile 1: CLASS400.GRN 'CLASSIC 400', 512 x 512",
                             b"grain: the look's grain by FILMLOOK: 3 tiles", b"FILMLOOK: grain: 3 tiles, the default CLASS400.GRN",
                             b"grain: allocator large layout (mode 1): the look's stills have the effects in RAW",
                             b"look: the user turned it on", b"modules: 1 running, 0 failed"],
                  "sequence": [b"look: edit group 3 index 0 value 1", b"FILMLOOK: preset 1: grain COLOR400.GRN, strength 0",
                               b"grain: tile COLOR400.GRN 'COLOR 400' loaded in",
                               b"look: edit group 3 index 1 value 1",
                               b"look: edit group 3 index 1 value 2", b"look: edit group 3 index 1 value 3",
                               b"look: edit group 3 index 1 value 2", b"look: edit group 3 index 1 value 0",
                               b"look: edit group 3 index 1 value 1",
                               b"look: edit group 3 index 0 value 0", b"grain: tile CLASS400.GRN 'CLASSIC 400' loaded in",
                               b"look: edit group 3 index 0 value 1", b"look: edit group 3 index 0 value 0",
                               b"grain: tile CLASS400.GRN 'CLASSIC 400' loaded in"],
                  "absent": [b"editor changes lost", b"not installed", b"grain not given"]},
    # the same card again: the preset's grain (CLASS400, strength 1) restored with its edits; the tile loaded, the allocator in
    # mode 1 without any key pressed (the picture mode rebuilt at the GUI's first read)
    "filmgrainagain": {"file": "good", "log": True, "sessions": ["filmgrain"], "timeout": 120,
                       "expect": [b"FILMLOOK: edits of 1 presets restored", b"FILMLOOK: look restored",
                                  b"grain: tile CLASS400.GRN 'CLASSIC 400' loaded in", b"grain: allocator large layout (mode 1)",
                                  b"grain: allocator mode 1"],
                       # the tables early, the stored edits (found by the file's CRC) after the presets
                       "sequence": [b"its tables are on, before the presets are read", b"FILMLOOK: preset 1: ",
                                    b"FILMLOOK: edits of 1 presets restored", b"FILMLOOK: look restored"],
                       "counts": {b"isp: override on": 4}},     # both runs in the log: 3 + 1
    # The optics rows (API 20): Bloom (5372) and Halation (5370), column [111, 5029, 5375, 5372, 5370, 5374] (two pages). On Portra 400: Bloom - main +1 six times (1..5, the stop at 5), main -1, sub +1 (-1), sub -1, left,
    # right, a long OK (0), main +1; Halation - main +1 twice; down wraps to the strip, up comes back; closed on Halation
    # and opened again - the cursor back on Halation (its row memory: 2148 keeps the strip, the UI reads the row back);
    # Tri-X: Bloom 1, Halation 2; Portra again: its Bloom +1 from its own 1. The row memory is never an optics row's item
    # (GET:2148), the stored cells untouched, the left cell's sign lists ours (5 choices) in all five slots. The
    # grain item after Halation: down from Halation to it, the strip, up to it and to Halation
    "filmoptics": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/GRAIN", "OMKIT/DSP"],
                   "filmoptics": True, "timeout": 400,
                   "card_files": {**FX_PROGRAMS, "OMKIT/FILMLOOK/PORTRA400.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
                                  "OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP",
                                  "OMKIT/GRAIN/CLASS400.GRN": "resources/modules/filmlook/grain/CLASS400.GRN",
                                  "OMKIT/GRAIN/FINE100.GRN": "resources/modules/filmlook/grain/FINE100.GRN"},
                   "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "grain_tile = CLASS400"),
                   "cells": [111, 615, 616, 901, 7, 8, 59] + list(range(928, 940)) + list(range(2197, 2205)),
                   "expect": [b"look: optics rows in place: Bloom 5372, Halation 5370", b"FILMLOOK: optics rows: on",
                              b"look: the user turned it on", b"FILMLOOK: preset 1: bloom 5", b"FILMLOOK: preset 2: bloom 1",
                              b"FILMLOOK: preset 1: halation 3", b"FILMLOOK: preset 2: halation 2", b"FILMLOOK: 21 pictures set",
                              b"modules: 1 running, 0 failed"],
                   "sequence": [b"look: entry 1: bloom 0, halation 0",
                                b"group 4 index 0 value 1", b"group 4 index 0 value 2", b"group 4 index 0 value 3",
                                b"group 4 index 0 value 4", b"group 4 index 0 value 5", b"group 4 index 0 value 4",
                                b"group 4 index 0 value 3", b"group 4 index 0 value 4", b"group 4 index 0 value 3",
                                b"group 4 index 0 value 4", b"group 4 index 0 value 0", b"group 4 index 0 value 1",
                                b"group 4 index 1 value 1", b"group 4 index 1 value 2", b"group 4 index 1 value 3",
                                b"look: entry 1 of 2 chosen", b"look: entry 2: bloom 0, halation 0",
                                b"group 4 index 0 value 1", b"group 4 index 1 value 1", b"group 4 index 1 value 2",
                                b"look: entry 0 of 2 chosen", b"look: entry 1: bloom 1, halation 3", b"group 4 index 0 value 2"],
                   "counts": {b"group 4 index 0 value 5": 1, b"group 4 index 0 value 0": 1, b"editor changes lost": 0,
                              b"swallowed, not an edit": 0},
                   "absent": [b"optics rows not", b"optics strengths not given", b"sign lists not as expected"]},
    # The stock sliders with the optics rows' hooks in the slider child's setup (0x60e2c46a, 0x60e2c637) and the string
    # getter: Natural's column, sharpness 7, contrast 8 and saturation 59 stepped past both ends with both dials and the
    # arrows (the values read after every step, GET:7/8/59), then put back; FILMLOOK loaded (the hooks in place). The
    # values must be the same as without the hooks ("values")
    "stocksliders": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"],
                     "stocksliders": True, "timeout": 300,
                     "card_files": {f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP" for n in ("PORTRA400", "TRIX")},
                     "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on"),
                     "expect": [b"modules: 1 running, 0 failed"],
                     # as without the hooks: 2148, then each slider from 0 - main +1 x3, -1 x5,
                     # sub +1 x2, -1, right, left x2, right
                     "values": [(2148, 111)] + [x for i in (7, 8, 59) for x in [(2148, i)] + [
                         (i, v % (1 << 32)) for v in (0, 1, 2, 2, 1, 0, -1, -2, -2, -2, -2, -1, 0, -1, -2, -1)]]},
    "filmopticsagain": {"file": "good", "log": True, "sessions": ["filmoptics"], "timeout": 200, "filmopticsagain": True,
                        "expect": [b"FILMLOOK: edits of 2 presets restored", b"FILMLOOK: look restored",
                                   b"look: entry 1: bloom 2, halation 3", b"look: optics rows in place"],
                        "sequence": [b"look: entry 1: bloom 2, halation 3", b"group 4 index 0 value 3",
                                     b"FILMLOOK: preset 1: bloom 3"]},
    # The tone mask: filmgrain's steps with a mask test list. The first run starts
    # the list (level "off", on the card before the hooks), arms it once the allocator is in mode 1; the run ends without a
    # power-off - the next one marks it a reset and tests "flat": the mask curve goes to the ISP driver, then the route;
    # chroma 50 on the colour preset
    "filmmask": {"kinds": ["debug"], "file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/GRAIN"],
                 "filmgrain": True, "timeout": 300,
                 "card_files": {"OMKIT/FILMLOOK/PORTRA400.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
                                "OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP",
                                "OMKIT/GRAIN/CLASS400.GRN": "resources/modules/filmlook/grain/CLASS400.GRN",
                                "OMKIT/GRAIN/FINE100.GRN": "resources/modules/filmlook/grain/FINE100.GRN",
                                "OMKIT/GRAIN/COLOR400.GRN": "resources/modules/filmlook/grain/COLOR400.GRN"},
                 "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "grain_tile = CLASS400",
                            "[grain]", "mask_test = off, flat, bogus", "mask_jobs = 2", "chroma = 50"),
                 "expect": [b"grain: mask_test: 'bogus' is not off, list, flat, step, film or chroma - left out",
                            b"grain: mask test run 1 starts", b"grain: mask test: this run tests step 1 of 2 (off), 0 of 2 jobs",
                            b"grain: the look's stills: route GF, level off, chroma 50 (mask test)",
                            b"grain: mask test step 1 (off) armed", b"FILMLOOK: preset 1 'Kodak Portra 400' (PORTRA400.ISP, CRC %s) on, colour" % preset_crc("PORTRA400"),
                            b"FILMLOOK: preset 2 'Kodak Tri-X 400' (TRIX.ISP, CRC %s) on, black and white (no colour grain)" % preset_crc("TRIX"),
                            b"grain: the look's stills: route GF, level off, chroma 0 (mask test)",
                            b"modules: 1 running, 0 failed"],
                 "absent": [b"not installed", b"grain not given", b"mask test: no store"]},
    "filmmaskagain": {"kinds": ["debug"], "file": "good", "log": True, "sessions": ["filmmask"], "timeout": 120,
                      "expect": [b"grain: mask test: the run before did not end with a power-off at step 1 (off) after 0 jobs: "
                                 b"marked as a reset", b"grain: mask test step 1, off: RESET the camera",
                                 b"grain: mask test: this run tests step 2 of 2 (flat)",
                                 b"grain: mask curve flat (w at Y 0, 64, 128, 192, 255: 1023 1023 1023 1023 1023)",
                                 b"grain: the look's stills: route mask, level flat, chroma 50 (mask test)",
                                 b"grain: mask test step 2 (flat) armed"]},
    # the release card: its sample OMKIT.INI (mask = film), all the grain tiles and two presets
    "maskcard": {"file": "good", "log": True, "modules": {"CREATPRF": "good", "FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/GRAIN"],
                 "timeout": 200,
                 "card_files": {**{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP" for n in ("PORTRA400", "TRIX")},
                                **{f"OMKIT/GRAIN/{p.name}": f"resources/modules/filmlook/grain/{p.name}"
                                   for p in sorted((TREE / "resources/modules/filmlook/grain/").glob("*.GRN"))}},
                 "ini_file": "bundle:OMKIT.INI",
                 "expect": [b"grain: tile 2: CINE500.GRN 'CINE 500T', 768 x 768, mean 32, gains 1132 1575 2047",
                            b"grain: tile 9: LAB400.GRN 'LAB SCAN 400', 512 x 512, mean 32, gains 653 1089 1525",
                            b"grain: tile 3: CLASS400.GRN 'CLASSIC 400', 512 x 512, mean 32, gains 532 886 1240",
                            b"grain: the look's stills: route mask, level film, chroma 0",
                            b"FILMLOOK: grain: 11 tiles, the default CINE250.GRN", b"modules: 2 running, 0 failed"],
                 "absent": [b"left out", b"not installed", b"grain not given", b"mask test"]},
    # the tone curve of Portra 400 and of Tri-X on [111, 5029, 5375] (FILMLOOK shows no Color/Vivid or Color/Level): no
    # events of groups 1 and 2
    "filmcurve": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "filmcurve": True,
                  "timeout": 300,
                  "card_files": {f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP" for n in ("PORTRA400", "TRIX")},
                  "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on"),
                  "expect": [b"look: the user turned it on", b" fast, on", b"FILMLOOK: preset 2 'Kodak Tri-X 400'",
                             b"modules: 1 running, 0 failed"],
                  "sequence": [b"group 0 index 2 value -1", b"group 0 index 0 value -1", b"group 0 index 2 value -2",
                               b"group 0 index 0 value -2", b"group 0 index 1 value 1", b"group 0 reset",
                               b"group 0 index 0 value -1", b"look: entry 1 of 2 chosen", b"group 0 index 0 value 1"],
                  "counts": {b"look: edit group 0 reset": 1, b"look: edit group 1": 0, b"look: edit group 2": 0,
                             b"editor changes lost": 0}},
    # The Color + Level row of black-and-white presets (API 26): Ektar, Portra 400, Tri-X. On the look's item a step from a
    # colour preset to Tri-X brings row 5356 right after it at once and a step back takes it away, the cursor staying on
    # the look's item; the column is made again once a step that changes it and never on a step that does not, and the
    # item is redrawn as often as on a step without it. On the row the rear dial (sub) steps the filter, the front (main)
    # the level, a long OK takes the filter off; every filter is the preset's matrix in equal rows (the look matrix core
    # logs, against filter_rows); closed on the row and opened again, the cursor is back there. The stored cells untouched
    "filmfilter": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "filmfilter": True,
                   "timeout": 400,
                   "card_files": {f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                  for n in ("EKTAR", "PORTRA400", "TRIX")},
                   "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on"),
                   "cells": [111, 615, 616, 901, 7, 8, 59] + list(range(928, 940)) + list(range(2197, 2205)),
                   "expect": [b"FILMLOOK: filter row: on, 1 black-and-white presets", b"look: the user turned it on",
                              b"modules: 1 running, 0 failed"],
                   "sequence": [b"FILMLOOK: preset 3: filter Ye, level 2", b"FILMLOOK: preset 3: filter Or, level 2",
                                b"FILMLOOK: preset 3: filter Or, level 3", b"FILMLOOK: preset 3: filter Or, level 1",
                                b"FILMLOOK: preset 3: filter none, level 0", b"FILMLOOK: preset 3: filter GY, level 2",
                                b"FILMLOOK: preset 3: filter GY, level 3"],
                   "absent": [b"filter not applied", b"filter row not available", b"editor changes lost", b"not installed"]},
    # The favourites row (API 26; favorites = 2): Ektar, Portra 400, Tri-X. INFO on the look's item adds (the row 5354
    # comes above it at once, the column made again once, the cursor staying on the look's item), again - already; a
    # second preset - added, then full; the cursor onto the row puts the slot it shows in force (the working set Tri-X is
    # no slot: the first), both dials step the slots (in force when the dial stops), INFO removes the slot shown and puts
    # the one after it in force, the last one takes the row away with the cursor back on the look's item and the working
    # set back (Tri-X: its filter row next). The hint word of the Reset text: Add, Added, Full on the look's item (Bloom 1 on the slot's
    # preset: Add, back to 0: Added; the second slot fills the list: Added), Del on the row; what the row draws (EDP_FAV: the slot's entry, the slot, the
    # slots). INFO on the Color + Level row changes nothing (the level steps as before). Tri-X with Ye 3 added last: kept
    # for filmfavagain. The effects' programs on the card: the Bloom row in both kinds
    "filmfav": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP"],
                "filmfav": True, "timeout": 400,
                "card_files": {**FX_PROGRAMS, **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                                 for n in ("EKTAR", "PORTRA400", "TRIX")}},
                "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2"),
                "expect": [b"look: favourites row in place: 5354", b"modules: 1 running, 0 failed", b"FYE3)"],
                "sequence": [b"FILMLOOK: favourite 1 added: EKTAR.ISP (", b"FILMLOOK: already favourite 1",
                             b"FILMLOOK: preset 1: bloom 1", b"FILMLOOK: preset 1: bloom 0",
                             b"FILMLOOK: favourite 2 added: PORTRA400.ISP (",
                             b"FILMLOOK: favourites full (2), not added", b"FILMLOOK: favourite 1 in force: EKTAR.ISP",
                             b"FILMLOOK: favourite 2 in force: PORTRA400.ISP", b"FILMLOOK: favourite 1 in force: EKTAR.ISP",
                             b"FILMLOOK: favourite 1 removed, 1 left", b"FILMLOOK: favourite 1 in force: PORTRA400.ISP",
                             b"FILMLOOK: favourite 1 removed, 0 left", b"FILMLOOK: working set back: preset 3 TRIX.ISP",
                             b"FILMLOOK: preset 3 '",
                             b"FILMLOOK: preset 3: filter Ye, level 2",
                             b"FILMLOOK: preset 3: filter Ye, level 3", b"FILMLOOK: favourite 1 added: TRIX.ISP ("],
                "absent": [b"favourites not given", b"favourites not stored", b"editor changes lost", b"not installed",
                           b"favourite 2 removed"]},
    # After filmfav, the camera on again: the slot restored, the working set is it - the row shows it (its heart filled,
    # Del) and the cursor onto it puts it in force (once: the module knows the slot in force); a step with one slot equal
    # to the state loads nothing
    "filmfavagain": {"file": "good", "log": True, "sessions": ["filmfav"], "timeout": 200, "filmfavagain": True,
                     "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2"),
                     "expect": [b"FILMLOOK: favourites: 1 of 2 restored"],
                     "absent": [b"changed, removed", b"not among the presets", b"favourites not given"]},
    # A live hand on the favourites (the owner's first try on the camera, 2026-12-11): three slots added; on Tri-X the
    # curve under the Color + Level row is drawn as the curve (it was the cassette); a step then the down key at once
    # (0.1 s): the curve, not the cassette; on the row two fast steps put in force only the slot the dial stopped on; the
    # working set (Portra 400, back when the cursor left the row) edited off every slot, the cursor onto the row puts the
    # slot chosen last in force; INFO removes a slot and puts the one after it in force (in the list's middle and at its
    # end, round); one slot: the cursor onto the row puts it in force again, a step loads nothing; the last one removed -
    # no row, the look's item, the working set (Tri-X, chosen before: its filter row next). On Tri-X's Color + Level row the front dial's level at a cell's end and through "none" (review B4). A slot
    # added again and the look left on the strip: kept for filmfavstrip
    "filmfavfast": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"],
                    "filmfavfast": True, "timeout": 400,
                    "card_files": {f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                   for n in ("EKTAR", "PORTRA400", "TRIX")},
                    "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 5"),
                    "expect": [b"look: favourites row in place: 5354", b"modules: 1 running, 0 failed"],
                    "sequence": [b"FILMLOOK: favourite 1 added: EKTAR.ISP", b"FILMLOOK: favourite 2 added: PORTRA400.ISP",
                                 b"FILMLOOK: favourite 3 added: TRIX.ISP", b"FILMLOOK: favourite 2 in force: PORTRA400.ISP",
                                 b"FILMLOOK: favourite 1 in force: EKTAR.ISP",
                                 b"FILMLOOK: working set back: preset 2 PORTRA400.ISP",
                                 b"FILMLOOK: favourite 1 in force: EKTAR.ISP", b"FILMLOOK: favourite 1 removed, 2 left",
                                 b"FILMLOOK: favourite 1 in force: PORTRA400.ISP", b"FILMLOOK: favourite 2 in force: TRIX.ISP",
                                 b"FILMLOOK: favourite 2 removed, 1 left", b"FILMLOOK: favourite 1 in force: PORTRA400.ISP",
                                 b"FILMLOOK: working set back: preset 2 PORTRA400.ISP",
                                 b"FILMLOOK: favourite 1 in force: PORTRA400.ISP", b"FILMLOOK: favourite 1 removed, 0 left",
                                 b"FILMLOOK: working set back: preset 3 TRIX.ISP",
                                 b"FILMLOOK: preset 3 '", b"FILMLOOK: preset 3: filter Ye, level 2",
                                 b"FILMLOOK: preset 3: filter Ye, level 3", b"FILMLOOK: preset 3: filter Or, level 3",
                                 b"FILMLOOK: preset 3: filter Or, level 1", b"FILMLOOK: preset 3: filter Ye, level 1",
                                 b"FILMLOOK: preset 3: filter Ye, level 3", b"FILMLOOK: preset 3: filter none, level 0",
                                 b"FILMLOOK: preset 3: filter Ye, level 2", b"FILMLOOK: favourite 1 added: TRIX.ISP",
                                 b"look: the user turned it off"],
                    "counts": {b"favourite 3 in force": 0, b"favourite 2 in force": 2},
                    "absent": [b"favourites not given", b"favourites not stored", b"editor changes lost", b"not installed"]},
    # After filmfavfast (a slot kept, the look left): the camera on, the strip's step onto the look - the first in this
    # power session, before the module's first values - and down: the favourites row is there at once (review B1)
    "filmfavstrip": {"file": "good", "log": True, "sessions": ["filmfavfast"], "timeout": 200, "filmfavstrip": True,
                     "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 5"),
                     "expect": [b"FILMLOOK: favourites: 1 of 5 restored", b"look: the user turned it on"],
                     "absent": [b"favourites not given", b"changed, removed"]},
    # The hints by their one path (editor.c drv_hint_show): what the widget in the place of "Reset OK Hold" draws on each
    # move - Add, Added after INFO, Added again when the second slot fills the list (favorites = 2), Full on a preset
    # no slot has, Del on the row; the curve and the Bloom row: none at their reset values (no other item's hint left),
    # the camera's Reset when edited (on the row put, not drawn: see the check). One picture place for all
    "filmhint": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP"],
                 "filmhint": True, "timeout": 400,
                 "card_files": {**FX_PROGRAMS, **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                                  for n in ("EKTAR", "PORTRA400", "TRIX")}},
                 "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2"),
                 "expect": [b"look: favourites row in place: 5354", b"modules: 1 running, 0 failed", HINTS_CAMERA],
                 "sequence": [b"FILMLOOK: favourite 1 added: EKTAR.ISP (", b"FILMLOOK: favourite 2 added: PORTRA400.ISP (",
                              b"FILMLOOK: preset 1: bloom 1"],
                 "absent": [b"favourites full", b"not installed", b"hints from the module's pictures"]},
    # The hints' fallback: the INFO key icon's entry in the firmware's icon table made one 130 columns wide (another
    # icon's, before core starts): the four hints are the module's own pictures, by the same one path
    "filmhintfb": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP"],
                   "filmhint": True, "timeout": 400, "pre_write": [(ICON_INFO_SLOT, ICON_WIDE)],
                   "card_files": {**FX_PROGRAMS, **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                                    for n in ("EKTAR", "PORTRA400", "TRIX")}},
                   "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2"),
                   "expect": [b"look: favourites row in place: 5354", b"modules: 1 running, 0 failed",
                              b"look: hints from the module's pictures, the camera's font not used: the INFO key icon"],
                   "absent": [b"hints in the camera's font", b"not installed"]},
    # The frame with every hint of ours even with the touch panel off (425 = 0); the camera's Color Creator by its own
    # rule (no frame at 425 = 0, the frame at 1)
    "filmframe": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP"],
                  "filmframe": True, "timeout": 300,
                  "card_files": {**FX_PROGRAMS, **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                                   for n in ("EKTAR", "PORTRA400", "TRIX")}},
                  "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2"),
                  "expect": [b"modules: 1 running, 0 failed", HINTS_CAMERA], "absent": [b"not installed"]},
    # A touch on the hint of the look's item (the camera's Reset button there; core leaves touches to the firmware):
    # nothing written, the item and the entry as before
    "filmtouch": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP"],
                  "filmtouch": True, "timeout": 300,
                  "card_files": {**FX_PROGRAMS, **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                                   for n in ("EKTAR", "PORTRA400", "TRIX")}},
                  "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2"),
                  "expect": [b"modules: 1 running, 0 failed", b"look: the user turned it on"], "absent": [b"not installed"]},
    # The screen after INFO with no other key or dial (the owner's camera, 2026-12-11: the row came, went and changed
    # only with the next move): the first slot added on the look's item - the column with the favourites row redrawn at
    # once, its heart filled (1 / 1) and Added; on the row, slot 2 of 2 removed - the row redrawn with the next slot
    # (round: slot 1, Ektar) in force; the last removed - the column without the row, the cursor and the redraw on the
    # look's item, the working set (Portra 400). What each window drew: the items' redraws and the widgets
    "filmfavdraw": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"],
                    "filmfavdraw": True, "timeout": 300,
                    "card_files": {f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                   for n in ("EKTAR", "PORTRA400", "TRIX")},
                    "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 5"),
                    "expect": [b"look: favourites row in place: 5354", b"modules: 1 running, 0 failed"],
                    "sequence": [b"FILMLOOK: favourite 1 added: EKTAR.ISP", b"FILMLOOK: favourite 2 added: PORTRA400.ISP",
                                 b"FILMLOOK: favourite 2 in force: PORTRA400.ISP",
                                 b"FILMLOOK: favourite 2 removed, 1 left", b"FILMLOOK: favourite 1 in force: EKTAR.ISP",
                                 b"FILMLOOK: favourite 1 removed, 0 left",
                                 b"FILMLOOK: working set back: preset 2 PORTRA400.ISP", b"FILMLOOK: preset 2 '"],
                    "absent": [b"favourites not given", b"favourites not stored", b"editor changes lost", b"not installed"]},
    # A slot is an overlay (the owner's case, 2026-12-14): Portra 400 with Bloom 1 added (slot 1), then Portra's own
    # Bloom 2; the working set Tri-X with Ye 2 and Hi +1. The cursor onto the row: slot 1 in force - the look's item shows
    # Portra, its Bloom 1, no Color + Level row (Portra is colour); down to the look's item: Tri-X with its own values
    # back (Add; its Color + Level row next: Ye 2); a step to Portra: its own Bloom 2 kept through the visit (Add, not
    # Added). Tri-X again, onto the row and the screen closed there: the slot stays in force - the last EXIF text given
    # (a debug build logs it) is the slot's, the pictures get it; kept for filmfavboot
    "filmfavover": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP"],
                    "filmfavover": True, "timeout": 400,
                    "card_files": {**FX_PROGRAMS, **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                                     for n in ("EKTAR", "PORTRA400", "TRIX")}},
                    "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 5",
                               "exif = on"),
                    "expect": [b"look: favourites row in place: 5354", b"modules: 1 running, 0 failed"],
                    "sequence": [b"FILMLOOK: preset 2: bloom 1", b"FILMLOOK: favourite 1 added: PORTRA400.ISP (B1)",
                                 b"FILMLOOK: preset 2: bloom 2", b"FILMLOOK: preset 3: filter Ye, level 2",
                                 b"FILMLOOK: favourite 1 in force: PORTRA400.ISP",
                                 b"FILMLOOK: preset 2 'Kodak Portra 400' (PORTRA400.ISP",
                                 b"FILMLOOK: working set back: preset 3 TRIX.ISP", b"FILMLOOK: preset 3 '",
                                 b"FILMLOOK: preset 2 'Kodak Portra 400' (PORTRA400.ISP", b"FILMLOOK: preset 3 '",
                                 b"FILMLOOK: favourite 1 in force: PORTRA400.ISP"],
                    "counts": {b"FILMLOOK: preset 2: bloom": 2, b"FILMLOOK: preset 3: filter Ye": 1,
                               b"FILMLOOK: working set back": 1, b"a favourite's edits": 2},
                    "absent": [b"favourites not given", b"favourites not stored", b"editor changes lost", b"not installed",
                               b"in force not stored"]},
    # After filmfavover (the camera off with the cursor on the row): the slot in force from the start - its preset's tables
    # before the presets are read, the module's first slots to core with it in force; the working set Tri-X kept. The
    # emulator opens the screen on the strip (it keeps no settings of this body): the screen opened off the row - Tri-X
    # back; down onto the row - the slot in force again; down to the look's item - Tri-X back
    "filmfavboot": {"file": "good", "log": True, "sessions": ["filmfavover"], "timeout": 200, "filmfavboot": True,
                    "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 5",
                               "exif = on"),
                    "expect": [b"FILMLOOK: favourites: 1 of 5 restored",
                               b"FILMLOOK: favourite 1 in force: PORTRA400.ISP (the cursor on its row at power-off)",
                               b"look: favourites 1 of 5, last 1, match 1, in force 1"],
                    "sequence": [b"FILMLOOK: PORTRA400.ISP (CRC ", b"its tables are on, before the presets are read",
                                 b"FILMLOOK: look restored, preset 3 'Kodak Tri-X",
                                 b"FILMLOOK: preset 2 'Kodak Portra 400' (PORTRA400.ISP",
                                 b"FILMLOOK: working set back: preset 3 TRIX.ISP",
                                 b"FILMLOOK: favourite 1 in force: PORTRA400.ISP",
                                 b"FILMLOOK: working set back: preset 3 TRIX.ISP"],
                    "absent": [b"favourites not given", b"not among the slots"]},
    # The cursor passing over the favourites row (the owner, 2026-12-22: a slot is loaded when the cursor has stayed 0.3 s):
    # Ektar with Bloom 1 is slot 1, the working set Ektar with Bloom 0. From the look's item up over the row to the strip
    # and down again, 0.12 s a row: nothing in force, nothing brought back, and the Bloom row has the working set's 0 again
    # (the row showed the slot's 1): a step gives 1, not 2. Portra 400 is slot 2 and the working set: onto the row, a step
    # away and back within the 0.3 s - its slot is loaded all the same; a step - slot 1. Then up to the
    # strip and at once a step off the look: the working set is the state when the look is back (Portra 400's own tables)
    "filmfavpass": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP"],
                    "filmfavpass": True, "timeout": 300,
                    "card_files": {**FX_PROGRAMS, **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                                     for n in ("EKTAR", "PORTRA400", "TRIX")}},
                    "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 5"),
                    "expect": [b"look: favourites row in place: 5354", b"modules: 1 running, 0 failed"],
                    "sequence": [b"FILMLOOK: preset 1: bloom 1", b"FILMLOOK: favourite 1 added: EKTAR.ISP (B1)",
                                 b"FILMLOOK: preset 1: bloom 0", b"FILMLOOK: preset 1: bloom 1",
                                 b"FILMLOOK: favourite 2 added: PORTRA400.ISP",
                                 b"FILMLOOK: favourite 2 in force: PORTRA400.ISP", b"FILMLOOK: favourite 1 in force: EKTAR.ISP",
                                 b"FILMLOOK: working set back: preset 2 PORTRA400.ISP", b"look: the user turned it off",
                                 b"FILMLOOK: look on, preset 2 of 3"],
                    "counts": {b"FILMLOOK: favourite 1 in force": 1, b"FILMLOOK: favourite 2 in force": 1,
                               b"a favourite's edits": 1,
                               b"FILMLOOK: preset 1: bloom": 3, b"FILMLOOK: working set back": 1,
                               b"look: the user turned it off": 1},
                    "absent": [b"bloom 2", b"favourites not given", b"favourites not stored", b"editor changes lost",
                               b"not installed"]},
    # The captions under the cassettes (the owner's design, 2026-12-14): the lens in a slot's summary by its type's code
    # from core - soft "So" (sieve, in core's table but not on this card, shares its first letter); Ektar not edited
    # takes lens_default soft 2, added (INFO): the summary "LSo2". What the look's item and the row draw: the entry, the
    # slot, the summary's words (the drawing itself: font5 at 2, the row on two lines - the renderer's stand)
    "filmfavlens": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"},
                    "dirs": ["OMKIT/FILMLOOK", "OMKIT/DSP", "OMKIT/LENS"], "filmfavlens": True, "timeout": 300, "safe": True,
                    "card_files": {**FX_PROGRAMS, "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
                                   "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
                                   **{f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                      for n in ("EKTAR", "PORTRA400", "TRIX")}},
                    "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2",
                               "lens_default = soft,2"),
                    "expect": [b"look: favourites row in place: 5354", b"modules: 1 running, 0 failed",
                               b"FILMLOOK: lens: 2 types (the first monocle), a preset not edited: soft"],
                    "sequence": [b"FILMLOOK: favourite 1 added: EKTAR.ISP (LSo2)",
                                 b"FILMLOOK: favourite 1 in force: EKTAR.ISP"],
                    "absent": [b"favourites not given", b"no codes from core", b"not installed"]},
    # The slot's preset file replaced (another CRC): the slot removed at the start, no row
    "filmfavcrc": {"file": "good", "log": True, "sessions": ["filmfav"], "timeout": 150,
                   "card_files": {"OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/HP5SC.ISP"},
                   "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2"),
                   "expect": [b"FILMLOOK: favourite 1: TRIX.ISP changed, removed"],
                   "absent": [b"favourites not given", b"1 of 2 restored"]},
    # The test scenario's ui script (debug build): a step ui:UIT walks the picture mode screen by the keys' and dials' own
    # paths (drv_key: the key API; drv_dial: the dial's counters' writer, as the PC command interpreter) - the slot, the
    # look's item, Tri-X, its Color + Level row (Ye 2), INFO on the look's item (a favourite added, the row above it) -
    # each move checked by the script's own expectations (the item under the cursor, the entry), the scenario done
    "uiscript": {"kinds": ["debug"], "file": "good", "log": True, "modules": {"FILMLOOK": "good"},
                 "dirs": ["OMKIT/FILMLOOK", "OMKIT/UI"], "timeout": 300, "wait_ms": 75000,
                 "card_files": {f"OMKIT/FILMLOOK/{n}.ISP": f"resources/modules/filmlook/presets/{n}.ISP"
                                for n in ("EKTAR", "PORTRA400", "TRIX")},
                 "card_bytes": {"OMKIT/UI/UIT.TXT": UIT_SCRIPT},
                 "ini": ini("[core]", "log_level = debug", "[shoot]", "run = boot", "steps = ui:UIT", "start_delay = 1000",
                            "[modules]", "FILMLOOK = on", "[FILMLOOK]", "favorites = 2"),
                 "sequence": [b"shoot: ui UIT: 20 actions, 0 pictures", b"shoot: step 1: ui script UIT",
                              b"shoot: ui UIT:1 press ok down (0)", b"shoot: ui UIT:6 expect item 5029: ok",
                              b"shoot: ui UIT:7 expect entry 1: ok", b"shoot: ui UIT:10 expect entry 3: ok",
                              b"shoot: ui UIT:12 expect item 5356: ok", b"FILMLOOK: preset 3: filter Ye, level 2",
                              b"shoot: ui UIT:15 expect item 5029: ok", b"shoot: ui UIT:16 press info down (0)",
                              b"FILMLOOK: favourite 1 added: TRIX.ISP (", b"shoot: ui UIT:17 peek 0x610c1868 = ",
                              b"shoot: ui UIT:18 find item 5354: after 1 presses", b"shoot: ui UIT:19 fav: item 5354",
                              b"shoot: ui UIT: done", b"shoot: done: 0 of 0 pictures made"],
                 "absent": [b", wanted ", b"not taken", b"not understood", b"the dial not there"]},
    # The ui script's screens (debug build): a step ui:UIP presses the playback button to the playback and back, the GUI's
    # screen (drv_gui_state) in each log line, expected, and awaited after the way back
    "uiplay": {"kinds": ["debug"], "file": "good", "log": True, "dirs": ["OMKIT/UI"], "timeout": 200, "wait_ms": 30000,
               "card_bytes": {"OMKIT/UI/UIP.TXT": UIP_SCRIPT},
               "ini": ini("[core]", "log_level = debug", "[shoot]", "run = boot", "steps = ui:UIP", "start_delay = 1000"),
               "sequence": [b"shoot: ui UIP: 8 actions, 0 pictures", b"shoot: ui UIP:1 shoot: item ",
                            b"shoot: ui UIP:2 expect gui 0x0108: ok", b"shoot: ui UIP:3 press play down (0)",
                            b"shoot: ui UIP:4 play: item ", b"shoot: ui UIP:5 expect gui 0x0505: ok",
                            b"shoot: ui UIP:7 await gui 0x0104: after ", b"shoot: ui UIP:8 back: item ",
                            b"shoot: ui UIP: done"],
               "absent": [b", wanted ", b"not taken", b"not understood"]},
    # The memory the effects in RAW lease from the camera, with the spare memory left alone ([debug] spare = off)
    "fxleasecard": {
        "file": "good",
        "log": True,
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_probe = read", "fx_before = on", "fx_idle_ms = 1000",
                   "fx_lease = 1M", "spare = off"),
        "expect": [
            b"memory: spare memory left alone for this run ([debug] spare = off)",
            b"memory: W1 (3387392 bytes) left alone for this run: [debug] spare = off",
            b"fx: lease probe: 1048576 bytes of the image work heap",
            b"fx: idle ",
        ],
        "absent": [
            b"unknown",
            b"not taken",
            b"spare memory for the image engine",
            b"memory: W1 (3387392 bytes) left alone for this run: a range kept out (a probe's)",
        ],
        "kinds": ["debug"],
    },
    # The phase raw: the lease alone
    "fxrawlease": {
        "file": "good",
        "log": True,
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = lease", "fx_hold = 1M", "spare = off"),
        "expect": [
            b"fx: raw phase (debug): a lease alone of 1048576 bytes, held from the step before the first development to the step after the last",
        ],
        "absent": [b"unknown", b"not set up", b"fx: read only probe"],
        "kinds": ["debug"],
    },
    # The phase raw: its setup - the lease, the copy and mark with the engine's program from the card, the plain
    # route; the emulator makes no still with these steps (the host tests check their plain parts)
    "fxrawmark": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP"],
        "card_files": {"OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP"},
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = mark", "fx_dump = 1", "fx_plain = on",
                   "spare = off"),
        "expect": [
            b"dsp: FXC.DSP kept: program",
            b"fx: raw phase (debug): copy and mark, input swapped",
            b"dump 1 stills; the plain route",
        ],
        "absent": [b"unknown", b"not set up", b"NO PROGRAM", b"not loaded", b"fx: read only probe"],
        "safe": True,
        "kinds": ["debug"],
    },
    # The phase raw: the cells of the copy
    "fxrawcells": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP"],
        "card_files": {"OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP"},
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = cells", "fx_dump = 1", "spare = off"),
        "expect": [
            b"dsp: FXK.DSP kept: program",
            b"fx: raw phase (debug): cells (the source alone, no copy, no swap), 486 rows of cells a request; dump 1 stills",
        ],
        "absent": [b"unknown", b"not set up", b"NO PROGRAM", b"not loaded"],
        "safe": True,
        "kinds": ["debug"],
    },
    # The phase raw turned off
    "fxrawoff": {
        "file": "good",
        "log": True,
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = copy", "fx_probe = read"),
        "expect": [b"fx: fx_raw off (fx_probe or mem_probe on: the same crumbs and step)"],
        "absent": [b"fx: raw phase"],
        "kinds": ["debug"],
    },
    # Bloom and Halation on the image engine: the programs from the card, the layers' settings from the look; the
    # emulator makes no still, so only the setup is checked
    "fxraweffects": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off"),
        "expect": [
            b"dsp: FXK.DSP kept: program",
            b"dsp: FXC.DSP kept: program",
            b"dsp: FXM.DSP kept: program",
            b"dsp: FXD.DSP kept: program",
            b"dsp: FXG.DSP kept: program",
            b"dsp: FXU.DSP kept: program",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: Bloom: threshold ",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"fx: read only probe",
            b"no memory for the dump",
            b"not numbers",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # Halation's program (FXP.DSP) loaded with the others
    "fxrawhalation": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off"),
        "expect": [
            b"dsp: FXK.DSP kept: program",
            b"dsp: FXC.DSP kept: program",
            b"dsp: FXM.DSP kept: program",
            b"dsp: FXD.DSP kept: program",
            b"dsp: FXG.DSP kept: program",
            b"dsp: FXU.DSP kept: program",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: Bloom: threshold ",
            b"fx: Halation II: threshold 600",
            b"dsp: FXP.DSP kept: program",
            b"its source the frame's red before the lens",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"fx: read only probe",
            b"no memory for the dump",
            b"not numbers",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # Halation without its program (FXP.DSP): no Halation, said once
    "fxrawnohalation": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off"),
        "expect": [
            b"dsp: FXK.DSP kept: program",
            b"dsp: FXC.DSP kept: program",
            b"dsp: FXM.DSP kept: program",
            b"dsp: FXD.DSP kept: program",
            b"dsp: FXG.DSP kept: program",
            b"dsp: FXU.DSP kept: program",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: Bloom: threshold ",
            b"fx: Halation II - NO PROGRAM (FXP.DSP): no Halation",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"fx: read only probe",
            b"no memory for the dump",
            b"not numbers",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # Settings of an older Halation in OMKIT.INI: unknown keys, Halation as it is now
    "fxoldhalationkeys": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_halation_model = v3",
                   "fx_halation = 600, 256, 8, 500, 700, 1000, 350, 150", "fx_dump = 1", "spare = off"),
        "expect": [
            b"dsp: FXK.DSP kept: program",
            b"dsp: FXC.DSP kept: program",
            b"dsp: FXM.DSP kept: program",
            b"dsp: FXD.DSP kept: program",
            b"dsp: FXG.DSP kept: program",
            b"dsp: FXU.DSP kept: program",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: Bloom: threshold ",
            b"fx: Halation II: threshold 600",
            b"config: [debug] fx_halation_model unknown",
            b"config: [debug] fx_halation unknown",
        ],
        "absent": [
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"fx: read only probe",
            b"no memory for the dump",
            b"not numbers",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # The lens on the mosaic ([debug] fx_lens): the lens programs and tables from the card, the variant forced by
    # fx_lens_set; the setup is checked (no still in the emulator)
    "fxrawlens": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off",
                   "fx_lens = on", "fx_lens_set = monocle,1"),
        "expect": [
            b"dsp: FXW.DSP kept: program",
            b"dsp: FXH.DSP kept: program",
            b"dsp: FXL.DSP kept: program",
            b"lens: monocle: 4 of 4 variants on the mosaic (records of mode raw, 'monocle')",
            b"lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')",
            b"fx: the lens on the mosaic (debug): kernel and layer, 8 variants; every still: fx_lens_set",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: lens monocle f/5.6 on the stills (the phase raw)",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"refused",
            b"not numbers",
            b"lens: no optics layer",
            b"not offered",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # No lens table with records of mode raw: the phase without the lens, said once
    "fxrawlensnone": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "spare = off", "fx_lens = on"),
        "expect": [
            b"fx: no lens table with records of mode raw in OMKIT\\LENS: no lens",
            b"fx: raw phase (debug): Bloom and Halation on the engine",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"dsp: FXW.DSP",
            b"the lens on the mosaic (debug)",
            b"NO PROGRAM",
            b"not set up",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # The lens without FXB.DSP
    "lensnofxb": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off",
                   "fx_lens = on", "fx_lens_set = monocle,1"),
        "expect": [
            b"dsp: FXW.DSP kept: program",
            b"dsp: FXH.DSP kept: program",
            b"dsp: FXL.DSP kept: program",
            b"lens: monocle: 4 of 4 variants on the mosaic (records of mode raw, 'monocle')",
            b"lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: lens monocle f/5.6 on the stills (the phase raw)",
            b"fx: the lens on the mosaic (debug): kernel and layer, 8 variants",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"refused",
            b"not numbers",
            b"lens: no optics layer",
            b"not offered",
            b"FXB",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # The lens with FXB.DSP
    "lensfxb": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off",
                   "fx_lens = on", "fx_lens_set = monocle,1"),
        "expect": [
            b"dsp: FXW.DSP kept: program",
            b"dsp: FXH.DSP kept: program",
            b"dsp: FXL.DSP kept: program",
            b"lens: monocle: 4 of 4 variants on the mosaic (records of mode raw, 'monocle')",
            b"lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"dsp: FXB.DSP kept: program",
            b"fx: lens monocle f/5.6 on the stills (the phase raw)",
            b"fx: the lens on the mosaic (debug): kernel and layer, 8 variants",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"refused",
            b"not numbers",
            b"lens: no optics layer",
            b"not offered",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # All the lens tables; the pinhole's variant 1
    "lenspinhole1": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off",
                   "fx_lens = on", "fx_lens_set = pinhole,1"),
        "expect": [
            b"dsp: FXW.DSP kept: program",
            b"dsp: FXH.DSP kept: program",
            b"dsp: FXL.DSP kept: program",
            b"lens: monocle: 4 of 4 variants on the mosaic (records of mode raw, 'monocle')",
            b"lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: the lens on the mosaic (debug): kernel and layer, 24 variants; every still: fx_lens_set",
            b"lens: soft: 4 of 4 variants on the mosaic",
            b"lens: pinhole: 4 of 4 variants on the mosaic",
            b"lens: zone plate: 4 of 4 variants on the mosaic",
            b"lens: sieve: 4 of 4 variants on the mosaic",
            b"dsp: FXB.DSP kept: program",
            b"fx: lens pinhole 0.3 mm on the stills (the phase raw)",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"refused",
            b"not numbers",
            b"lens: no optics layer",
            b"not offered",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # All the lens tables; the pinhole's variant 2
    "lenspinhole2": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off",
                   "fx_lens = on", "fx_lens_set = pinhole,2"),
        "expect": [
            b"dsp: FXW.DSP kept: program",
            b"dsp: FXH.DSP kept: program",
            b"dsp: FXL.DSP kept: program",
            b"lens: monocle: 4 of 4 variants on the mosaic (records of mode raw, 'monocle')",
            b"lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: the lens on the mosaic (debug): kernel and layer, 24 variants; every still: fx_lens_set",
            b"lens: soft: 4 of 4 variants on the mosaic",
            b"lens: pinhole: 4 of 4 variants on the mosaic",
            b"lens: zone plate: 4 of 4 variants on the mosaic",
            b"lens: sieve: 4 of 4 variants on the mosaic",
            b"dsp: FXB.DSP kept: program",
            b"fx: lens pinhole 0.2 mm on the stills (the phase raw)",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"refused",
            b"not numbers",
            b"lens: no optics layer",
            b"not offered",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # All the lens tables; the pinhole's variant 4
    "lenspinhole4": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off",
                   "fx_lens = on", "fx_lens_set = pinhole,4"),
        "expect": [
            b"dsp: FXW.DSP kept: program",
            b"dsp: FXH.DSP kept: program",
            b"dsp: FXL.DSP kept: program",
            b"lens: monocle: 4 of 4 variants on the mosaic (records of mode raw, 'monocle')",
            b"lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: the lens on the mosaic (debug): kernel and layer, 24 variants; every still: fx_lens_set",
            b"lens: soft: 4 of 4 variants on the mosaic",
            b"lens: pinhole: 4 of 4 variants on the mosaic",
            b"lens: zone plate: 4 of 4 variants on the mosaic",
            b"lens: sieve: 4 of 4 variants on the mosaic",
            b"dsp: FXB.DSP kept: program",
            b"fx: lens pinhole 0.5 mm on the stills (the phase raw)",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"refused",
            b"not numbers",
            b"lens: no optics layer",
            b"not offered",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # All the lens tables; the zone plate's variant 3
    "lenszoneplate3": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off",
                   "fx_lens = on", "fx_lens_set = zone plate,3"),
        "expect": [
            b"dsp: FXW.DSP kept: program",
            b"dsp: FXH.DSP kept: program",
            b"dsp: FXL.DSP kept: program",
            b"lens: monocle: 4 of 4 variants on the mosaic (records of mode raw, 'monocle')",
            b"lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"fx: the lens on the mosaic (debug): kernel and layer, 24 variants; every still: fx_lens_set",
            b"lens: soft: 4 of 4 variants on the mosaic",
            b"lens: pinhole: 4 of 4 variants on the mosaic",
            b"lens: zone plate: 4 of 4 variants on the mosaic",
            b"lens: sieve: 4 of 4 variants on the mosaic",
            b"dsp: FXB.DSP kept: program",
            b"fx: lens zone plate f/53 on the stills (the phase raw)",
            b"fx: Halation II: threshold 600",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"refused",
            b"not numbers",
            b"lens: no optics layer",
            b"not offered",
            b"fx: Halation: threshold ",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # fx_lens_set names a lens whose table is not on the card: the set is read, every still's lens refused
    "lensabsent": {
        "file": "good",
        "log": True,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
        },
        "ini": ini("[core]", "log_level = debug", "[debug]", "fx_raw = effects", "fx_dump = 1", "spare = off",
                   "fx_lens = on", "fx_lens_set = pinhole,1"),
        "expect": [
            b"dsp: FXW.DSP kept: program",
            b"dsp: FXH.DSP kept: program",
            b"dsp: FXL.DSP kept: program",
            b"lens: monocle: 4 of 4 variants on the mosaic (records of mode raw, 'monocle')",
            b"lens: kolosov: 4 of 4 variants on the mosaic (records of mode raw, 'kolosov')",
            b"fx: raw phase (debug): Bloom and Halation on the engine, the look's strengths; the plain route for the stills without grain; dump 1 stills",
            b"lens: soft: 4 of 4 variants on the mosaic",
            b"lens: zone plate: 4 of 4 variants on the mosaic",
            b"lens: sieve: 4 of 4 variants on the mosaic",
            b"dsp: FXB.DSP kept: program",
            b"fx: Halation II: threshold 600",
            b"fx: fx_lens_set = pinhole,1: not on the card (no such table or variant in OMKIT\\LENS): every still's lens refused",
            b"fx: lens not on the card (its table in OMKIT\\LENS): the stills without it, refused",
            b"fx: the lens on the mosaic (debug): kernel and layer, 20 variants; every still: fx_lens_set",
        ],
        "absent": [
            b"unknown",
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"not numbers",
            b"lens: no optics layer",
            b"not offered",
            b"fx: Halation: threshold ",
            b"not a type and variant read",
            b"fx: lens pinhole",
        ],
        "safe": True,
        "kinds": ["debug"],
    },
    # The effects in RAW as a release ships them: the programs and the lens tables of the bundle
    "fx": {
        "file": "good",
        "log": True,
        "timeout": 300,
        "modules": {"FILMLOOK": "good"},
        "dirs": ["OMKIT/DSP", "OMKIT/LENS", "OMKIT/FILMLOOK"],
        "card_files": {
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
        },
        "ini": ini("[core]", "log_level = info", "[modules]", "FILMLOOK = on"),
        "expect": [b"fx: effects in RAW: Bloom, Halation, lens on (", b"fx: lens none"],
        "absent": [
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"unknown",
            b"fx_",
            b"(debug)",
            b"crumb",
            b"no lens table",
            b"effects in RAW off",
        ],
        "safe": True,
        "kinds": ["release"],
    },
    # The programs without the lens tables: no lens
    "fxnolens": {
        "file": "good",
        "log": True,
        "timeout": 300,
        "modules": {"FILMLOOK": "good"},
        "dirs": ["OMKIT/DSP", "OMKIT/FILMLOOK"],
        "card_files": {
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
        },
        "ini": ini("[core]", "log_level = info", "[modules]", "FILMLOOK = on"),
        "expect": [
            b"fx: effects in RAW: Bloom, Halation, lens none (0 variants)",
            b"fx: no lens table with records of mode raw in OMKIT\\LENS: no lens",
        ],
        "absent": [b"not set up", b"NO PROGRAM", b"not loaded", b"effects in RAW off"],
        "safe": True,
        "kinds": ["release"],
    },
    # The lens tables without the programs: the effects in RAW off, said once
    "fxnoprog": {
        "file": "good",
        "log": True,
        "timeout": 300,
        "modules": {"FILMLOOK": "good"},
        "dirs": ["OMKIT/LENS", "OMKIT/FILMLOOK"],
        "card_files": {
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
        },
        "ini": ini("[core]", "log_level = info", "[modules]", "FILMLOOK = on"),
        "expect": [b"fx: effects in RAW off: their programs (OMKIT\\DSP) not on the card or not loaded"],
        "absent": [b"fx: effects in RAW: ", b"not set up", b".DSP: not on the card", b"not loaded ("],
        "counts": {b"fx: effects in RAW off: their programs (OMKIT\\DSP) not on the card or not loaded": 1},
        "safe": True,
        "kinds": ["release"],
    },
    # [optics] effects = off: nothing of the phase
    "fxoff": {
        "file": "good",
        "log": True,
        "timeout": 300,
        "dirs": ["OMKIT/DSP", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
        },
        "ini": ini("[core]", "log_level = info", "[optics]", "effects = off"),
        "expect": [],
        "absent": [b"fx: ", b"dsp: ", b"keys of the optics layer"],
        "safe": True,
        "kinds": ["release"],
    },
    # [optics] lens = off: Bloom and Halation without the lens
    "fxlensoff": {
        "file": "good",
        "log": True,
        "timeout": 300,
        "modules": {"FILMLOOK": "good"},
        "dirs": ["OMKIT/DSP", "OMKIT/LENS", "OMKIT/FILMLOOK"],
        "card_files": {
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
        },
        "ini": ini("[core]", "log_level = info", "[modules]", "FILMLOOK = on", "[optics]", "lens = off"),
        "expect": [b"fx: effects in RAW: Bloom, Halation, lens none (0 variants)", b"FILMLOOK: lens: no lens types from core"],
        "absent": [
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"unknown",
            b"fx_",
            b"(debug)",
            b"crumb",
            b"no lens table",
            b"variants on the mosaic",
            b"effects in RAW off",
        ],
        "safe": True,
        "kinds": ["release"],
    },
    # Keys of the optics layer of older versions: one line, the effects in RAW as usual
    "fxoldkeys": {
        "file": "good",
        "log": True,
        "timeout": 300,
        "modules": {"FILMLOOK": "good"},
        "dirs": ["OMKIT/DSP", "OMKIT/LENS", "OMKIT/FILMLOOK"],
        "card_files": {
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
        },
        "ini": ini("[core]", "log_level = info", "[modules]", "FILMLOOK = on", "[optics]", "layer = off", "bloom_gain = 3", "[optics.A]",
                   "bloom_sigma = 4"),
        "expect": [
            b"config: 3 keys of the optics layer are no longer read (the first: [optics] layer); [optics] has effects and lens alone",
            b"fx: effects in RAW: Bloom, Halation, lens on (",
        ],
        "counts": {
            b"config: 3 keys of the optics layer are no longer read (the first: [optics] layer); [optics] has effects and lens alone": 1,
        },
        "absent": [
            b"not set up",
            b"NO PROGRAM",
            b"not loaded",
            b"unknown",
            b"fx_",
            b"(debug)",
            b"crumb",
            b"effects in RAW off",
        ],
        "safe": True,
        "kinds": ["release"],
    },
    # The whole card (both modules, all presets, the grain tiles, the programs and lens tables): enough memory
    "fxfullcard": {
        "file": "good",
        "log": True,
        "timeout": 500,
        "modules": {"CREATPRF": "good", "FILMLOOK": "good"},
        "dirs": ["OMKIT/CREATPRF", "OMKIT/DSP", "OMKIT/FILMLOOK", "OMKIT/GRAIN", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/GRAIN/CINE250.GRN": "bundle:GRAIN/CINE250.GRN",
            "OMKIT/GRAIN/CINE500.GRN": "bundle:GRAIN/CINE500.GRN",
            "OMKIT/GRAIN/CLASS400.GRN": "bundle:GRAIN/CLASS400.GRN",
            "OMKIT/GRAIN/CLOUD200.GRN": "bundle:GRAIN/CLOUD200.GRN",
            "OMKIT/GRAIN/COLOR400.GRN": "bundle:GRAIN/COLOR400.GRN",
            "OMKIT/GRAIN/DYE160.GRN": "bundle:GRAIN/DYE160.GRN",
            "OMKIT/GRAIN/FINE100.GRN": "bundle:GRAIN/FINE100.GRN",
            "OMKIT/GRAIN/HALF400.GRN": "bundle:GRAIN/HALF400.GRN",
            "OMKIT/GRAIN/LAB400.GRN": "bundle:GRAIN/LAB400.GRN",
            "OMKIT/GRAIN/PUSH1600.GRN": "bundle:GRAIN/PUSH1600.GRN",
            "OMKIT/GRAIN/TAB400.GRN": "bundle:GRAIN/TAB400.GRN",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
            "OMKIT/FILMLOOK/AEROCLR.ISP": "resources/modules/filmlook/presets/AEROCLR.ISP",
            "OMKIT/FILMLOOK/C200.ISP": "resources/modules/filmlook/presets/C200.ISP",
            "OMKIT/FILMLOOK/CPLUS2SC.ISP": "resources/modules/filmlook/presets/CPLUS2SC.ISP",
            "OMKIT/FILMLOOK/E100DAY.ISP": "resources/modules/filmlook/presets/E100DAY.ISP",
            "OMKIT/FILMLOOK/E100NIGHT.ISP": "resources/modules/filmlook/presets/E100NIGHT.ISP",
            "OMKIT/FILMLOOK/EKTAR.ISP": "resources/modules/filmlook/presets/EKTAR.ISP",
            "OMKIT/FILMLOOK/ETERNA.ISP": "resources/modules/filmlook/presets/ETERNA.ISP",
            "OMKIT/FILMLOOK/GOLD.ISP": "resources/modules/filmlook/presets/GOLD.ISP",
            "OMKIT/FILMLOOK/HP5SC.ISP": "resources/modules/filmlook/presets/HP5SC.ISP",
            "OMKIT/FILMLOOK/KCHR50S.ISP": "resources/modules/filmlook/presets/KCHR50S.ISP",
            "OMKIT/FILMLOOK/KCHRW.ISP": "resources/modules/filmlook/presets/KCHRW.ISP",
            "OMKIT/FILMLOOK/KDK5222HC.ISP": "resources/modules/filmlook/presets/KDK5222HC.ISP",
            "OMKIT/FILMLOOK/NATURA.ISP": "resources/modules/filmlook/presets/NATURA.ISP",
            "OMKIT/FILMLOOK/OLDORTHO.ISP": "resources/modules/filmlook/presets/OLDORTHO.ISP",
            "OMKIT/FILMLOOK/OLDORTHOT.ISP": "resources/modules/filmlook/presets/OLDORTHOT.ISP",
            "OMKIT/FILMLOOK/OLDORTHOUXP.ISP": "resources/modules/filmlook/presets/OLDORTHOUXP.ISP",
            "OMKIT/FILMLOOK/PORTRA160.ISP": "resources/modules/filmlook/presets/PORTRA160.ISP",
            "OMKIT/FILMLOOK/PORTRA400.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
            "OMKIT/FILMLOOK/PORTRA800.ISP": "resources/modules/filmlook/presets/PORTRA800.ISP",
            "OMKIT/FILMLOOK/PRO400H.ISP": "resources/modules/filmlook/presets/PRO400H.ISP",
            "OMKIT/FILMLOOK/PSYSOLAR.ISP": "resources/modules/filmlook/presets/PSYSOLAR.ISP",
            "OMKIT/FILMLOOK/SFX200.ISP": "resources/modules/filmlook/presets/SFX200.ISP",
            "OMKIT/FILMLOOK/SUPERIA.ISP": "resources/modules/filmlook/presets/SUPERIA.ISP",
            "OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP",
            "OMKIT/FILMLOOK/TRIXHC.ISP": "resources/modules/filmlook/presets/TRIXHC.ISP",
            "OMKIT/FILMLOOK/TRIXSHC.ISP": "resources/modules/filmlook/presets/TRIXSHC.ISP",
            "OMKIT/FILMLOOK/ULTRAMAX.ISP": "resources/modules/filmlook/presets/ULTRAMAX.ISP",
            "OMKIT/FILMLOOK/VIS3200T.ISP": "resources/modules/filmlook/presets/VIS3200T.ISP",
            "OMKIT/FILMLOOK/VIS3250D.ISP": "resources/modules/filmlook/presets/VIS3250D.ISP",
            "OMKIT/FILMLOOK/XTRA400.ISP": "resources/modules/filmlook/presets/XTRA400.ISP",
            "OMKIT/FILMLOOK/XTRA400EXP.ISP": "resources/modules/filmlook/presets/XTRA400EXP.ISP",
            "OMKIT/FILMLOOK/XTRA400SCAN.ISP": "resources/modules/filmlook/presets/XTRA400SCAN.ISP",
        },
        "ini": ini("[core]", "log_level = info", "[modules]", "CREATPRF = on", "FILMLOOK = on", "[FILMLOOK]",
                   "grain = on", "grain_tile = LAB400", "optics = on"),
        "expect": [b"modules: 2 running, 0 failed", b"grain: the look's grain by FILMLOOK"],
        "absent": [
            b"not set up",
            b"unknown",
            b"grain: no grain; the look's job hooks in for the effects in RAW",
            b"hooks not installed",
        ],
        "safe": True,
    },
    # FILMLOOK's grain off: the look's job hooks are in place for the effects in RAW
    "fxnograin": {
        "file": "good",
        "log": True,
        "timeout": 500,
        "modules": {"CREATPRF": "good", "FILMLOOK": "good"},
        "dirs": ["OMKIT/CREATPRF", "OMKIT/DSP", "OMKIT/FILMLOOK", "OMKIT/GRAIN", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/GRAIN/CINE250.GRN": "bundle:GRAIN/CINE250.GRN",
            "OMKIT/GRAIN/CINE500.GRN": "bundle:GRAIN/CINE500.GRN",
            "OMKIT/GRAIN/CLASS400.GRN": "bundle:GRAIN/CLASS400.GRN",
            "OMKIT/GRAIN/CLOUD200.GRN": "bundle:GRAIN/CLOUD200.GRN",
            "OMKIT/GRAIN/COLOR400.GRN": "bundle:GRAIN/COLOR400.GRN",
            "OMKIT/GRAIN/DYE160.GRN": "bundle:GRAIN/DYE160.GRN",
            "OMKIT/GRAIN/FINE100.GRN": "bundle:GRAIN/FINE100.GRN",
            "OMKIT/GRAIN/HALF400.GRN": "bundle:GRAIN/HALF400.GRN",
            "OMKIT/GRAIN/LAB400.GRN": "bundle:GRAIN/LAB400.GRN",
            "OMKIT/GRAIN/PUSH1600.GRN": "bundle:GRAIN/PUSH1600.GRN",
            "OMKIT/GRAIN/TAB400.GRN": "bundle:GRAIN/TAB400.GRN",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
            "OMKIT/FILMLOOK/AEROCLR.ISP": "resources/modules/filmlook/presets/AEROCLR.ISP",
            "OMKIT/FILMLOOK/C200.ISP": "resources/modules/filmlook/presets/C200.ISP",
            "OMKIT/FILMLOOK/CPLUS2SC.ISP": "resources/modules/filmlook/presets/CPLUS2SC.ISP",
            "OMKIT/FILMLOOK/E100DAY.ISP": "resources/modules/filmlook/presets/E100DAY.ISP",
            "OMKIT/FILMLOOK/E100NIGHT.ISP": "resources/modules/filmlook/presets/E100NIGHT.ISP",
            "OMKIT/FILMLOOK/EKTAR.ISP": "resources/modules/filmlook/presets/EKTAR.ISP",
            "OMKIT/FILMLOOK/ETERNA.ISP": "resources/modules/filmlook/presets/ETERNA.ISP",
            "OMKIT/FILMLOOK/GOLD.ISP": "resources/modules/filmlook/presets/GOLD.ISP",
            "OMKIT/FILMLOOK/HP5SC.ISP": "resources/modules/filmlook/presets/HP5SC.ISP",
            "OMKIT/FILMLOOK/KCHR50S.ISP": "resources/modules/filmlook/presets/KCHR50S.ISP",
            "OMKIT/FILMLOOK/KCHRW.ISP": "resources/modules/filmlook/presets/KCHRW.ISP",
            "OMKIT/FILMLOOK/KDK5222HC.ISP": "resources/modules/filmlook/presets/KDK5222HC.ISP",
            "OMKIT/FILMLOOK/NATURA.ISP": "resources/modules/filmlook/presets/NATURA.ISP",
            "OMKIT/FILMLOOK/OLDORTHO.ISP": "resources/modules/filmlook/presets/OLDORTHO.ISP",
            "OMKIT/FILMLOOK/OLDORTHOT.ISP": "resources/modules/filmlook/presets/OLDORTHOT.ISP",
            "OMKIT/FILMLOOK/OLDORTHOUXP.ISP": "resources/modules/filmlook/presets/OLDORTHOUXP.ISP",
            "OMKIT/FILMLOOK/PORTRA160.ISP": "resources/modules/filmlook/presets/PORTRA160.ISP",
            "OMKIT/FILMLOOK/PORTRA400.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
            "OMKIT/FILMLOOK/PORTRA800.ISP": "resources/modules/filmlook/presets/PORTRA800.ISP",
            "OMKIT/FILMLOOK/PRO400H.ISP": "resources/modules/filmlook/presets/PRO400H.ISP",
            "OMKIT/FILMLOOK/PSYSOLAR.ISP": "resources/modules/filmlook/presets/PSYSOLAR.ISP",
            "OMKIT/FILMLOOK/SFX200.ISP": "resources/modules/filmlook/presets/SFX200.ISP",
            "OMKIT/FILMLOOK/SUPERIA.ISP": "resources/modules/filmlook/presets/SUPERIA.ISP",
            "OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP",
            "OMKIT/FILMLOOK/TRIXHC.ISP": "resources/modules/filmlook/presets/TRIXHC.ISP",
            "OMKIT/FILMLOOK/TRIXSHC.ISP": "resources/modules/filmlook/presets/TRIXSHC.ISP",
            "OMKIT/FILMLOOK/ULTRAMAX.ISP": "resources/modules/filmlook/presets/ULTRAMAX.ISP",
            "OMKIT/FILMLOOK/VIS3200T.ISP": "resources/modules/filmlook/presets/VIS3200T.ISP",
            "OMKIT/FILMLOOK/VIS3250D.ISP": "resources/modules/filmlook/presets/VIS3250D.ISP",
            "OMKIT/FILMLOOK/XTRA400.ISP": "resources/modules/filmlook/presets/XTRA400.ISP",
            "OMKIT/FILMLOOK/XTRA400EXP.ISP": "resources/modules/filmlook/presets/XTRA400EXP.ISP",
            "OMKIT/FILMLOOK/XTRA400SCAN.ISP": "resources/modules/filmlook/presets/XTRA400SCAN.ISP",
        },
        "ini": ini("[core]", "log_level = info", "[modules]", "CREATPRF = on", "FILMLOOK = on", "[FILMLOOK]",
                   "grain = off", "optics = on"),
        "expect": [
            b"modules: 2 running, 0 failed",
            b"fx: effects in RAW: Bloom, Halation, lens on (",
            b"grain: no grain; the look's job hooks in for the effects in RAW",
            b"FILMLOOK: grain: off",
        ],
        "absent": [b"not set up", b"unknown", b"hooks not installed", b"grain: the look's grain by"],
        "safe": True,
        "debug": {
            "expect": [b"modules: 2 running, 0 failed", b"grain: no grain; the look's job hooks in for the effects in RAW"],
        },
    },
    # No grain tiles: the look's job hooks are in place for the effects in RAW
    "fxemptygrain": {
        "file": "good",
        "log": True,
        "timeout": 500,
        "modules": {"CREATPRF": "good", "FILMLOOK": "good"},
        "dirs": ["OMKIT/CREATPRF", "OMKIT/DSP", "OMKIT/FILMLOOK", "OMKIT/GRAIN", "OMKIT/LENS"],
        "card_files": {
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/DSP/FXW.DSP": "bundle:DSP/FXW.DSP",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
            "OMKIT/FILMLOOK/AEROCLR.ISP": "resources/modules/filmlook/presets/AEROCLR.ISP",
            "OMKIT/FILMLOOK/C200.ISP": "resources/modules/filmlook/presets/C200.ISP",
            "OMKIT/FILMLOOK/CPLUS2SC.ISP": "resources/modules/filmlook/presets/CPLUS2SC.ISP",
            "OMKIT/FILMLOOK/E100DAY.ISP": "resources/modules/filmlook/presets/E100DAY.ISP",
            "OMKIT/FILMLOOK/E100NIGHT.ISP": "resources/modules/filmlook/presets/E100NIGHT.ISP",
            "OMKIT/FILMLOOK/EKTAR.ISP": "resources/modules/filmlook/presets/EKTAR.ISP",
            "OMKIT/FILMLOOK/ETERNA.ISP": "resources/modules/filmlook/presets/ETERNA.ISP",
            "OMKIT/FILMLOOK/GOLD.ISP": "resources/modules/filmlook/presets/GOLD.ISP",
            "OMKIT/FILMLOOK/HP5SC.ISP": "resources/modules/filmlook/presets/HP5SC.ISP",
            "OMKIT/FILMLOOK/KCHR50S.ISP": "resources/modules/filmlook/presets/KCHR50S.ISP",
            "OMKIT/FILMLOOK/KCHRW.ISP": "resources/modules/filmlook/presets/KCHRW.ISP",
            "OMKIT/FILMLOOK/KDK5222HC.ISP": "resources/modules/filmlook/presets/KDK5222HC.ISP",
            "OMKIT/FILMLOOK/NATURA.ISP": "resources/modules/filmlook/presets/NATURA.ISP",
            "OMKIT/FILMLOOK/OLDORTHO.ISP": "resources/modules/filmlook/presets/OLDORTHO.ISP",
            "OMKIT/FILMLOOK/OLDORTHOT.ISP": "resources/modules/filmlook/presets/OLDORTHOT.ISP",
            "OMKIT/FILMLOOK/OLDORTHOUXP.ISP": "resources/modules/filmlook/presets/OLDORTHOUXP.ISP",
            "OMKIT/FILMLOOK/PORTRA160.ISP": "resources/modules/filmlook/presets/PORTRA160.ISP",
            "OMKIT/FILMLOOK/PORTRA400.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
            "OMKIT/FILMLOOK/PORTRA800.ISP": "resources/modules/filmlook/presets/PORTRA800.ISP",
            "OMKIT/FILMLOOK/PRO400H.ISP": "resources/modules/filmlook/presets/PRO400H.ISP",
            "OMKIT/FILMLOOK/PSYSOLAR.ISP": "resources/modules/filmlook/presets/PSYSOLAR.ISP",
            "OMKIT/FILMLOOK/SFX200.ISP": "resources/modules/filmlook/presets/SFX200.ISP",
            "OMKIT/FILMLOOK/SUPERIA.ISP": "resources/modules/filmlook/presets/SUPERIA.ISP",
            "OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP",
            "OMKIT/FILMLOOK/TRIXHC.ISP": "resources/modules/filmlook/presets/TRIXHC.ISP",
            "OMKIT/FILMLOOK/TRIXSHC.ISP": "resources/modules/filmlook/presets/TRIXSHC.ISP",
            "OMKIT/FILMLOOK/ULTRAMAX.ISP": "resources/modules/filmlook/presets/ULTRAMAX.ISP",
            "OMKIT/FILMLOOK/VIS3200T.ISP": "resources/modules/filmlook/presets/VIS3200T.ISP",
            "OMKIT/FILMLOOK/VIS3250D.ISP": "resources/modules/filmlook/presets/VIS3250D.ISP",
            "OMKIT/FILMLOOK/XTRA400.ISP": "resources/modules/filmlook/presets/XTRA400.ISP",
            "OMKIT/FILMLOOK/XTRA400EXP.ISP": "resources/modules/filmlook/presets/XTRA400EXP.ISP",
            "OMKIT/FILMLOOK/XTRA400SCAN.ISP": "resources/modules/filmlook/presets/XTRA400SCAN.ISP",
        },
        "ini": ini("[core]", "log_level = info", "[modules]", "CREATPRF = on", "FILMLOOK = on", "[FILMLOOK]",
                   "grain = on", "grain_tile = LAB400", "optics = on"),
        "expect": [
            b"modules: 2 running, 0 failed",
            b"fx: effects in RAW: Bloom, Halation, lens on (",
            b"grain: no grain; the look's job hooks in for the effects in RAW",
            b"grain: no grain containers in OMKIT\\GRAIN",
        ],
        "absent": [b"not set up", b"unknown", b"hooks not installed", b"grain: the look's grain by"],
        "safe": True,
        "kinds": ["release"],
    },
    # No FXW.DSP: the lens taken off whole (every still that asks for it refused), the effects go on
    "fxnofxw": {
        "file": "good",
        "log": True,
        "timeout": 300,
        "modules": {"FILMLOOK": "good"},
        "dirs": ["OMKIT/DSP", "OMKIT/LENS", "OMKIT/FILMLOOK"],
        "ini": ini("[core]", "log_level = info", "[modules]", "FILMLOOK = on"),
        "card_files": {
            "OMKIT/DSP/FXA.DSP": "bundle:DSP/FXA.DSP",
            "OMKIT/DSP/FXB.DSP": "bundle:DSP/FXB.DSP",
            "OMKIT/DSP/FXC.DSP": "bundle:DSP/FXC.DSP",
            "OMKIT/DSP/FXD.DSP": "bundle:DSP/FXD.DSP",
            "OMKIT/DSP/FXG.DSP": "bundle:DSP/FXG.DSP",
            "OMKIT/DSP/FXGM.DSP": "bundle:DSP/FXGM.DSP",
            "OMKIT/DSP/FXH.DSP": "bundle:DSP/FXH.DSP",
            "OMKIT/DSP/FXK.DSP": "bundle:DSP/FXK.DSP",
            "OMKIT/DSP/FXL.DSP": "bundle:DSP/FXL.DSP",
            "OMKIT/DSP/FXM.DSP": "bundle:DSP/FXM.DSP",
            "OMKIT/DSP/FXO.DSP": "bundle:DSP/FXO.DSP",
            "OMKIT/DSP/FXP.DSP": "bundle:DSP/FXP.DSP",
            "OMKIT/DSP/FXU.DSP": "bundle:DSP/FXU.DSP",
            "OMKIT/LENS/KOLOSOV.LNS": "bundle:LENS/KOLOSOV.LNS",
            "OMKIT/LENS/MONOCLE.LNS": "bundle:LENS/MONOCLE.LNS",
            "OMKIT/LENS/PINHOLE.LNS": "bundle:LENS/PINHOLE.LNS",
            "OMKIT/LENS/SIEVE.LNS": "bundle:LENS/SIEVE.LNS",
            "OMKIT/LENS/SOFT.LNS": "bundle:LENS/SOFT.LNS",
            "OMKIT/LENS/ZONEPL.LNS": "bundle:LENS/ZONEPL.LNS",
        },
        "expect": [
            b"fx: effects in RAW: Bloom, Halation, lens refused (programs) (",
            b"fx: the lens's programs (OMKIT\\DSP: FXW, FXH, FXL) not all on the card or not loaded: the stills that ask for a lens get none, refused",
        ],
        "absent": [b"not set up", b"unknown", b"effects in RAW off"],
        "safe": True,
        "kinds": ["release"],
    },

    # ---- the DSP service (a debug build's bench; core's OMK_EMU probe) ----
    # The emulator runs CPU 0 alone, has no image engine and no NAND of E148 but the file system's area: the case puts the
    # safe program in place ("safe"), its CRC is core's. dsp: the start (the mailbox, the event, the safe program's CRC),
    # the card's EMU.DSP loaded and posted by core's probe - the table word's change on CPU 1 never runs, the service is
    # off after its 50 ms, core goes on to its loop; the emulator ends the session at the doorbell of CPU 1 the call rang
    # (DOORBELL1) - expected. The program is not run (no CPU 1): a copy of a release program under the probe's name does.
    # dspoff: the service ready, nothing posted; a power-off by the lever (polled) - no call to CPU 1, the power-off goes
    # on. dsppost: the word set from CPU 0 (EMUPOST.DSP), the post into the firmware's ring, given up after 20 ms, a second
    # post refused (-7). A release build: no line, no symbol and no string of the service at all
    "dsp": {"file": "good", "log": True, "dirs": ["OMKIT/DSP"], "safe": True,
            "card_files": {"OMKIT/DSP/EMU.DSP": "bundle:DSP/FXC.DSP"}, "ini": ini("[core]", "log_level = debug"),
            "errors_ok": DOORBELL1,
            "expect": [b"dsp: ready: mailbox a375f700, safe program a375f900, event ", b"EMU.DSP: 'FXC', 157 words",
                       b"W dsp: the call on CPU 1 did not run in 50 ms; the service off",
                       b"dsp: emu: post: code -3, outcome 0", b"boot: entering the service loop"],
            "sequence": [b"dsp: ready: mailbox", b"EMU.DSP: 'FXC'", b"the service off", b"dsp: emu: post: code -3",
                         b"ready, api ", b"boot: entering the service loop"],
            "absent": [b"dsp: the safe program", b"did not start", b"a request pending", b"not posted"],
            "release": DSP_RELEASE},
    "dspoff": {"file": "good", "log": True, "safe": True, "ini": ini("[core]", "log_level = debug"),
               "post_write": [(6000, 0x61E41990, 1), (12000, 0x61E41990, 0)],
               "expect": [b"dsp: ready: mailbox a375f700", b"power-off: power lever flag (polled)",
                          b"power-off did not happen, running again"],
               "sequence": [b"dsp: ready: mailbox", b"ready, api ", b"power-off: power lever flag (polled)",
                            b"power-off did not happen, running again"],
               "absent": [b"dsp: the safe program", b"did not start", b"the call on CPU 1", b"a request pending", b"dsp: emu"],
               "release": dict(DSP_RELEASE, expect=[b"power-off: power lever flag (polled)",
                                                    b"power-off did not happen, running again"],
                               sequence=[b"ready, api ", b"power-off: power lever flag (polled)"])},
    "dsppost": {"file": "good", "log": True, "dirs": ["OMKIT/DSP"], "safe": True,
                "card_files": {"OMKIT/DSP/EMUPOST.DSP": "bundle:DSP/FXC.DSP"}, "ini": ini("[core]", "log_level = debug"),
                "errors_ok": DOORBELL1,
                "expect": [b"dsp: ready: mailbox a375f700", b"dsp: emu: the table word from CPU 0: 0",
                           b"W dsp: request 1 on slot 0: no answer in 20 ms, pending", b"dsp: emu: post: code 0, outcome 4,",
                           b"dsp: emu: a second post: code -7"],
                "sequence": [b"dsp: emu: the table word from CPU 0: 0", b"no answer in 20 ms, pending",
                             b"dsp: emu: a second post: code -7", b"ready, api "],
                "absent": [b"dsp: the safe program", b"did not start", b"the call on CPU 1", b"not posted"],
                "release": DSP_RELEASE},
    # the debug service's start with the DSP service: the line of the table line's drop, no key unknown; the old keys
    # [debug] dsp_cpu1_inv, dsp_cycles, dsp_cycle_post are gone from core (unknown now)
    "dspnew": {"kinds": ["debug"], "file": "good", "log": True, "timeout": 200, "safe": True,
               "ini": ini("[core]", "log_level = debug", "[debug]", "enabled = on", "write = on"),
               "expect": [b"OMKit core ", b"dsp: ready: mailbox"],
               "absent": [b"unknown", b"dsp: the run before:", b"dsp_cpu1_inv", b"table line on CPU 1"],
               "shoot_wait": 20000, "jpegs": None},
    "dspgone": {"kinds": ["debug"], "file": "good", "log": True, "timeout": 200, "safe": True,
                "ini": ini("[core]", "log_level = debug", "[debug]", "enabled = on", "write = on",
                           "dsp_cpu1_inv = old", "dsp_cycles = 3", "dsp_cycle_post = on"),
                "expect": [b"OMKit core ", b"dsp: ready: mailbox", b"config: [debug] dsp_cpu1_inv unknown",
                           b"config: [debug] dsp_cycles unknown", b"config: [debug] dsp_cycle_post unknown"],
                "absent": [b"debug: dsp cycle", b"table line on CPU 1", b"dsp: the run before:"],
                "shoot_wait": 20000, "jpegs": None},
    # RESTART without USB (the debug service, emu_restart): the request sets the MTP flag and the session's mark; not
    # taken - the flag cleared
    "mtprestart": {"kinds": ["debug"], "file": "good", "log": True, "timeout": 200,
                   "ini": ini("[core]", "log_level = debug", "[debug]", "enabled = on", "write = on", "emu_restart = 8000"),
                   "expect": [b"OMKit core ", b"debug: restart over USB: the firmware's reboot request in 500 ms",
                              b"debug: the reboot request posted, waiting for the power-off; the next start answers the "
                              b"USB dialog with MTP",
                              b"debug: the reboot request was not taken in 5000 ms"],
                   "absent": [b"power-off:", b"restart refused", b"debug: the start after a re",
                              b"debug: the USB hook not installed", b"unknown"],
                   "shoot_wait": 20000, "jpegs": None},
    # ---- the test scenario ([shoot], a debug build) ----
    # Two steps of FILMLOOK, one picture each: the presets change by the user's path (FILMLOOK gets "look on" and the
    # entry), the keys go down and up. The emulator makes the E148 picture from its own S1/S2 inputs, not from the
    # firmware's key events, so no picture comes: "0 of 2"
    "shoot": {"kinds": ["debug"], "file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"],
              "timeout": 240, "card_files": SHOOT_PRESETS, "ini": shoot_ini("keys"), "expect": SHOOT_EXPECT + [b"by keys"],
              "counts": {b"shoot: half-press up (0)": 2}, "shoot_wait": 25000, "jpegs": None},
    "shootwifi": {"kinds": ["debug"], "file": "good", "log": True, "modules": {"FILMLOOK": "good"},
                  "dirs": ["OMKIT/FILMLOOK"], "timeout": 240, "card_files": SHOOT_PRESETS, "ini": shoot_ini("wifi"),
                  "expect": SHOOT_EXPECT + [b"by wifi events"], "shoot_wait": 25000, "jpegs": None},
    # the scenario's sensors against the emulator's real S1/S2 while our half-press waits (10 s): the half-press state
    # seen, one JPEG on the card
    "shootsensors": {"kinds": ["debug"], "file": "good", "log": True, "modules": {"FILMLOOK": "good"},
                     "dirs": ["OMKIT/FILMLOOK"], "timeout": 220, "card_files": SHOOT_PRESETS,
                     "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[shoot]", "run = boot",
                                "start_delay = 1000", "steps = look:1", "settle = 500", "half = 10000", "write = 20000"),
                     "expect": [b"shoot: half-press state after"], "shoot_wait": 15000, "shoot_real": True, "jpegs": 1},
    # ---- the looks and profiles, more ----
    # colour profile 1: its Sharpness and Contrast rows +2 each reach the cells 904/908 and the live view block; the
    # shooting hook (drv_take_filter, called on a Natural S) writes them with gradation Normal 0; the firmware's tone
    # choice 0x603e7f72 on code 11 gives three curves for contrast -2/0/+2 at gradation 0 and one (High Key) at 1
    # The colour profile's editors: the hint in the place of "Reset OK Hold" by the film look's path - none at the reset
    # values, the camera's Reset when edited (Color/Vivid, the curve)
    "profhint": {"file": "good", "log": True, "modules": {"CREATPRF": "good"}, "prof": True, "profhint": True,
                 "timeout": 240, "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "expect": [b"profiles: the user chose colour 1", b"CREATPRF: colour profile 1 chosen"]},
    "profsliders": {"file": "good", "log": True, "modules": {"CREATPRF": "good"}, "prof": True, "profsliders": True,
                    "timeout": 240, "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                    "expect": [b"profiles: the user chose colour 1", b"CREATPRF: colour profile 1 chosen"]},
    # cassette pictures (CANI, API look_art): two presets with one, one without (its picture taken out), one whose
    # picture core refuses (its first record's operation 9)
    "filmart": {"file": "good", "log": True, "modules": {"FILMLOOK": "good"}, "dirs": ["OMKIT/FILMLOOK"], "film": True,
                "card_files": {"OMKIT/FILMLOOK/PORTRA40.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
                               "OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP"},
                "isp_edits": {"OMKIT/FILMLOOK/NOPIC.ISP": ("resources/modules/filmlook/presets/ULTRAMAX.ISP", "none"),
                              "OMKIT/FILMLOOK/XBAD.ISP": ("resources/modules/filmlook/presets/GOLD.ISP", "bad")},
                "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on"),
                "expect": [b"FILMLOOK: 4 presets in OMKIT", b"look: entry 4: cassette picture refused: a record's operation or caps",
                           b"FILMLOOK: 2 cassette pictures, 2 presets without one", b"look: the user turned it on",
                           b"modules: 1 running, 0 failed"]},
    # The optics rows across a preset change: Portra 400 - Bloom 2, Halation 1; on the look's item Tri-X (its 0, 0), the
    # rows; back to Portra, the rows; Tri-X again and at once down to the rows. Every answer of a row to the UI after the
    # first dial step (drv_emu_row_read, traced: a debug build) must be the strength of the entry the UI is at
    # (drv_edp_look, traced): the GUI draws the column in the dial's step, before the module's values of the new preset
    # come - and nothing draws it again then (on the camera: the old preset's strengths in the rows after a change)
    "filmopticsswitch": {"kinds": ["debug"], "file": "good", "log": True, "modules": {"FILMLOOK": "good"},
                         "dirs": ["OMKIT/FILMLOOK", "OMKIT/GRAIN", "OMKIT/DSP"], "filmopticsswitch": True, "timeout": 400,
                         "card_files": {**FX_PROGRAMS,
                                        "OMKIT/FILMLOOK/PORTRA400.ISP": "resources/modules/filmlook/presets/PORTRA400.ISP",
                                        "OMKIT/FILMLOOK/TRIX.ISP": "resources/modules/filmlook/presets/TRIX.ISP",
                                        "OMKIT/GRAIN/CLASS400.GRN": "resources/modules/filmlook/grain/CLASS400.GRN"},
                         "ini": ini("[core]", "log_level = debug", "[modules]", "FILMLOOK = on", "[FILMLOOK]",
                                    "grain_tile = CLASS400"),
                         "expect": [b"look: optics rows in place: Bloom 5372, Halation 5370", b"FILMLOOK: optics rows: on"],
                         "sequence": [b"FILMLOOK: preset 1: bloom 2", b"FILMLOOK: preset 1: halation 1",
                                      b"look: entry 1 of 2 chosen", b"look: entry 0 of 2 chosen", b"look: entry 1 of 2 chosen"],
                         "counts": {b"FILMLOOK: preset 2: bloom": 0, b"FILMLOOK: preset 2: halation": 0},
                         "absent": [b"optics rows not", b"optics strengths not given"],
                         "switch_strengths": {0: (2, 1), 1: (0, 0)}},
}


def press(key: str, wait: int) -> list[dict]:
    return [{"input": {"type": "key", "id": key, "action": "down"}}, {"token": "WAIT:200"},
            {"input": {"type": "key", "id": key, "action": "up"}}, {"token": f"WAIT:{wait}"}]


def hold(key: str, ms: int, wait: int) -> list[dict]:
    return [{"input": {"type": "key", "id": key, "action": "down"}}, {"token": f"WAIT:{ms}"},
            {"input": {"type": "key", "id": key, "action": "up"}}, {"token": f"WAIT:{wait}"}]


def turn(d: str, n: int, wait: int = 1200, frame: str | None = None) -> list[dict]:
    return [{"input": {"type": "dial", "id": d, "detents": n}}, {"token": f"WAIT:{wait}", "max": 300}] +         ([{"frame": frame}] if frame else [])


# The firmware's UI write methods (0x608efc53 +0, 0x608efeea +4): d0 the id of every write that reaches them
UI_WRITES = ["0x608efc53", "0x608efeea"]


PIC_TABLE = 0xA3435CCC                      # the UI's picture table: 17006 object pointers
WIDGET_DRAW = ["0x60d4e1b8", "0x60d4e1ca"]  # a layout widget's picture draw: d0 x, d1 y at the entry; d0 the object after      # 5374's stub, the look's Color/Level, Filter N, Color Vivid, the profiles' Level


# The look's column (pictprof.c, its columns): the strip (111), the look's item 5029, the Color + Level row of a
# black-and-white preset (5356), the curve (5375), the lens item (5358), the optics rows Bloom and Halation, the grain
# item (5374) last. The cases move by item, not by a count of presses: drive.mjs's step "goto" presses a key until the
# item under the cursor (cell 2148) is the one asked for, so a row more in the column breaks no case of another topic.
# The optics rows are not the UI's items (2148 reads 111 on them, as on the strip): a case reaches them from the curve,
# the stock item before them. The grain and lens items take the choice (the tile, the lens type) on the front dial
# (main) and the strength or the variant on the rear dial (sub)
ITEM = 2148                                 # the cell of the item under the cursor
OPTICS_ROWS = ("bloom", "halation")         # the optics rows after the curve, in their order


def goto(item: int, key: str = "down", wait: int = 1500, max_steps: int = 12) -> list[dict]:
    """Press key until item is under the cursor (no press if it is there already); not there after max_steps presses -
    the session's error, with the items passed (drive.mjs)"""
    return [{"goto": {"item": item, "cell": ITEM, "key": key, "wait": wait, "max": max_steps}}]


def pick(cell: int, value: int, dial: str = "sub", detents: int = 1, wait: int = 1200, max_steps: int = 30) -> list[dict]:
    """Turn a dial a detent at a time until the cell reads value (no step if it does already); else the session's error"""
    return [{"pick": {"cell": cell, "value": value, "dial": dial, "detents": detents, "wait": wait, "max": max_steps}}]


def optics_row(row: str, key: str = "down") -> list[dict]:
    """To an optics row: to the curve (from above: key down; from below: up), then down to the row"""
    return goto(5375, key) + [x for _ in range(OPTICS_ROWS.index(row) + 1) for x in press("down", 1500)]


def choice(n: int, wait: int = 1200, frame: str | None = None) -> list[dict]:
    """The grain or lens item: the choice n steps on (+1 the next tile or type), the front dial"""
    return turn("main", n, wait, frame)


def level(n: int, wait: int = 1200, frame: str | None = None) -> list[dict]:
    """The grain or lens item: the strength or the variant n steps up, the rear dial"""
    return turn("sub", -n, wait, frame)


def film_grain(ctx, d: Path) -> list[dict]:
    """The look's grain item (5374, the column's last): Portra 400 - the choice's dial to the next tile, the strength's
    +1 four times (Low, Med, High, High at the end), -1, a long OK (Off), +1; the tile back; the item under the cursor read
    (2148); the drawing's words (editor.c drv_edp_shared) after the steps; the screen closed. The dials and the way down
    to the item: by item (goto, optics_row), the dials: choice, level"""
    item = lambda name: [{"token": "GET:2148", "max": 2000}, {"frame": f"grain_{name}.png"}]
    s = [read("rect_front", 0x610C189E, 16), read("rect_rear", 0x610C18CE, 16), read("rect_sample", 0x610C18AE, 32)]
    s += [read("cm_start", COMMA_WORD, 4)]                                         # the comma's word: stock before the screen
    s += press("ok", 1500) + press("ok", 1500)
    s += turn("sub", 1, 900) + turn("sub", 1, 2500, "grain_slot.png")              # Natural -> Vivid -> the slot
    wsl = d.resolve().as_posix()                 # the session writes its traces there
    tr = lambda name: [{"debug": {"id": f"t_{name}", "op": "trace", "exec": f"{wsl}/draw_{name}.jsonl", "format": "jsonl",
                                  "filter": {"exec": {"pcs": WIDGET_DRAW}}}, "max": 200}]
    off = [{"debug": {"id": "toff", "op": "trace", "off": True}, "max": 200}]
    s += tr("cc") + press("down", 1500) + turn("main", 1, 1500) + turn("main", -1, 1500) + off   # 5029: Prev/Next
    s += [read("cm_cc", COMMA_WORD, 4)]
    s += press("down", 1500) + [read("cm_curve", COMMA_WORD, 4)]                                # 5375
    s += optics_row("halation")                                                   # the row before the grain item
    s += tr("grain") + press("down", 1500) + item("item") + off + [read("cm_grain", COMMA_WORD, 4)]   # 5374: Tile/Level
    s += [read(f"pic{n}", PIC_TABLE + 4 * n, 4) for n in (4221, 4222, 4234, 4235, 4240, 4241)]
    s += choice(1, 2500)                                                           # the next tile (COLOR400), loaded
    s += [x for _ in range(4) for x in level(1, 1500)]                             # Low, Med, High, High
    s += level(-1, 1500) + [read("edp_grain", ctx.symbol("drv_edp_shared"), 128)]
    s += hold("ok", 2500, 2000) + [{"frame": "grain_reset.png"}]                  # Off
    s += level(1, 1500) + choice(-1, 2500) + item("back")                          # Low; CLASS400 again
    s += choice(1, 100) + choice(-1, 3000)                                         # COLOR400 and back within the load
                                                                                   # delay: CLASS400 loaded again
    s += press("ok", 3000) + [{"frame": "grain_closed.png"}, {"token": "WAIT:3000"}, read("cm_closed", COMMA_WORD, 4)]
    return s


# The left column's sign slots (pictprof.c, the optics rows): their layout records {count byte at -3, list start, end}
SIGN_RECS = [0x610C4AB0 + 88 * k for k in range(5)]


def film_optics(ctx, d: Path) -> list[dict]:
    """The optics rows (case filmoptics): see the case. The row memory read after every move (GET:2148), frames on the rows"""
    item = lambda name: [{"token": "GET:2148", "max": 2000}, {"frame": f"opt_{name}.png"}]
    s = press("ok", 1500) + press("ok", 1500)
    s += turn("sub", 1, 900) + turn("sub", 1, 2500, "opt_slot.png")               # Natural -> Vivid -> the slot
    s += optics_row("bloom") + item("bloom")                                       # 5029, 5375, Bloom
    s += [read(f"sign{k}", a - 4, 12) for k, a in enumerate(SIGN_RECS)]
    s += [read(f"pic{n}", PIC_TABLE + 4 * n, 4) for n in (11424, 4242, 4243)]
    s += [x for _ in range(6) for x in turn("main", 1)] + item("max")             # 1..5, the stop at 5
    s += turn("main", -1) + turn("sub", 1) + turn("sub", -1)                       # 4, 3, 4
    s += press("left", 1200) + press("right", 1200) + item("four")                 # 3, 4
    s += hold("ok", 2500, 2000) + item("reset")                                    # 0
    s += turn("main", 1) + item("one")                                             # 1
    s += press("down", 1500) + item("halation") + turn("main", 1) + turn("main", 1, 1200, "opt_h2.png")   # 1, 2
    # the grain item after Halation: down to it, on to the strip (the column wraps), back up to Halation
    s += press("down", 1500) + item("grain") + press("down", 1500) + item("wrap") + press("up", 1500) + item("wrap_up")
    s += press("up", 1500) + item("wrap_halation")
    s += press("ok", 2000) + item("closed") + press("ok", 1500) + press("ok", 2000) + item("reopen")
    s += turn("main", 1, 1200, "opt_h3.png")                                       # Halation 3: the cursor came back there
    s += goto(5029, "up") + item("cc")                                             # Bloom, 5375, 5029
    s += turn("main", 1, 3000, "opt_trix.png")                                     # preset 2, Tri-X
    s += optics_row("bloom") + item("trix_bloom") + turn("main", 1)                # past Color + Level (black and white): Bloom 1
    s += press("down", 1500) + turn("main", 1) + turn("main", 1, 1200, "opt_trix_h.png")              # Halation 1, 2
    s += goto(5029, "up") + turn("main", -1, 3000, "opt_portra.png")              # Portra 400
    s += optics_row("bloom") + item("portra_bloom") + turn("main", 1)             # Bloom 2
    s += press("ok", 2000) + [{"frame": "opt_end.png"}, {"token": "WAIT:6000"}]   # the store written
    return s


def stock_sliders(ctx, d: Path) -> list[dict]:
    """Natural's sliders (case stocksliders): sharpness, contrast, saturation; every value read after its step"""
    get = lambda i: [{"token": f"GET:{i}", "max": 2000}]
    s = press("ok", 1500) + press("ok", 2000) + [{"frame": "sl_open.png"}] + get(2148)
    for item, row in ((7, "sharp"), (8, "contrast"), (59, "sat")):
        s += press("down", 1500) + get(2148) + get(item)
        for dial, n, k in (("main", 1, 3), ("main", -1, 5), ("sub", 1, 2), ("sub", -1, 1)):
            for _ in range(k):
                s += turn(dial, n) + get(item)
        s += press("right", 1200) + get(item) + press("left", 1200) + get(item) + press("left", 1200) + get(item)
        s += [{"frame": f"sl_{row}.png"}]
        s += press("right", 1200) + get(item)   # back to 0 (from -1)
    s += press("ok", 2000) + [{"token": "WAIT:1500"}]
    return s


def film_optics_again(ctx, d: Path) -> list[dict]:
    """filmopticsagain: the restored Bloom of Portra 400 on its row, +1"""
    s = press("ok", 1500) + press("ok", 2000) + [{"frame": "opt_again_open.png"}]
    s += optics_row("bloom") + [{"token": "GET:2148", "max": 2000}, {"frame": "opt_again.png"}]
    s += turn("main", 1) + press("ok", 2000) + [{"token": "WAIT:6000"}]
    return s


# The picture words of the Color Creator layout's dial labels and pictograms (editor.c): label 0x3d9 (left), label 0x3db
# (right), pictogram 0x181 (left), pictogram 0x3d8 (right); and the pictures they may show
DIAL_WORDS = (0x610C1774, 0x610C181C, 0x610C174C, 0x610C1760)
DIAL_PICS = (4215, 4216, 4339, 4221, 4222, 4234, 4235, 10922, 10923)
# The comma after the colour sample (widget 0xf6d): the GUI draws it on 5373, 5374 and 5375 too, without a sample. Its
# picture word holds the empty stub on every OMKit editor item (core 1.31), the stock picture elsewhere
COMMA_WORD = 0x610C1808
COMMA_STOCK, COMMA_BLANK = 10834, 4236


def dial_words(tag: str) -> list[dict]:
    return [read(f"dw{i}_{tag}", a, 4) for i, a in enumerate(DIAL_WORDS)] + [read(f"cm_{tag}", COMMA_WORD, 4)]


def comma_words(reads: dict, tags: tuple[str, ...]) -> dict:
    """The comma's picture word by tag (0 - not read)"""
    return {t: struct.unpack("<I", bytes.fromhex(reads.get(f"cm_{t}") or "00" * 4))[0] for t in tags}


def comma_ok(words: dict, ours: tuple[str, ...], stock: tuple[str, ...]) -> bool:
    """The stub on the tags read on OMKit items, the stock picture on the others"""
    return all(words.get(t) == COMMA_BLANK for t in ours) and all(words.get(t) == COMMA_STOCK for t in stock)


# The picture mode screen's "make the column again" (0x60e3cc23) and the item redraw (0x60e49dd9), as the probe's hits
# name them (the disassembler's numbering: the address - 0x10021020)
F_COLUMN, ITEM_REDRAW = 0x60E3CC23, 0x60E49DD9
FW_DISASM = 0x10021020


def film_filter(ctx, d: Path) -> list[dict]:
    """The Color + Level row (case filmfilter): Ektar (1), Portra 400 (2), Tri-X (3). The probe's hits are taken after
    every step of the preset on the look's item; the row memory read after every move (GET:2148)"""
    dbg = lambda i, op, **kw: {"debug": {"id": i, "op": op, **kw}, "max": 300}
    hits = lambda tag: [dbg(f"hits_{tag}", "hits")]
    item = lambda name: [{"token": "GET:2148", "max": 2000}, {"frame": f"filter_{name}.png"}]
    s = [dbg("probe", "probe", pcs=[hex(F_COLUMN), hex(ITEM_REDRAW)])]
    s += press("ok", 1500) + press("ok", 1500)
    s += turn("sub", 1, 900) + turn("sub", 1, 2500, "filter_slot.png")             # Natural -> Vivid -> the slot (Ektar)
    s += press("down", 1500) + item("cc") + hits("start")
    s += turn("sub", -1, 3000) + item("portra") + hits("portra")                  # colour -> colour: the column as it was
    s += turn("sub", -1, 3000) + item("trix") + hits("trix")                      # -> Tri-X: the row comes
    s += press("down", 1500) + item("row")                                         # the row right after the look's item
    s += turn("sub", -1, 2000, "filter_ye.png")                                    # Ye (level 2)
    s += turn("sub", -1, 2000) + turn("main", 1, 2000, "filter_or3.png")          # Or, level 3
    s += turn("main", -1, 2000) + turn("main", -1, 2000)                           # Or 2, 1
    s += hold("ok", 2500, 2000) + [{"frame": "filter_reset.png"}]                 # no filter
    s += turn("sub", 1, 2000)                                                      # back on the ring: GY (level 2)
    s += press("up", 1500) + item("cc2") + hits("before")
    s += turn("sub", 1, 3000) + item("portra2") + hits("portra2")                 # -> Portra: the row goes
    s += press("down", 1500) + item("curve") + press("up", 1500) + item("cc3")    # the curve after the look's item
    s += hits("before2") + turn("sub", -1, 3000) + item("trix2") + hits("trix2")  # -> Tri-X: the row again
    s += press("down", 1500) + item("row2")
    s += press("ok", 2000) + item("closed") + press("ok", 1500) + press("ok", 2000) + item("reopen")
    s += turn("main", 1, 2000, "filter_reopen.png")                                # GY 3: the cursor came back to the row
    s += press("ok", 2000) + [{"frame": "filter_end.png"}, dbg("probe_off", "probe"), {"token": "WAIT:3000"}]
    return s


def filter_rows(p: list[int], f: int, level: int) -> list[int]:
    """The host model of the equal rows (src/modules/filmlook/edits.c edits_filter_row): w = y P Fq, Q23 to Q7 by the
    largest remainders, the camera's filter matrices as edits.c has them (from the firmware)"""
    src = (Path(__file__).resolve().parents[2] / "src/modules/filmlook/edits.c").read_text(encoding="utf-8")
    body = src[src.index("static const s16 filters[8][3][9]"):]
    nums = [int(x) for x in re.findall(r"-?\d+", body[body.index("{"):body.index("};")])]
    m = nums[((f - 1) * 3 + level - 1) * 9:][:9]
    fq = [m[i] + (256 - sum(m[i // 3 * 3:i // 3 * 3 + 3]) if i % 4 == 0 else 0) for i in range(9)]
    y = (77, 150, 29)
    a = [sum(y[i] * p[i * 3 + k] for i in range(3)) for k in range(3)]
    w = [sum(a[k] * fq[k * 3 + c] for k in range(3)) for c in range(3)]
    q = [x >> 16 for x in w]
    rem = [w[c] - (q[c] << 16) for c in range(3)]
    short = 128 - sum(q)
    base = short // 3 if short >= 0 else -((-short + 2) // 3)
    q = [x + base for x in q]
    for c in sorted([1, 0, 2], key=lambda c: -rem[c])[:short - 3 * base]:      # equal remainders: G, R, B
        q[c] += 1
    return q


# The "Reset OK Hold" text's picture word (editor.c HINT_WORD): the camera's 10167, or the favourites' hints
HINT_WORD = 0x610C1868
HINT_STOCK, HINT_ADD, HINT_DEL, HINT_FULL, HINT_ADDED = 10167, 4247, 4248, 4249, 4250
# The hint kinds (src/platform/om5m2/fw1100/hint.h) and editor.c's word of the hint shown last: kind | the frame's kind
# << 8 | picture << 16. The frame (widget 0x3d6, picture 10180 at its (1, 1)): kind 3 with every hint of ours, 0 without
KIND_NONE, KIND_RESET, KIND_ADD, KIND_DEL, KIND_FULL, KIND_ADDED = range(6)
EDP_HINT = 23
FRAME_PIC, FRAME_ON = 10180, 3


def hint_steps(ctx, d: Path, tag: str, moves: list[dict]) -> list[dict]:
    """The moves with the layout widgets' picture draws traced (draw_hint_<tag>.jsonl), then the hint word and editor.c's
    block"""
    wsl = d.resolve().as_posix()
    on = [{"debug": {"id": f"th_{tag}", "op": "trace", "exec": f"{wsl}/draw_hint_{tag}.jsonl", "format": "jsonl",
                     "filter": {"exec": {"pcs": WIDGET_DRAW}}}, "max": 200}]
    off = [{"debug": {"id": f"thoff_{tag}", "op": "trace", "off": True}, "max": 200}]
    return on + moves + off + [{"frame": f"hint_{tag}.png"}, read(f"hint_{tag}", HINT_WORD, 4)] + edp(ctx, f"h_{tag}")


def hint_pic_reads() -> list[dict]:
    """The picture table's objects of the hints and the frame (read with the screen open: ours are in place then)"""
    return [read(f"hpic{n}", PIC_TABLE + 4 * n, 4) for n in (HINT_STOCK, HINT_ADD, HINT_DEL, HINT_FULL, HINT_ADDED, FRAME_PIC)]


def hints_check(res: dict, reads: dict, d: Path, want: dict) -> None:
    """want: tag -> (kind, picture or 0, drawn). The hint shown last (editor.c EDP_HINT: kind | frame << 8 | picture << 16;
    none - the kind alone, the panel's flag off) and what each window drew of the hints (the pictures by the table's
    objects, in order, no repeats in a row; one place for all): drawn None - the picture shown, or nothing for none; a
    list - those. The frame: kind 3 with a hint, 0 without; drawn (10180) in a window that drew a hint, never in one that
    drew none"""
    objs, seen_objs = {}, []
    frame_obj = int.from_bytes(bytes.fromhex(reads.get(f"hpic{FRAME_PIC}") or "00000000"), "little")
    for n in (HINT_STOCK, HINT_ADD, HINT_DEL, HINT_FULL, HINT_ADDED):
        v = reads.get(f"hpic{n}")
        if v and int(v, 16):
            seen_objs.append(int.from_bytes(bytes.fromhex(v), "little"))
            objs[seen_objs[-1]] = n
    # a number not in place shares the table's stub object with others (no module's picture there): not one of them
    objs = {o: n for o, n in objs.items() if seen_objs.count(o) == 1}
    drawn, shown, places, frames = {}, {}, set(), {}
    for tag in want:
        f, xy, seen = d / f"draw_hint_{tag}.jsonl", None, []
        frames[tag] = 0
        for line in (f.read_text().splitlines() if f.exists() else []):
            o = json.loads(line)
            if int(o["pc"], 16) == 0x60d4e1b8:
                xy = (int(o["d0"], 16) & 0xffff, int(o["d1"], 16) & 0xffff)
            elif frame_obj and int(o["d0"], 16) == frame_obj:
                frames[tag] += 1
            elif int(o["d0"], 16) in objs:
                n = objs[int(o["d0"], 16)]
                places.add(xy)
                if not seen or seen[-1] != n:
                    seen.append(n)
        drawn[tag] = seen
        w = edp_words(reads, f"h_{tag}")
        shown[tag] = (w[EDP_HINT] & 0xff, w[EDP_HINT] >> 16, w[EDP_HINT] >> 8 & 0xff) if len(w) > EDP_HINT else None
    res["hint_drawn"], res["hint_shown"], res["hint_places"], res["hint_frames"] = drawn, shown, sorted(places), frames
    res["hints_ok"] = (HINT_STOCK in objs.values() and len(places) <= 1 and frame_obj != 0 and
                       all(shown[t] == (*k[:2], FRAME_ON if k[1] else 0) and
                           drawn[t] == (k[2] if k[2] is not None else [k[1]] if k[1] else []) and
                           (frames[t] > 0) == bool(drawn[t]) for t, k in want.items()))
    res["ok"] = res["ok"] and res["hints_ok"]


def film_hint(ctx, d: Path) -> list[dict]:
    """filmhint: each hint of the film look by its one path - Add, Added (INFO), Add, Added (INFO: the second slot,
    the list full), Full, Del (the row), the curve and the Bloom row at their reset values (none: no other item's hint
    left) and edited (the camera's Reset)"""
    h = lambda tag, moves: hint_steps(ctx, d, tag, moves)
    s = press("ok", 1500) + press("ok", 1500) + turn("sub", 1, 900) + turn("sub", 1, 2500)   # the slot (Ektar)
    s += h("add", press("down", 2000))                                             # 5029: Add
    s += h("added", press("info", 2500))                                           # added (the row comes): Added
    s += h("add2", turn("sub", -1, 3000))                                          # Portra 400: Add
    s += h("added2", press("info", 2500))                                          # added, the list full: Added
    s += h("full", turn("sub", -1, 3000))                                          # Tri-X: Full
    s += turn("sub", 1, 1500) + turn("sub", 1, 3000)                              # Ektar (slot 1)
    s += h("del", press("up", 2500))                                               # the row: Del
    s += goto(5029, "down") + goto(5375, "down")                                   # Ektar's curve at its reset values
    s += h("bloom0", press("down", 1500))                                          # Bloom 0 after the curve: none
    s += h("bloom1", turn("main", 1, 2000))                                        # Bloom 1: Reset
    s += turn("main", -1, 2000) + goto(5375, "up")
    s += h("curve1", turn("sub", 1, 2000))                                         # Hi +1: Reset
    s += h("curve0", turn("sub", -1, 2000))                                        # back: none
    s += hint_pic_reads() + press("ok", 2000) + [{"token": "WAIT:2000"}]
    return s


def prof_hint(ctx, d: Path) -> list[dict]:
    """profhint: the colour profile's editors - Color/Vivid and the curve at their reset values (none) and edited (the
    camera's Reset), by the same path as the film look's hints"""
    h = lambda tag, moves: hint_steps(ctx, d, tag, moves)
    s = press("ok", 1500) + press("ok", 1500)
    s += h("vivid0", press("down", 1500))                                          # 5374 at 0: none
    s += h("vivid1", turn("main", 1, 1500))                                        # a hue +1: Reset
    s += h("vivid0b", turn("main", -1, 1500))                                      # back to 0: none
    s += h("curve0", press("down", 1500))                                          # 5375 at 0: none
    s += h("curve1", turn("sub", 1, 1500))                                         # Hi +1: Reset
    s += turn("sub", -1, 1500) + hint_pic_reads() + press("ok", 2000) + [{"token": "WAIT:1500"}]
    return s


def film_frame(ctx, d: Path) -> list[dict]:
    """filmframe: the touch panel off (setting 425 = 0, where the camera's Color Creator draws no frame): the frame with
    every hint of ours all the same - the look's Add, the curve's Reset; none at the curve's reset values; then the
    camera's Color Creator keeps its own rule - no frame with its Reset while 425 = 0, the frame once 425 = 1"""
    h = lambda tag, moves: hint_steps(ctx, d, tag, moves)
    s = [{"token": "SET:425=0", "max": 600}, {"token": "GET:425", "max": 600}]
    s += press("ok", 1500) + press("ok", 1500) + turn("sub", 1, 900) + turn("sub", 1, 2500)   # the slot (Ektar)
    s += h("add", press("down", 2000))                                             # 5029: Add, framed
    s += goto(5375, "down")
    s += h("curve1", turn("sub", 1, 2000))                                         # Hi +1: Reset, framed
    s += h("curve0", turn("sub", -1, 2000))                                        # back: none, no frame
    s += hint_pic_reads()
    s += goto(5029, "up") + press("up", 1500) + pick(111, 21, "sub", -1, 900)       # the strip: the camera's Color Creator
    s += goto(5029, "down")
    s += stock_frame(ctx, d, "cc0", turn("sub", 2, 2000))                          # its Reset, 425 = 0: no frame
    s += [{"token": "SET:425=1", "max": 600}]
    s += stock_frame(ctx, d, "cc1", turn("main", 1, 2000))                         # 425 = 1: the frame
    s += turn("main", -1, 1500) + turn("sub", -2, 1500) + press("ok", 2000) + [{"token": "WAIT:2000"}]
    return s


def stock_frame(ctx, d: Path, tag: str, moves: list[dict]) -> list[dict]:
    """The moves on the camera's Color Creator item with the layout widgets' picture draws traced"""
    wsl = d.resolve().as_posix()
    return ([{"debug": {"id": f"ts_{tag}", "op": "trace", "exec": f"{wsl}/draw_stock_{tag}.jsonl", "format": "jsonl",
                        "filter": {"exec": {"pcs": WIDGET_DRAW}}}, "max": 200}] + moves +
            [{"debug": {"id": f"tsoff_{tag}", "op": "trace", "off": True}, "max": 200}, {"frame": f"stock_{tag}.png"}])


def stock_frame_draws(d: Path, tag: str, obj: int) -> tuple[int, int]:
    """(the frame's draws, every picture draw) of a stock_frame window"""
    f, n, k = d / f"draw_stock_{tag}.jsonl", 0, 0
    for line in (f.read_text().splitlines() if f.exists() else []):
        o = json.loads(line)
        if int(o["pc"], 16) == 0x60d4e1ca:
            k += 1
            n += int(o["d0"], 16) == obj
    return n, k


def film_frame_check(res: dict, reads: dict, d: Path) -> None:
    hints_check(res, reads, d, {"add": (KIND_ADD, HINT_ADD, None), "curve1": (KIND_RESET, HINT_STOCK, None),
                                "curve0": (KIND_NONE, 0, None)})
    obj = int.from_bytes(bytes.fromhex(reads.get(f"hpic{FRAME_PIC}") or "00000000"), "little")
    res["stock_frames"] = {t: stock_frame_draws(d, t, obj) for t in ("cc0", "cc1")}
    f = res["stock_frames"]
    res["ok"] = res["ok"] and f["cc0"][0] == 0 and f["cc0"][1] > 0 and f["cc1"][0] > 0


# The place of the hint (the camera's Reset button: the touch handler's action 9)
TOUCH_XY = (551, 401)


def film_touch(ctx, d: Path) -> list[dict]:
    """filmtouch: the look's item with the hint Add, a touch on it with the UI's writes traced (writes.jsonl), then two
    keys down. Short: the screen closes by itself 8 s after the last key"""
    x, y = TOUCH_XY
    get = [{"token": f"GET:{i}", "max": 2000} for i in (ITEM, 615, 616)]
    s = press("ok", 1500) + press("ok", 1500) + turn("sub", 1, 900) + turn("sub", 1, 2500) + goto(5029, "down")
    s += get + edp(ctx, "t_start")
    s += [{"debug": {"id": "tw", "op": "trace", "exec": f"{d.resolve().as_posix()}/writes.jsonl", "format": "jsonl",
                     "filter": {"exec": {"pcs": UI_WRITES}}}, "max": 200},
          {"input": {"type": "touch", "action": "down", "x": x, "y": y}, "max": 1500}, {"token": "WAIT:150"},
          {"input": {"type": "touch", "action": "up", "x": x, "y": y}, "max": 1500}, {"token": "WAIT:1500"},
          {"debug": {"id": "twoff", "op": "trace", "off": True}, "max": 200}, {"frame": "touched.png"}]
    s += get + edp(ctx, "t_after") + press("down", 1000) + get[:1] + press("down", 1000) + get[:1]
    return s + press("ok", 2000)


def film_touch_check(res: dict, log: str, reads: dict, d: Path) -> None:
    """filmtouch: the screen open, nothing written, the item, the dials' cells and the entry drawn as before; the
    items after the keys are only reported (the firmware's column in its touch state takes them, docs/platform/om5m2/ui.md)"""
    gets = [(int(a), int(b)) for a, b in re.findall(r'"get":\{"id":(\d+),"value":(-?\d+)\}', log)]
    states = re.findall(r'"token":"GET:2148".*?"state_after":"([^"]*)"', log)
    seq = [v for i, v in gets if i in (ITEM, 615, 616)][-8:]
    f = d / "writes.jsonl"
    wrote = sorted({int(json.loads(x)["d0"], 16) & 0xffff for x in (f.read_text().splitlines() if f.exists() else [])})
    a, b = (edp_words(reads, f"t_{t}") for t in ("start", "after"))
    drawn = [[w[EDP_MODE], hex(w[EDP_INDEX])] if len(w) > EDP_INDEX else None for w in (a, b)]
    res["touch"] = {"cells": seq, "states": [x.split("/")[-1] for x in states[-4:]], "wrote": wrote, "drawn": drawn}
    ok = (f.exists() and len(seq) == 8 and seq[0:3] == seq[3:6] and seq[0] == 5029 and wrote == [] and None not in drawn and
          drawn[0] == drawn[1] and all("DIRECT_PICTUREMODE_ART" in x for x in states[-4:]))
    res["touch_ok"] = ok
    res["ok"] = res["ok"] and ok


EDP_WORDS = 48                                             # editor.c's block: its words
EDP_MLIST, EDP_FULL = 32, 35                              # ... core.draw's: the drawing published, the kind tables swapped
EDP_FSUM = 25                                              # ... the slot's summary (6 words with its zero)
EDP_MODE, EDP_VALUE, EDP_INDEX, EDP_FAV = 4, 5, 14, 24    # editor.c's drv_edp_shared words: the mode, the editor's
EDP_LOOK, EDP_LOOK_LEVEL, EDP_LOOK_CURVE, EDP_LOOK_FAV = 4, 5, 7, 10   # value, the entry | count << 16, the favourites row


def edp(ctx, tag: str) -> list[dict]:
    """What the screen draws now: editor.c's block (the mode, the values the item handler last put there)"""
    return [read(f"edp_{tag}", ctx.symbol("drv_edp_shared"), 4 * EDP_WORDS)]


def edp_words(reads: dict, tag: str) -> list[int]:
    b = bytes.fromhex(reads.get(f"edp_{tag}") or "")
    return [int.from_bytes(b[4 * i:4 * i + 4], "little") for i in range(len(b) // 4)]


def fav_word(entry: int, slot: int, count: int) -> int:
    """EDP_FAV: the slot's entry (0xff none) | the slot shown (0 "-") << 8 | the slots << 16"""
    return entry | slot << 8 | count << 16


def film_fav(ctx, d: Path) -> list[dict]:
    """The favourites row (case filmfav): Ektar (1), Portra 400 (2), Tri-X (3), favorites = 2. The probe's hits after
    every INFO; the row memory (GET:2148), the hint word and what the row draws after the moves that change them"""
    dbg = lambda i, op, **kw: {"debug": {"id": i, "op": op, **kw}, "max": 300}
    hits = lambda tag: [dbg(f"hits_{tag}", "hits")]
    item = lambda name: [{"token": "GET:2148", "max": 2000}, {"frame": f"fav_{name}.png"}]
    hint = lambda tag: [read(f"hint_{tag}", HINT_WORD, 4)]
    s = [dbg("probe", "probe", pcs=[hex(F_COLUMN), hex(ITEM_REDRAW)])]
    s += press("ok", 1500) + press("ok", 1500)
    s += turn("sub", 1, 900) + turn("sub", 1, 2500)                                # Natural -> Vivid -> the slot (Ektar)
    s += press("down", 1500) + item("cc") + hint("start") + hits("start")
    s += press("info", 2500) + item("add1") + hint("add1") + hits("add1")         # added: the row comes, Added
    s += press("info", 2500) + hint("again") + hits("again")                      # already
    down2, up2 = optics_row("bloom"), goto(5029, "up")                             # 5029 <-> Bloom (the curve between)
    s += down2 + turn("main", 1, 2000) + up2 + hint("bloom")                      # Ektar, Bloom 1: no slot, Add
    s += down2 + turn("main", -1, 2000) + up2 + hint("bloom0")                    # Bloom 0: slot 1 again, Added
    s += turn("sub", -1, 3000) + hint("portra")                                   # Portra 400: Add
    # a step to Ektar (slot 1) and back: Added at once - the step's own redraw takes the new entry's slot from the
    # module's match_of (its answer to the step comes after the redraw, and nothing draws the item again)
    s += turn("sub", 1, 3000) + hint("stepback") + turn("sub", -1, 3000)
    s += press("info", 2500) + hint("add2") + hits("add2")                        # added, full: Added
    s += turn("sub", -1, 3000) + press("info", 2500) + hint("full")               # Tri-X: full
    s += press("up", 2500) + item("row") + hint("row") + edp(ctx, "row")          # onto the row: slot 1 (Ektar) in force
    s += turn("main", 1, 3000) + hint("slot2") + edp(ctx, "slot2")                # slot 2 (Portra 400)
    s += turn("sub", -1, 3000) + item("row2") + hits("pre_rm")                    # slot 1 again
    s += press("info", 3000) + hint("rm1") + edp(ctx, "rm1") + hits("rm1")        # removed, the next (Portra) loaded
    s += press("info", 3000) + item("rm2") + hint("rm2") + edp(ctx, "rm2") + hits("rm2")   # the last: the look's item,
    s += press("down", 1500) + item("after") + edp(ctx, "after")                   # the working set Tri-X: its filter row
    s += turn("sub", -1, 2000) + press("info", 2000) + turn("main", 1, 2000)      # Ye 2; INFO: nothing; level 3
    s += press("up", 1500) + hits("pre_add3") + press("info", 3000) + item("add3") + hits("add3")   # Tri-X, Ye 3 added
    s += press("ok", 2000) + [{"frame": "fav_end.png"}, dbg("probe_off", "probe"), {"token": "WAIT:3000"}]
    return s


def film_fav_again(ctx, d: Path) -> list[dict]:
    """filmfavagain: the strip at the restored look (Tri-X Ye 3, slot 1), down to the row: slot 1 shown and put in force
    (the working set's equal); a step with the one slot equal to the state loads nothing"""
    return (press("ok", 1500) + press("ok", 2000) + press("down", 1500) + [{"token": "GET:2148", "max": 2000}] +
            [read("hint_dash", HINT_WORD, 4)] + edp(ctx, "again") + turn("main", 1, 3000, "favagain_slot.png") +
            [read("hint_slot", HINT_WORD, 4)] + press("ok", 2000) + [{"token": "WAIT:2000"}])


def film_fav_fast(ctx, d: Path) -> list[dict]:
    """filmfavfast: a live hand - steps and keys 0.1 s apart; what is drawn read after each (editor.c's block)"""
    hint = lambda tag: [read(f"hint_{tag}", HINT_WORD, 4)]
    get = [{"token": "GET:2148", "max": 2000}]
    s = press("ok", 1500) + press("ok", 1500) + turn("sub", 1, 900) + turn("sub", 1, 2500)   # the slot (Ektar)
    s += press("down", 1500) + press("info", 2000)                                 # slot 1 Ektar
    s += turn("sub", -1, 2000) + press("info", 2000)                               # slot 2 Portra 400
    s += turn("sub", -1, 2000) + press("info", 2000)                               # slot 3 Tri-X
    s += press("down", 1500) + edp(ctx, "flt") + press("down", 1500) + edp(ctx, "curve_mono")   # Tri-X: the row, the curve
    s += goto(5029, "up") + turn("sub", 1, 100) + press("down", 100) + edp(ctx, "live")   # Portra, at once down: the curve
    s += [{"token": "WAIT:1500"}] + goto(5029, "up")
    s += press("up", 1500) + edp(ctx, "row_in") + hint("row_in")                   # the row: slot 2 (the working set)
    s += turn("main", 1, 100) + turn("main", 1, 100) + edp(ctx, "fast_now")        # 3, then 1 (round): shown at once
    s += [{"token": "WAIT:2500"}] + edp(ctx, "fast")                               # in force: slot 1 only
    s += press("down", 1500)                                                       # the working set back: Portra
    s += press("down", 1500) + turn("main", 1, 2000) + goto(5029, "up") + hint("edited")   # its curve edited: no slot
    s += press("up", 2500) + edp(ctx, "back")                                      # onto the row: slot 1 (last chosen)
    s += press("info", 3000) + edp(ctx, "rm1") + hint("rm1")                       # removed, Portra (now 1) loaded
    s += turn("main", -1, 2500) + press("info", 3000) + edp(ctx, "rm2")            # slot 2 (Tri-X), removed: round to 1
    s += press("down", 1500) + press("down", 1500) + turn("main", 1, 2000)         # Portra back, its curve: no slot
    s += goto(5029, "up") + turn("sub", -1, 2000)                                  # the working set Tri-X (no slot)
    s += press("up", 2500) + edp(ctx, "one")                                       # one slot: onto the row, in force
    s += turn("main", 1, 2500) + press("info", 3000) + get + edp(ctx, "rm3")       # a step: nothing; the last removed
    s += press("down", 1500) + get + edp(ctx, "flt_row")                          # Tri-X's filter row
    s += turn("sub", -1, 1500)                                                     # Ye 2
    s += [x for _ in range(6) for x in turn("main", 1, 300)]                      # up six times: level 3, the cell at 5
    s += turn("sub", -1, 1500) + turn("main", -1, 1200) + turn("main", -1, 1200)   # Or 3, 2, 1
    s += turn("sub", 1, 1500) + turn("main", 1, 1200) + turn("main", 1, 1500)      # Ye 1; up twice at the cell's end: 3
    s += edp(ctx, "lvl3") + turn("sub", 1, 1500) + turn("sub", -1, 2000) + edp(ctx, "lvl_none")   # none, Ye: level 2
    s += goto(5029, "up") + press("info", 2500)                                    # Tri-X Ye 2 added (kept)
    s += press("up", 1500) + press("up", 1500) + turn("sub", -1, 2500)            # the strip: the look left
    s += press("ok", 2000) + [{"token": "WAIT:2000"}]
    return s


ITEM_CC, ITEM_FAV_ID = 5029, 5354      # the look's item (Color Creator's), the favourites row (pictprof.c ITEM_FAV)


def draw_window(ctx, d: Path, tag: str, moves: list[dict]) -> list[dict]:
    """The moves with the items' redraws (ITEM_REDRAW: d1 the item - 6) and the widgets' picture draws traced
    (draw_win_<tag>.jsonl), then the frame, the cell of the item under the cursor and editor.c's block"""
    wsl = d.resolve().as_posix()
    on = [{"debug": {"id": f"tw_{tag}", "op": "trace", "exec": f"{wsl}/draw_win_{tag}.jsonl", "format": "jsonl",
                     "filter": {"exec": {"pcs": WIDGET_DRAW + [hex(ITEM_REDRAW)]}}}, "max": 200}]
    off = [{"debug": {"id": f"twoff_{tag}", "op": "trace", "off": True}, "max": 200}]
    return (on + moves + off + [{"frame": f"win_{tag}.png"}, {"token": "GET:2148", "max": 2000}] +
            [read(f"hint_{tag}", HINT_WORD, 4)] + edp(ctx, f"w_{tag}"))


def drawn_window(d: Path, tag: str) -> tuple[list[int], int]:
    """A window's trace: the items redrawn (in order, no repeats in a row) and the number of widget picture draws"""
    f, items, pics = d / f"draw_win_{tag}.jsonl", [], 0
    for line in (f.read_text().splitlines() if f.exists() else []):
        o = json.loads(line)
        pc = int(o["pc"], 16)
        if pc == ITEM_REDRAW:
            item = (int(o["d1"], 16) & 0xffff) + 6
            if not items or items[-1] != item:
                items.append(item)
        elif pc == int(WIDGET_DRAW[1], 16):
            pics += 1
    return items, pics


def png_rgb(path: Path) -> tuple[int, int, bytes] | None:
    """An 8-bit RGB PNG (the emulator's frames): width, height, the rows' pixels without the filter bytes"""
    if not path.exists():
        return None
    b, at, idat, w = path.read_bytes(), 8, b"", 0
    while at < len(b):
        n, kind = struct.unpack(">I4s", b[at:at + 8])
        if kind == b"IHDR":
            w, h, depth, colour = struct.unpack(">IIBB", b[at + 8:at + 18])
            if depth != 8 or colour != 2:
                return None
        elif kind == b"IDAT":
            idat += b[at + 8:at + 8 + n]
        at += 12 + n
    raw, stride, out, prev = zlib.decompress(idat), 3 * w, bytearray(), bytearray(3 * w)
    for y in range(h):
        f, row = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = row[i - 3] if i >= 3 else 0
            c = prev[i - 3] if i >= 3 else 0
            if f == 1:
                row[i] = (row[i] + a) & 255
            elif f == 2:
                row[i] = (row[i] + prev[i]) & 255
            elif f == 3:
                row[i] = (row[i] + (a + prev[i]) // 2) & 255
            elif f == 4:
                p = a + prev[i] - c
                pa, pb, pc = abs(p - a), abs(p - prev[i]), abs(p - c)
                row[i] = (row[i] + (a if pa <= pb and pa <= pc else prev[i] if pb <= pc else c)) & 255
        out += row
        prev = row
    return w, h, bytes(out)


COL_X, COL_TOP, COL_ROW = 4, 60, 60     # the frame's column of items: a pixel left of the icons, the first row, its pitch


def cursor_row(path: Path) -> int | None:
    """The row of the column the cursor's band (green) covers in a frame: 0 the strip, 1 the next and on"""
    img = png_rgb(path)
    if not img:
        return None
    w, h, px = img
    for k in range(6):
        y = COL_TOP + COL_ROW * k + COL_ROW // 2
        r, g, b = px[3 * (y * w + COL_X):3 * (y * w + COL_X) + 3]
        if g > 80 and g > r and b < 40:             # the band (110, 133, 1); the column grey, the icons white
            return k
    return None


def film_fav_draw(ctx, d: Path) -> list[dict]:
    """filmfavdraw: INFO and nothing after it - what the screen draws within 0.8 s of the key (the module answers in
    10-15 ms on the camera)"""
    w = lambda tag, moves: draw_window(ctx, d, tag, moves)
    s = press("ok", 1500) + press("ok", 1500) + turn("sub", 1, 900) + turn("sub", 1, 2500)   # the slot (Ektar)
    s += press("down", 1500)                                                       # the look's item
    s += w("ctl", turn("sub", -1, 800)) + turn("sub", 1, 2000)                     # the trace's control: a step draws
    s += w("add", press("info", 600))                                              # the first slot: the row comes
    s += [{"token": "WAIT:1500"}] + turn("sub", -1, 2500) + press("info", 2500)    # Portra 400: slot 2
    s += press("up", 2500)                                                         # the row: slot 2 (the state)
    s += w("rm1", press("info", 600))                                              # slot 2 removed: slot 1 loaded
    s += [{"token": "WAIT:1500"}]
    s += w("rm0", press("info", 600))                                              # the last: the row goes
    s += [{"token": "WAIT:1500"}] + press("ok", 2000) + [{"token": "WAIT:2000"}]
    return s


def film_fav_draw_check(res: dict, log: str, reads: dict, d: Path) -> None:
    """filmfavdraw: each window after INFO redrew the item under the cursor and drew widgets (the control: a step on the
    look's item does), the frame shows the cursor's row - the look's item under the new favourites row (row 2), the row
    (1), the look's item with the row gone (1) - and editor.c's block what the module answered"""
    cells = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)][-4:]
    win, tags = {}, ("ctl", "add", "rm1", "rm0")
    for t, cell in zip(tags, cells + [0] * (4 - len(cells))):
        items, pics = drawn_window(d, t)
        x = edp_words(reads, f"w_{t}")
        hint = int.from_bytes(bytes.fromhex(reads.get(f"hint_{t}") or "00000000"), "little")
        win[t] = {"items": items, "pics": pics, "cell": cell, "hint": hint, "row": cursor_row(d / f"win_{t}.png"),
                  "edp": [x[EDP_MODE], hex(x[EDP_INDEX]), hex(x[EDP_FAV]), x[EDP_HINT] & 0xff]
                  if len(x) > EDP_FAV else None}
    res["windows"] = win
    ok = len(cells) == 4 and all(win[t]["edp"] and win[t]["pics"] for t in tags)
    if ok:
        a, r1, r0 = (win[t]["edp"] for t in ("add", "rm1", "rm0"))
        ok = (win["ctl"]["items"] == [ITEM_CC] and
              win["add"]["items"] == [ITEM_CC] and win["add"]["row"] == 2 and win["add"]["cell"] == ITEM_CC and
              win["add"]["hint"] == HINT_ADDED and a[3] == KIND_ADDED and
              win["rm1"]["items"] == [ITEM_FAV_ID] and win["rm1"]["row"] == 1 and r1[0] == EDP_LOOK_FAV and
              r1[2] == hex(fav_word(0, 1, 1)) and win["rm1"]["hint"] == HINT_DEL and r1[3] == KIND_DEL and
              win["rm0"]["items"] == [ITEM_CC] and win["rm0"]["row"] == 1 and win["rm0"]["cell"] == ITEM_CC and
              r0[0] == EDP_LOOK and int(r0[1], 16) & 0xffff == 1 and win["rm0"]["hint"] == HINT_ADD and
              r0[3] == KIND_ADD)
    res["windows_ok"] = ok
    res["ok"] = res["ok"] and ok


def film_fav_strip(ctx, d: Path) -> list[dict]:
    """filmfavstrip: the strip's step onto the look, at once down: the favourites row (5354), not the look's item"""
    # the emulator keeps no picture mode between sessions: the strip opens at Natural, two steps left is the look's slot
    return (press("ok", 1500) + press("ok", 2000) + turn("sub", 1, 1500) + turn("sub", 1, 300) +
            [{"frame": "strip_look.png"}] + press("down", 1500) + [{"frame": "strip_row.png"}] +
            [{"token": "GET:2148", "max": 2000}] + edp(ctx, "strip") + press("ok", 2000) + [{"token": "WAIT:2000"}])


def film_fav_over(ctx, d: Path) -> list[dict]:
    """filmfavover: a slot is an overlay - the working set and every preset's own edits untouched by a visit to the row"""
    hint = lambda tag: [read(f"hint_{tag}", HINT_WORD, 4)]
    get = [{"token": "GET:2148", "max": 2000}]
    s = press("ok", 1500) + press("ok", 1500) + turn("sub", 1, 900) + turn("sub", 1, 2500)   # the slot (Ektar)
    s += press("down", 1500) + turn("sub", -1, 2500)                               # Portra 400
    s += optics_row("bloom") + turn("main", 1, 2000) + goto(5029, "up")            # Bloom 1
    s += press("info", 2500) + hint("added")                                       # slot 1: Portra, Bloom 1 (Added)
    s += optics_row("bloom") + turn("main", 1, 2000) + goto(5029, "up") + hint("own2")    # its own Bloom 2: Add
    s += turn("sub", -1, 2500)                                                     # Tri-X
    s += press("down", 1500) + turn("sub", -1, 1500)                               # its Color + Level row: Ye 2
    s += goto(5375, "down") + turn("sub", 1, 2000)                                 # its curve: Hi +1
    s += goto(5029, "up") + hint("work") + edp(ctx, "work")                        # the working set: no slot, Add
    s += press("up", 2500) + get + hint("on") + edp(ctx, "on")                     # the row: slot 1 in force
    s += press("down", 2500) + get + hint("back") + edp(ctx, "back")               # the look's item: Tri-X back
    s += press("down", 1500) + get + edp(ctx, "flt")                               # its Color + Level row: Ye 2
    s += goto(5029, "up") + turn("sub", 1, 2500) + hint("portra") + edp(ctx, "portra")   # Portra: its own Bloom 2
    s += turn("sub", -1, 2500) + press("up", 2500) + get + edp(ctx, "on2")         # Tri-X; the row: slot 1 in force
    s += press("ok", 2000) + [{"token": "WAIT:2000"}]                              # the screen closed on the row
    return s


def film_fav_lens(ctx, d: Path) -> list[dict]:
    """filmfavlens: Ektar (lens_default soft 2) on the look's item, added, then the row: what each draws"""
    item = lambda name: [{"token": "GET:2148", "max": 2000}, {"frame": f"favlens_{name}.png"}]
    s = press("ok", 1500) + press("ok", 1500) + turn("sub", 1, 900) + turn("sub", 1, 2500)   # the slot (Ektar)
    s += press("down", 1500) + item("look") + edp(ctx, "look")                    # the look's item: Ektar, 1 / 3
    s += press("info", 2500) + item("added") + edp(ctx, "added")                  # added: the row comes (Added)
    s += press("up", 2500) + item("row") + edp(ctx, "row")                        # the row: slot 1, "LSo2"
    s += press("ok", 2000) + [{"token": "WAIT:2000"}]
    return s


def fav_sum_text(words: list[int]) -> str:
    """EDP_FSUM..: the summary's bytes up to its zero (DRV_FAV_SUM_WORDS words)"""
    b = b"".join(w.to_bytes(4, "little") for w in words[EDP_FSUM:EDP_FSUM + 6])
    return b.split(b"\0")[0].decode("ascii", "replace")


def film_fav_over_check(res: dict, log: str, reads: dict, card: Card, d: Path) -> None:
    """filmfavover: what was drawn at each move, the row memory, the hints; a debug build: the EXIF text given last
    (the screen closed on the row) is the slot's - its file and its Bloom 1"""
    w = {t: edp_words(reads, t) for t in ("work", "on", "back", "flt", "portra", "on2")}
    res["drawn"] = {t: [x[EDP_MODE], hex(x[EDP_VALUE]), hex(x[EDP_INDEX]), hex(x[EDP_FAV])] for t, x in w.items()
                    if len(x) > EDP_FAV}
    res["drawn_ok"] = (all(len(x) > EDP_FAV for x in w.values()) and
                       w["work"][EDP_MODE] == EDP_LOOK and w["work"][EDP_INDEX] & 0xffff == 2 and
                       # on the row: the slot (Portra, 1 of 1)
                       w["on"][EDP_MODE] == EDP_LOOK_FAV and w["on"][EDP_FAV] == fav_word(1, 1, 1) and
                       w["back"][EDP_MODE] == EDP_LOOK and w["back"][EDP_INDEX] & 0xffff == 2 and
                       w["flt"][EDP_MODE] == EDP_LOOK_LEVEL and w["flt"][EDP_VALUE] & 0xffff == 1 | 2 << 8 and
                       w["portra"][EDP_MODE] == EDP_LOOK and w["portra"][EDP_INDEX] & 0xffff == 1 and
                       w["on2"][EDP_MODE] == EDP_LOOK_FAV and w["on2"][EDP_FAV] == fav_word(1, 1, 1))
    res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
    res["items_ok"] = res["items"][-4:] == [111, 5029, 111, 111]
    res["hints"] = {k[5:]: int.from_bytes(bytes.fromhex(v), "little") for k, v in reads.items() if k.startswith("hint_") and v}
    res["hints_ok"] = res["hints"] == {"added": HINT_ADDED, "own2": HINT_ADD, "work": HINT_ADD, "on": HINT_DEL,
                                       "back": HINT_ADD, "portra": HINT_ADD}
    try:
        text = (card.get("OMKIT/LOG", "CORE.LOG") or b"").decode("ascii", "replace")
    except SystemExit:
        text = ""
    exif = re.findall(r"EXIF UserComment: (FILMLOOK \S+ CRC \S+(?: E[^']*)?)", text)
    res["exif"] = exif[-1] if exif else None
    if re.search(r"OMKit core \S+ release \(", text):
        res["exif_ok"] = not exif            # a release build: no lines of the debug level
    else:
        res["exif_ok"] = bool(exif) and exif[-1].startswith("FILMLOOK PORTRA400.ISP CRC ") and " o=1,0" in exif[-1]
    res["ok"] = res["ok"] and res["drawn_ok"] and res["items_ok"] and res["hints_ok"] and res["exif_ok"]


def film_fav_pass(ctx, d: Path) -> list[dict]:
    """filmfavpass: over the favourites row without a stop, then a step away and back before its slot is loaded"""
    fast = lambda key: [{"input": {"type": "key", "id": key, "action": "down"}}, {"token": "WAIT:60"},
                        {"input": {"type": "key", "id": key, "action": "up"}}, {"token": "WAIT:60"}]
    get = [{"token": "GET:2148", "max": 2000}]
    s = press("ok", 1500) + press("ok", 1500) + turn("sub", 1, 900) + turn("sub", 1, 2500)   # the slot (Ektar)
    s += press("down", 1500) + optics_row("bloom") + turn("main", 1, 2000) + goto(5029, "up")   # Bloom 1
    s += press("info", 2500)                                                       # slot 1
    s += optics_row("bloom") + turn("main", -1, 2000) + goto(5029, "up")           # Bloom 0: the working set, no slot
    s += fast("up") + fast("up") + fast("down") + edp(ctx, "passed") + fast("down")   # to the strip and back
    s += [{"token": "WAIT:2000"}] + get + edp(ctx, "look")
    s += optics_row("bloom") + turn("main", 1, 2000) + goto(5029, "up")            # Bloom from 0: 1
    s += turn("sub", -1, 2500) + press("info", 2500)                               # Portra 400: slot 2
    s += fast("up") + turn("main", 1, 40) + turn("main", -1, 2500) + edp(ctx, "stay")   # its slot, away and back at once
    s += turn("main", 1, 2500) + edp(ctx, "slot1")                                 # slot 1 in force
    s += fast("up") + turn("sub", -1, 2000) + turn("sub", 1, 3000)                 # the strip, off the look at once; back
    s += press("ok", 2000) + [{"token": "WAIT:2000"}]
    return s


def film_fav_pass_check(res: dict, log: str, reads: dict) -> None:
    """filmfavpass: the row drawn while passed over (slot 1 of 1), the look's item after it, the row's slots"""
    w = {t: edp_words(reads, t) for t in ("passed", "look", "stay", "slot1")}
    res["drawn"] = {t: [x[EDP_MODE], hex(x[EDP_INDEX]), hex(x[EDP_FAV])] for t, x in w.items() if len(x) > EDP_FAV}
    res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
    res["ok"] = (res["ok"] and all(len(x) > EDP_FAV for x in w.values()) and res["items"][-1:] == [5029] and
                 w["passed"][EDP_MODE] == EDP_LOOK_FAV and w["passed"][EDP_FAV] == fav_word(0, 1, 1) and
                 w["look"][EDP_MODE] == EDP_LOOK and w["look"][EDP_INDEX] & 0xffff == 0 and
                 w["stay"][EDP_MODE] == EDP_LOOK_FAV and w["stay"][EDP_FAV] == fav_word(1, 2, 2) and
                 w["slot1"][EDP_FAV] == fav_word(0, 1, 2))


def film_fav_boot(ctx, d: Path) -> list[dict]:
    """filmfavboot: the picture mode screen opened (the strip), down onto the row, down to the look's item"""
    return (press("ok", 1500) + press("ok", 2000) + press("down", 2000) + edp(ctx, "down1") + press("down", 2000) +
            edp(ctx, "down2") + press("ok", 2000) + [{"token": "WAIT:2000"}])


def film_fav_check(res: dict, log: str, reads: dict, d: Path) -> None:
    """filmfav: the row memory after the moves, the column made again only when the row comes or goes, the hint word,
    what the row draws"""
    res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
    tags = ("cc", "add1", "row", "row2", "rm2", "after", "add3")
    it = dict(zip(tags, res["items"][-len(tags):])) if len(res["items"]) >= len(tags) else {}
    # 2148 as stored: the strip (111) for the rows of ours (pictprof.c's row memory gives the UI their items); after the
    # last slot removed on the row the look's item 5029 is stored (the UI object's write), as the camera keeps it over a
    # power-off (the emulator keeps no settings of this body between sessions) - the next step down is Tri-X's filter row
    res["items_ok"] = (bool(it) and all(it[t] == 5029 for t in ("cc", "add1", "add3", "rm2")) and
                       it["after"] == it["row"] == it["row2"] == 111)
    counts = {}
    rec = d / "run.jsonl"
    for line in (rec.read_text(encoding="utf-8", errors="replace").splitlines() if rec.exists() else []):
        o = json.loads(line)
        i = (o.get("debug") or {}).get("id", "")
        if i.startswith("hits_"):
            pcs = [int(h["pc"], 16) + FW_DISASM for h in (o.get("r") or {}).get("hits", []) if h.get("kind") == "pc"]
            counts[i[5:]] = pcs.count(F_COLUMN)
    res["hits"] = counts
    want = {"add1": 1, "again": 0, "add2": 0, "rm1": 0, "rm2": 1, "add3": 1}
    res["hits_ok"] = all(counts.get(t) == n for t, n in want.items())
    res["hints"] = {k[5:]: int.from_bytes(bytes.fromhex(v), "little") for k, v in reads.items() if k.startswith("hint_") and v}
    # added, the list full and the state the new slot: Added (the owner: Full only for a state no slot has)
    want = {"start": HINT_ADD, "add1": HINT_ADDED, "again": HINT_ADDED, "bloom": HINT_ADD, "bloom0": HINT_ADDED,
            "portra": HINT_ADD, "stepback": HINT_ADDED, "add2": HINT_ADDED, "full": HINT_FULL, "row": HINT_DEL,
            "slot2": HINT_DEL, "rm1": HINT_DEL, "rm2": HINT_ADD}
    res["hints_ok"] = all(res["hints"].get(t) == v for t, v in want.items())
    w = {t: edp_words(reads, t) for t in ("row", "slot2", "rm1", "rm2", "after")}
    res["drawn"] = {t: [hex(x[EDP_MODE]), hex(x[EDP_FAV])] for t, x in w.items() if len(x) > EDP_FAV}
    res["drawn_ok"] = (all(len(x) > EDP_FAV for x in w.values()) and
                       w["row"][EDP_MODE] == EDP_LOOK_FAV and w["row"][EDP_FAV] == fav_word(0, 1, 2) and
                       w["slot2"][EDP_FAV] == fav_word(1, 2, 2) and w["rm1"][EDP_FAV] == fav_word(1, 1, 1) and
                       w["rm2"][EDP_MODE] == EDP_LOOK and w["rm2"][EDP_INDEX] & 0xffff == 2 and
                       w["after"][EDP_MODE] == EDP_LOOK_LEVEL)
    res["ok"] = res["ok"] and res["items_ok"] and res["hits_ok"] and res["hints_ok"] and res["drawn_ok"]


def film_fav_fast_check(res: dict, log: str, reads: dict, d: Path) -> None:
    """filmfavfast: what each step left drawn (editor.c's block) and the hints"""
    w = {t: edp_words(reads, t) for t in ("flt", "curve_mono", "live", "row_in", "fast_now", "fast", "back", "rm1", "rm2",
                                          "one", "rm3", "flt_row", "lvl3", "lvl_none")}
    res["drawn"] = {t: [x[EDP_MODE], hex(x[EDP_VALUE]), hex(x[EDP_FAV])] for t, x in w.items() if len(x) > EDP_FAV}
    if not all(len(x) > EDP_FAV for x in w.values()):
        res["drawn_ok"] = False
    else:
        res["drawn_ok"] = (w["flt"][EDP_MODE] == EDP_LOOK_LEVEL and w["curve_mono"][EDP_MODE] == EDP_LOOK_CURVE and
                           w["live"][EDP_MODE] == EDP_LOOK_CURVE and
                           w["row_in"][EDP_MODE] == EDP_LOOK_FAV and w["row_in"][EDP_FAV] == fav_word(1, 2, 3) and
                           w["fast_now"][EDP_FAV] == fav_word(0, 1, 3) and w["fast"][EDP_FAV] == fav_word(0, 1, 3) and
                           w["back"][EDP_FAV] == fav_word(0, 1, 3) and w["rm1"][EDP_FAV] == fav_word(1, 1, 2) and
                           w["rm2"][EDP_FAV] == fav_word(1, 1, 1) and w["one"][EDP_FAV] == fav_word(1, 1, 1) and
                           w["rm3"][EDP_MODE] == EDP_LOOK and w["rm3"][EDP_INDEX] & 0xffff == 2 and
                           w["flt_row"][EDP_MODE] == EDP_LOOK_LEVEL and w["lvl3"][EDP_VALUE] & 0xffff == 1 | 3 << 8 and
                           w["lvl_none"][EDP_VALUE] & 0xffff == 1 | 2 << 8)
    res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
    res["items_ok"] = res["items"][-2:] == [5029, 111]
    res["hints"] = {k[5:]: int.from_bytes(bytes.fromhex(v), "little") for k, v in reads.items() if k.startswith("hint_") and v}
    res["hints_ok"] = res["hints"] == {"row_in": HINT_DEL, "edited": HINT_ADD, "rm1": HINT_DEL}
    res["ok"] = res["ok"] and res["drawn_ok"] and res["items_ok"] and res["hints_ok"]


def film_filter_check(res: dict, log: str, card: Card, d: Path) -> None:
    """filmfilter: the row memory after every move, the column remade once on each step that changes it and never on one
    that does not, the item redrawn as often as on a step without the remake; a debug build: every row of the filter the
    module wrote is the host model's on Tri-X's matrix (core's look matrix line of the preset)"""
    res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
    tags = ("cc", "portra", "trix", "row", "cc2", "portra2", "curve", "cc3", "trix2", "row2", "closed", "reopen")
    it = dict(zip(tags, res["items"][-len(tags):])) if len(res["items"]) >= len(tags) else {}
    res["items_ok"] = bool(it) and all(it[t] == 5029 for t in ("cc", "portra", "trix", "cc2", "portra2", "cc3", "trix2")) \
        and it["curve"] == 5375 and it["row"] == it["row2"] and it["row"] not in (5029, 5375)
    counts = {}
    rec = d / "run.jsonl"
    for line in (rec.read_text(encoding="utf-8", errors="replace").splitlines() if rec.exists() else []):
        o = json.loads(line)
        i = (o.get("debug") or {}).get("id", "")
        if i.startswith("hits_"):
            pcs = [int(h["pc"], 16) + FW_DISASM for h in (o.get("r") or {}).get("hits", []) if h.get("kind") == "pc"]
            counts[i[5:]] = (pcs.count(F_COLUMN), pcs.count(ITEM_REDRAW))
    res["hits"] = counts
    want = {"portra": 0, "trix": 1, "portra2": 1, "trix2": 1}
    res["hits_ok"] = (all(t in counts and counts[t][0] == n for t, n in want.items()) and
                      len({counts[t][1] for t in want if t in counts}) == 1)
    try:
        text = (card.get("OMKIT/LOG", "CORE.LOG") or b"").decode("ascii", "replace")
    except SystemExit:
        text = ""
    rows = [tuple(map(int, m.groups())) for m in re.finditer(r"preset 3: filter row (-?\d+) (-?\d+) (-?\d+)", text)]
    steps = [(m.group(1), int(m.group(2))) for m in re.finditer(r"preset 3: filter (\w+), level (\d)", text)]
    first = text.find("preset 3: filter row ")
    mats = re.findall(r"isp: look matrix ([-\d /]+)", text[:first]) if first >= 0 else []
    names = ["none", "Ye", "Or", "R", "G", "GY", "M", "B", "C"]
    if re.search(r"OMKit core \S+ release \(", text):
        res["rows_ok"] = not rows           # a release build: no lines of the debug level, the rows not told
    elif mats and rows:                     # Tri-X's matrix (the last slow change before the filter): each step's row
        p = [int(x) for x in re.findall(r"-?\d+", mats[-1])]
        model = [tuple(filter_rows(p, names.index(f), n)) for f, n in steps if f != "none"]
        res["rows"], res["model"] = sorted(set(rows)), sorted(set(model))
        res["rows_ok"] = res["rows"] == res["model"]
    else:
        res["rows_ok"] = False
    res["ok"] = res["ok"] and res["items_ok"] and res["hits_ok"] and res["rows_ok"]


# The colour profile's rows (profsliders): the firmware's shooting buffer's fields (drv_take_filter's scratch) and its tone
# choice (a0 B: code B+8..11, contrast B+1796, gradation B+1797; a1 a flag byte -> a0 the curve)
S_SIZE, S_MODE, S_SHARP, S_CONTRAST, S_NUMBER = 29600, 28735, 28694, 28700, 28765
TONE_CHOICE = "0x603e7f72"
SLIDER_TONE = [(g, c) for g in (0, 1) for c in (-2, 0, 2)]


def prof_sliders(ctx, d: Path) -> list[dict]:
    """profsliders: the colour profile's Sharpness (item 7) and Contrast (item 8) rows, two steps up each; then, halted, the
    shooting hook on a Natural S and the firmware's tone choice"""
    get = lambda *ids: [{"token": f"GET:{i}", "max": 2000} for i in ids]
    s = press("ok", 1500) + press("ok", 2000) + get(2148)
    s += goto(7) + get(2148)                # past the profile's items (the colour profile's Shading row is hidden)
    s += turn("main", 1) + turn("main", 1) + get(904, 7)
    s += goto(8) + get(2148) + turn("main", 1) + turn("main", 1) + get(908, 8)
    s += press("ok", 2000) + [{"token": "WAIT:2500"}, read("lvblk", ctx.symbol("drv_lv_shared"), 16)]
    s += [{"debug": {"id": "h", "op": "halt"}, "max": 80}]
    s += [{"debug": {"id": "take", "op": "call", "fn": hex(ctx.symbol("drv_take_filter")), "space": "runtime",
                     "frame": [0, 0], "scratch": S_SIZE, "regs": {"d0": "scratch"}, "mem": [[f"scratch+{S_MODE}", "02"]],
                     "read": [[f"scratch+{S_SHARP}", 2], [f"scratch+{S_CONTRAST}", 4], [f"scratch+{S_MODE}", 1],
                              [f"scratch+{S_NUMBER}", 1]]}, "max": 400}]
    for g, c in SLIDER_TONE:
        s += [{"debug": {"id": f"tone_g{g}_c{c}", "op": "call", "fn": TONE_CHOICE, "scratch": 2048,
                         "regs": {"a0": "scratch", "a1": "scratch+2000"},
                         "mem": [["scratch+10", "0b00"], ["scratch+1796", f"{c & 0xff:02x}{g & 0xff:02x}"]]}, "max": 400}]
    s += [{"debug": {"id": "r", "op": "resume"}, "max": 60}]
    return s


def prof_sliders_check(res: dict, log: str, reads: dict, d: Path) -> None:
    """profsliders: the rows' cells, the live view block, the shot's S and the tone choice"""
    gets = [(int(a), int(b)) for a, b in re.findall(r'"get":\{"id":(\d+),"value":(-?\d+)\}', log)]
    res["items"] = [v for i, v in gets if i == 2148]
    res["cells"] = {i: v for i, v in gets if i in (904, 908)}
    calls = {}                              # the record has the whole answers (run.log cuts long lines)
    for line in (d / "run.jsonl").read_text(encoding="utf-8", errors="replace").splitlines():
        try:
            x = json.loads(line)
        except json.JSONDecodeError:
            continue
        if isinstance(x, dict) and (x.get("debug") or {}).get("op") == "call":
            calls[x["debug"]["id"]] = x.get("r") or {}
    lvb = bytes.fromhex(reads.get("lvblk") or "00" * 16)
    res["lv"] = {"mode": lvb[4], "sharp": lvb[6], "contrast": lvb[7]}
    take = calls.get("take", {})
    r = [bytes.fromhex(x.get("hex", "")) for x in take.get("reads", [])]
    res["take"] = ({"sharp": r[0][0], "contrast": r[1][0], "gradation": r[1][2], "mode": r[2][0], "number": r[3][0]}
                   if len(r) == 4 and len(r[1]) == 4 else take.get("error") or take)
    res["tone"] = {k[5:]: (calls.get(k, {}).get("regs") or {}).get("a0") or calls.get(k, {}).get("error")
                   for k in (f"tone_g{g}_c{c}" for g, c in SLIDER_TONE)}
    t = res["tone"]
    res["ok"] = (res["ok"] and res["items"][-2:] == [7, 8] and res["cells"] == {904: 2, 908: 2} and
                 res["lv"] == {"mode": 11, "sharp": 2, "contrast": 2} and
                 res["take"] == {"sharp": 2, "contrast": 2, "gradation": 0, "mode": 11, "number": 1} and
                 len({t["g0_c-2"], t["g0_c0"], t["g0_c2"]}) == 3 and len({t["g1_c-2"], t["g1_c0"], t["g1_c2"]}) == 1)


# filmopticsswitch: the rows' ids (the ids core gives them in the firmware's list, and their items) -> 0 Bloom, 1 Halation
ROW_IDS = {0x7E00: 0, 5372: 0, 0x7E01: 1, 5370: 1}
ROW_PCS = ("drv_emu_row_read", "drv_edp_look", "drv_look_optics")


def film_optics_switch(ctx, d: Path) -> list[dict]:
    """filmopticsswitch: see the case. Traced: drv_emu_row_read (a row's answer: d0 the id, d1 the value), drv_edp_look
    (the entry the UI shows: d1), drv_look_optics (the module's strengths of entry d0)"""
    pcs = [hex(ctx.symbol(n)) for n in ROW_PCS]
    item = lambda: [{"token": "GET:2148", "max": 2000}]
    s = press("ok", 1500) + press("ok", 1500)
    s += turn("sub", 1, 900) + turn("sub", 1, 2500)                                # Natural -> Vivid -> the slot (Portra)
    s += [{"debug": {"id": "trows", "op": "trace", "exec": f"{d.resolve().as_posix()}/rows.jsonl", "format": "jsonl",
                     "filter": {"exec": {"pcs": pcs}}}, "max": 200}]
    s += optics_row("bloom") + item()                                              # Bloom
    s += turn("main", 1) + turn("main", 1) + press("down", 1500) + turn("main", 1)  # Bloom 2, Halation 1
    s += goto(5029, "up") + item() + turn("main", 1, 3000)                         # Tri-X
    s += optics_row("bloom") + item() + press("down", 1500)                        # its Bloom, Halation
    s += goto(5029, "up") + turn("main", -1, 3000)                                 # Portra
    s += optics_row("bloom") + item() + press("down", 1500)
    s += goto(5029, "up") + turn("main", 1, 300) + goto(5375, wait=400)            # Tri-X, at once down
    s += press("down", 400) + item()
    s += [{"token": "WAIT:3000"}, {"debug": {"id": "trowsoff", "op": "trace", "off": True}, "max": 200}]
    s += press("ok", 2000) + [{"token": "WAIT:6000"}]   # the store written
    return s


def switch_report(ctx, d: Path, want: dict) -> dict:
    """filmopticsswitch: the rows' answers after the first dial step, each against the strengths of the entry shown"""
    f = d / "rows.jsonl"
    pcs = [ctx.symbol(n) for n in ROW_PCS]
    # the look's item draws its entry before any step too (drv_look_cc_hint): that first value is no step, and the
    # rows are checked from the first step on
    shown, first, steps, reads, wrong, module = None, None, [], 0, [], []
    for line in (f.read_text().splitlines() if f.exists() else []):
        o = json.loads(line)
        pc, d0, d1 = int(o["pc"], 16), int(o["d0"], 16), int(o["d1"], 16)
        if pc == pcs[1] and shown is None and (first is None or d1 == first):
            first = d1
            continue
        if pc == pcs[1]:
            if d1 != shown:
                steps.append(d1)
            shown = d1
        elif pc == pcs[2]:
            module.append(d0)
        elif pc == pcs[0] and shown is not None and (d0 & 0xFFFF) in ROW_IDS:
            reads += 1
            k = ROW_IDS[d0 & 0xFFFF]
            if d1 != want[shown][k] and len(wrong) < 12:
                wrong.append({"entry": shown, "id": d0 & 0xFFFF, "value": d1, "want": want[shown][k],
                              "module_since_step": len(module)})
        if pc == pcs[1]:
            module = []
    return {"steps": steps, "reads": reads, "wrong": wrong, "ok": steps == [1, 0, 1] and reads >= 12 and not wrong}


def film_curve(ctx, d: Path) -> list[dict]:
    """FILMLOOK 1.4, column [111, 5029, 5375]: Portra 400 - the curve (Hi, Sh, two dials at once, Mid by
    INFO, a long OK, a step after it), a step down past the curve (2148 read: not 5374); Tri-X - past its Color + Level row to the
    curve, Sh +1, a step down past it. The item under the cursor is read (2148) after every move. The dial labels and pictograms (core 1.28): their
    picture words and the pictures the widgets draw (in layout order) on the look's item, on the curve, after INFO; the
    comma's word with them (core 1.31), and before the screen opens"""
    quick = lambda d_, n: [{"input": {"type": "dial", "id": d_, "detents": n}}]
    item = lambda name: [{"token": "GET:2148", "max": 2000}, {"frame": f"curve_{name}.png"}]
    wsl = d.resolve().as_posix()                 # the session writes its traces there
    tr = lambda name: [{"debug": {"id": f"t_{name}", "op": "trace", "exec": f"{wsl}/draw_{name}.jsonl", "format": "jsonl",
                                  "filter": {"exec": {"pcs": WIDGET_DRAW}}}, "max": 200}]
    off = [{"debug": {"id": "toff", "op": "trace", "off": True}, "max": 200}]
    s = [read(f"pic{n}", PIC_TABLE + 4 * n, 4) for n in DIAL_PICS] + [read("cm_start", COMMA_WORD, 4)]
    s += press("ok", 1500) + press("ok", 1500)
    s += turn("sub", 1, 900) + turn("sub", 1, 2500, "curve_slot.png")              # Natural -> Vivid -> the slot
    s += tr("cc") + press("down", 1500) + off + dial_words("cc")                   # 5029: Prev/Next, stock pictograms
    s += tr("curve") + press("down", 1500) + item("curve") + off + dial_words("curve")   # 5375: Sh left, Hi right
    s += turn("sub", 1) + turn("main", -1)                                         # Hi -1, Sh -1
    s += quick("sub", 1) + quick("main", -1) + [{"token": "WAIT:1500"}]            # Hi -2, Sh -2 at once
    s += tr("mid") + press("info", 1500) + off + dial_words("mid")                 # Mid on both, pictograms kept
    s += turn("main", 1, 1200) + press("info", 1500) + dial_words("hish")          # Mid +1; Hi and Sh again
    s += hold("ok", 2500, 2000) + turn("main", -1)                                 # reset, Sh -1 after it
    s += press("down", 1500) + item("past")                                        # nothing after the curve
    s += press("up", 1500) + item("back")
    s += press("up", 1500) + item("cc") + dial_words("back")                       # 5029: the stock pictograms again
    s += turn("sub", -1, 3000, "curve_trix.png")                                   # preset 2, Tri-X
    s += goto(5375) + item("trix") + turn("main", 1, 1500)                         # past Color + Level: Sh +1
    s += press("down", 1500) + item("trix_past")
    s += press("ok", 2000) + [{"frame": "curve_closed.png"}, {"token": "WAIT:1500"}] + dial_words("closed")
    return s


def dial_report(d: Path, reads: dict, tags: tuple[str, ...], traces: tuple[str, ...]) -> dict:
    """The dial words read (picture numbers) by tag, and the label and pictogram pictures each trace drew, in order, without
    repeats in a row"""
    res = {"words": {t: [struct.unpack("<I", bytes.fromhex(reads.get(f"dw{i}_{t}") or "00" * 4))[0] for i in range(4)]
                     for t in tags}}
    pics = {struct.unpack("<I", bytes.fromhex(reads.get(f"pic{n}") or "00" * 4))[0]: n for n in DIAL_PICS}
    for tag in traces:
        f, seen = d / f"draw_{tag}.jsonl", []
        for line in (f.read_text().splitlines() if f.exists() else []):
            o = json.loads(line)
            n = pics.get(int(o["d0"], 16)) if int(o["pc"], 16) == 0x60d4e1ca else None
            if n and (not seen or seen[-1] != n):
                seen.append(n)
        res[f"drawn_{tag}"] = seen
    return res


def read(name: str, addr: int, size: int) -> dict:
    return {"debug": {"id": name, "op": "read", "addr": hex(addr), "size": size}, "max": 2000}


SIGN_BOX = (670, 285, 718, 325)             # the picture mode's sign on the shooting screen, in a screenshot


def lit(png: Path, box: tuple[int, int, int, int]) -> int:
    """How many pixels of a screenshot's box (left, top, right, bottom) are white or nearly so"""
    data, at, idat, head = png.read_bytes(), 8, b"", None
    while at < len(data):
        n, kind = struct.unpack(">I4s", data[at:at + 8])
        if kind == b"IHDR":
            head = struct.unpack(">IIBBBBB", data[at + 8:at + 21])
        elif kind == b"IDAT":
            idat += data[at + 8:at + 8 + n]
        at += n + 12
    w, _, depth, colour, *_ = head
    bpp = {2: 3, 6: 4}[colour] * depth // 8
    raw, stride, prev, count = zlib.decompress(idat), w * bpp, bytes(w * bpp), 0
    for y in range(box[3]):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride) if f else ():
            a, b, c = line[i - bpp] if i >= bpp else 0, prev[i], prev[i - bpp] if i >= bpp else 0
            p = a + b - c
            paeth = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            line[i] = (line[i] + (0, a, b, (a + b) // 2, paeth)[f]) & 255
        if y >= box[1]:
            count += sum(min(line[x * bpp:x * bpp + 3]) > 200 for x in range(box[0], box[2]))
        prev = line
    return count


def path_addr(ctx) -> int:
    """The address of the loader's path of CORE.BIN in its body (the emulator's loader patch)"""
    return ctx.loader_addr(b"C:\\OMKIT")


C3D_ID = 0xA26439E8                         # the running C3D drawing's id (CPU 1's bridge): 0 none, 8 a kind-7 one
# The strip's word of the five display tables (editor.c kt): its address, its target as kind 1 and as kind 7
KIND_TABLES = [(0x6051CCCC, 0x6030ED92, 0x6030EDAC), (0x6051CCF8, 0x6030F19C, 0x6030F1B7), (0x6051CD24, 0x6030F3D1, 0x6030F439),
               (0x6051CD50, 0x6030F5B2, 0x6030F627), (0x6051CD7C, 0x6030F7F3, 0x6030F80D)]


def draw_steps(ctx, todo: list[tuple]) -> list[dict]:
    """open: the picture mode screen; key: a press and a wait (ms); hold: a key held, then a wait; turn: a dial; c3d: what CPU 1 would
    say runs; snap: the words draw_check() looks at"""
    steps = []
    for what, *a in todo:
        if what == "open":
            steps += press("ok", 1500) + press("ok", 1500)
        elif what == "key":
            steps += press(*a)
        elif what == "hold":
            steps += hold(*a)
        elif what == "turn":
            steps += turn(*a)
        elif what == "wait":
            steps += [{"token": f"WAIT:{a[0]}"}]
        elif what == "c3d":
            steps += [{"debug": {"id": "c3d", "op": "write", "addr": hex(C3D_ID), "hex": struct.pack("<I", a[0]).hex()}, "max": 80}]
        else:
            steps += [read(f"{a[0]}_edp", ctx.symbol("drv_edp_shared") + 0x40000000, 4 * EDP_WORDS), read(f"{a[0]}_state", GUI_STATE, 4)]
            steps += [read(f"{a[0]}_kt{k}", t[0] + 0x40000000, 4) for k, t in enumerate(KIND_TABLES)]
            steps += [{"token": "GET:2148", "max": 400}, {"frame": f"draw_{a[0]}.png"}]
    return steps


def draw_check(todo: list[tuple], reads: dict, log: str) -> dict:
    """Every snapshot of draw_steps against what it must show: {snapshot: {word: (seen, wanted)}} of what differs"""
    items = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
    wrong = {}
    for k, (_, tag, want) in enumerate(t for t in todo if t[0] == "snap"):
        words = struct.unpack(f"<{EDP_WORDS}I", bytes.fromhex(reads.get(f"{tag}_edp") or "ff" * 4 * EDP_WORDS))
        at = [int.from_bytes(bytes.fromhex(reads.get(f"{tag}_kt{i}") or "00" * 4), "little") for i in range(len(KIND_TABLES))]
        state = bytes.fromhex(reads.get(f"{tag}_state") or "00" * 4)
        item = items[k] if k < len(items) else None
        seen = {"kind": 1 if at == [t[1] for t in KIND_TABLES] else 7 if at == [t[2] for t in KIND_TABLES] else at,
                "list": int(words[EDP_MLIST] != 0), "mode": words[EDP_MODE], "full": words[EDP_FULL], "state": state[0] << 8 | state[1], "item": item}
        if want.get("item", 0) < 0:
            seen["item"] = item if item is None or item == -want["item"] else want["item"]
        bad = {w: (seen[w], v) for w, v in want.items() if seen[w] != v}
        if bad:
            wrong[tag] = bad
    return wrong


def scenario(ctx, case: dict) -> dict:
    steps = [{"token": "WAIT:3000"}, {"debug": {"id": "h", "op": "halt"}, "max": 80}]
    bits = {"id": "w", "op": "write", "addr": hex(SECTIONS), "hex": struct.pack("<I", 0x3FF).hex()}
    if case.get("sections", True) is True:
        steps.append({"debug": bits, "max": 80})
    if case.get("path_ms"):
        steps.append({"debug": {"id": "p", "op": "write", "addr": hex(path_addr(ctx) + 3), "hex": b"X".hex()}, "max": 80})
    for addr, value in case.get("pre_write", []):
        steps.append({"debug": {"id": "pw", "op": "write", "addr": hex(addr), "hex": struct.pack("<I", value).hex()}, "max": 80})
    pre = list(case.get("pre_bytes", []))
    # the image engine's safe program where this kind's core reads it: always for a release build (on the camera it is in
    # the NAND the build reads), for a debug build when the case asks ("safe": True; "safe": False - never)
    if case.get("safe", ctx.kind == "release"):
        pre.append(SAFE_DEBUG if ctx.kind == "debug" else SAFE_RELEASE)
    for addr, blob in pre:                            # the firmware's bytes (emu.py setup), before core starts
        data = ctx.blob(blob)
        steps.append({"debug": {"id": "pb", "op": "write", "addr": hex(addr), "hex": data.hex()}, "max": 80})
    steps.append({"debug": {"id": "r", "op": "resume"}, "max": 60})
    held = "ok" if case.get("hold_ok") else case.get("hold")   # a key down from before the start
    if held:
        steps += [{"input": {"type": "key", "id": held, "action": "down"}}, {"token": "WAIT:300"}]
    steps += press("s1", 1500)                                  # in the emulator build the hook is on S1
    if case.get("shooting"):
        steps += [{"frame": "loading1.png"}, {"token": "WAIT:1500"}, {"frame": "loading2.png"}]
    for delay, addr, value in case.get("post_write", []):      # words changed later, the firmware halted meanwhile
        steps += [{"token": f"WAIT:{delay}"}, {"debug": {"id": "h", "op": "halt"}, "max": 80},
                  {"debug": {"id": "qw", "op": "write", "addr": hex(addr), "hex": struct.pack("<I", value).hex()}, "max": 80},
                  {"debug": {"id": "r", "op": "resume"}, "max": 60}]
    if case.get("sections") == "late":
        steps += [{"token": "WAIT:3000"}, {"debug": {"id": "h", "op": "halt"}, "max": 80}, {"debug": bits, "max": 80},
                  {"debug": {"id": "r", "op": "resume"}, "max": 60}, {"token": "WAIT:1000"}]
    steps += [read("done", LOADER_DONE, 4)]
    cells = [{"token": f"GET:{i}", "max": 400} for i in case.get("cells", [])]
    steps += cells
    if case.get("path_ms"):
        steps += [{"token": f"WAIT:{case['path_ms']}"}, {"debug": {"id": "h", "op": "halt"}, "max": 80},
                  {"debug": {"id": "p", "op": "write", "addr": hex(path_addr(ctx) + 3), "hex": b"O".hex()}, "max": 80},
                  {"debug": {"id": "r", "op": "resume"}, "max": 60}]
    if case.get("prof"):
        dial = {"input": {"type": "dial", "id": "sub", "detents": 1}}
        steps += press("ok", 1500) + press("ok", 1500) + [{"frame": "prof_natural.png"}]
        fwd = {"input": {"type": "dial", "id": "sub", "detents": -1}}
        n = case.get("prof_steps", 8)        # Natural -> 2, 5, 3, 6, 20, 28, 21 -> 54 (8 steps), then 55, 56, 57 ...
        steps += [x for _ in range(n) for x in (fwd, {"token": "WAIT:700", "max": 200})]
        steps += [{"frame": "prof_color1.png"}, {"token": "GET:111", "max": 2000}] + press("ok", 1500)
        steps += [{"frame": "prof_closed.png"}, {"token": "GET:111", "max": 2000}]
    if case.get("profedit"):                # the profile's editors: 5374 "all" +1, 5375 Hi -1 and Sh -1
        steps += dial_words("start")        # before the screen: the stock words, the stock comma
        steps += press("ok", 1500) + press("ok", 1500) + press("down", 1500) + [{"token": "GET:2148", "max": 2000}]
        steps += dial_words("vivid")        # 5374, Color/Vivid: the stock labels and pictograms, the comma blank
        steps += turn("sub", 1) + turn("main", 1) + dial_words("vivid2")   # the same after dial steps and core loops
        steps += press("down", 1500) + [{"token": "GET:2148", "max": 2000}]
        steps += turn("sub", 1) + turn("main", -1) + dial_words("curve")       # the dial labels and pictograms on 5375
        steps += press("info", 1500) + dial_words("mid") + press("info", 1500)
        steps += press("ok", 2000) + [{"token": "WAIT:1500"}] + dial_words("closed")
        steps += [{"token": f"GET:{i}", "max": 400} for i in case["cells_expect"]]
    if case.get("monoedit"):                # the monochrome profile's editors: Color/Level (5373), the curve (5375)
        steps += [read(f"pic{n}", PIC_TABLE + 4 * n, 4) for n in (4220, 4224, 4236)] + dial_words("start")
        steps += press("ok", 1500) + press("ok", 1500) + press("down", 1500) + [{"token": "GET:2148", "max": 2000}]
        steps += turn("sub", 1) + dial_words("level")
        steps += press("down", 1500) + [{"token": "GET:2148", "max": 2000}] + dial_words("curve")
        steps += press("ok", 2000) + [{"token": "WAIT:1500"}] + dial_words("closed")
    if case.get("film"):
        back = {"input": {"type": "dial", "id": "sub", "detents": 1}}
        steps += press("ok", 1500) + press("ok", 1500) + [{"frame": "film_natural.png"}]
        steps += [x for _ in range(2) for x in (back, {"token": "WAIT:900", "max": 200})]   # Natural -> Vivid -> i-Enhance
        steps += [{"frame": "film_slot.png"}, {"token": "GET:111", "max": 2000}]
        steps += press("down", 1500) + [{"frame": "film_item.png"}]
        if case.get("fast"):                # 8 detents 120 ms apart: how fast the UI turns them into writes
            for dial, n in (("sub", -1), ("main", 1)):
                steps += [x for _ in range(8) for x in ({"input": {"type": "dial", "id": dial, "detents": n}},
                                                        {"token": "WAIT:120", "max": 200})]
                steps += [{"token": "WAIT:3000"}, {"frame": f"film_fast_{dial}.png"}]
        else:
            for k, (dial, n) in enumerate((("sub", -1), ("sub", -1), ("sub", 1), ("main", 1))):
                steps += [{"input": {"type": "dial", "id": dial, "detents": n}}, {"token": "WAIT:1200", "max": 300},
                          {"frame": f"film_dial{k + 1}.png"}]
        steps += [{"token": "GET:615", "max": 2000}, {"token": "GET:616", "max": 2000}, {"token": "WAIT:2500"},
                  read("lfront", 0x610C1774, 4), read("lrear", 0x610C181C, 4), read("sample", 0x610C1788, 4),
                  read("comma", 0x610C1808, 4), read("frame", 0x610C1830, 4)]
        steps += press("ok", 2000) + [{"frame": "film_closed.png"}, {"token": "GET:111", "max": 2000}, {"token": "WAIT:1500"},
                                      read("comma_end", 0x610C1808, 4), read("frame_end", 0x610C1830, 4)]
    if case.get("draw"):
        steps += draw_steps(ctx, case["draw"])
    for n, (names, _) in enumerate(case.get("place", [])):      # keys, a picture, the tab and page remembered
        if isinstance(names, dict):                             # settings instead of keys
            steps += [{"token": f"SET:{i}={v}", "max": 400} for i, v in names.items()]
        else:
            steps += [x for k in names for x in press(k, 1200)] + [{"frame": f"place{n + 1}.png"}]
        steps += [{"token": f"GET:{i}", "max": 400} for i in (1909, 1910)]
    for n, (key, wait) in enumerate(case.get("keys", [])):      # keys, a picture after each
        steps += press(key, wait) + [{"frame": f"key{n + 1:02d}_{key}.png"}]
    if case.get("filmcurve"):
        steps += film_curve(ctx, case["_dir"])
    if case.get("filmfilter"):
        steps += film_filter(ctx, case["_dir"])
    if case.get("filmfav"):
        steps += film_fav(ctx, case["_dir"])
    if case.get("filmfavagain"):
        steps += film_fav_again(ctx, case["_dir"])
    if case.get("filmfavfast"):
        steps += film_fav_fast(ctx, case["_dir"])
    if case.get("filmfavstrip"):
        steps += film_fav_strip(ctx, case["_dir"])
    if case.get("filmhint"):
        steps += film_hint(ctx, case["_dir"])
    if case.get("filmframe"):
        steps += film_frame(ctx, case["_dir"])
    if case.get("filmtouch"):
        steps += film_touch(ctx, case["_dir"])
    if case.get("filmfavdraw"):
        steps += film_fav_draw(ctx, case["_dir"])
    if case.get("filmfavover"):
        steps += film_fav_over(ctx, case["_dir"])
    if case.get("filmfavboot"):
        steps += film_fav_boot(ctx, case["_dir"])
    if case.get("filmfavpass"):
        steps += film_fav_pass(ctx, case["_dir"])
    if case.get("filmfavlens"):
        steps += film_fav_lens(ctx, case["_dir"])
    if case.get("profhint"):
        steps += prof_hint(ctx, case["_dir"])
    if case.get("filmgrain"):
        steps += film_grain(ctx, case["_dir"])
    if case.get("filmoptics"):
        steps += film_optics(ctx, case["_dir"])
    if case.get("filmopticsagain"):
        steps += film_optics_again(ctx, case["_dir"])
    if case.get("stocksliders"):
        steps += stock_sliders(ctx, case["_dir"])
    if case.get("filmopticsswitch"):
        steps += film_optics_switch(ctx, case["_dir"])
    if case.get("profsliders"):
        steps += prof_sliders(ctx, case["_dir"])
    if case.get("wait_ms"):
        steps += [{"token": f"WAIT:{case['wait_ms']}", "max": 300}, {"frame": "wait_end.png"}]
    steps += cells
    steps += [{"token": "WAIT:6000"}, read("buf", LOADER_BUF, 16), read("persist", 0xA3457FF0, 8)]
    steps += [read(n, a, size) for n, a, size in case.get("reads", [])]
    if case.get("screen"):
        steps += press("ok", 1200) + press("ok", 2500) + [{"frame": "screen.png"}] + press("menu", 1500) + press("menu", 1500) + [{"token": "WAIT:4000"}]
    if held:
        steps += [{"input": {"type": "key", "id": held, "action": "up"}}]
    if case.get("shoot_real"):              # the emulator's own S1, S2 (its picture), while our half-press waits
        steps += [read("evbyte", 0xA2638E48, 8), {"token": "WAIT:500"},
                  {"input": {"type": "key", "id": "s1", "action": "down"}}, {"token": "WAIT:1500"},
                  {"input": {"type": "key", "id": "s2", "action": "down"}}, {"token": "WAIT:300", "max": 1500},
                  {"input": {"type": "key", "id": "s2", "action": "up"}, "max": 1500}, {"token": "WAIT:1500", "max": 1500},
                  {"input": {"type": "key", "id": "s1", "action": "up"}, "max": 1500}]
    if case.get("shoot_wait"):              # the scenario runs to its end; then the shooting screen and K2
        steps += [{"token": f"WAIT:{case['shoot_wait']}", "max": 4000}, {"frame": "after.png"},
                  read("gui_after", GUI_STATE, 4), read("k2p_after", K2_CHAIN, 4)]
    if case.get("shooting"):
        steps += [{"frame": "shooting.png"}]
    steps += press("menu", 1500) + [{"frame": "end.png"}, read("done3", LOADER_DONE, 4)]
    # main: the .BIN itself, for the emulator's --main; patch: its manifest, for the old copy (drive.mjs takes the one
    # the emulator in use understands)
    return {"model": "E148", "patch": "../E148_omkit_stub_emu.mf.json", "main": "../../../omkit_stub/build/E148_omkit_stub_emu.BIN",
            "record": "run.jsonl", "steps": steps}


def check(ctx, case: dict, res: dict, reads: dict, log: str, card: Card, d: Path) -> None:
    """The case's own checks after the common ones (emu.py report): they add to res and may clear res["ok"]"""
    if case.get("cells"):                   # every cell read twice, before and after: none may change
        got = [(int(m.group(1)), int(m.group(2))) for m in re.finditer(r'"get":\{"id":(\d+),"value":(-?\d+)\}', log)]
        n = len(case["cells"])
        before = dict(got[:n]) if len(got) >= 2 * n else {}
        after = dict(got[-n:]) if len(got) >= 2 * n else {}
        res["cells_changed"] = {i: (before.get(i), after.get(i)) for i in case["cells"] if before.get(i) != after.get(i)}
        res["ok"] = res["ok"] and len(got) >= 2 * n and not res["cells_changed"]
    if case.get("cells_expect"):            # the last value read of each cell
        last = {int(m.group(1)): int(m.group(2)) for m in re.finditer(r'"get":\{"id":(\d+),"value":(-?\d+)\}', log)}
        res["cells_wrong"] = {i: last.get(i) for i, v in case["cells_expect"].items() if last.get(i) != v % (1 << 32)}
        res["ok"] = res["ok"] and not res["cells_wrong"]
    if case.get("place"):                   # the tab and page remembered after each step's keys; None: as they may be
        got = [int(m.group(2)) for m in re.finditer(r'"get":\{"id":(1909|1910),"value":(-?\d+)\}', log)]
        res["place"] = list(zip(got[::2], got[1::2]))
        res["ok"] = (res["ok"] and len(got) == 2 * len(case["place"]) and
                     all(w is None or w == p for (_, w), p in zip(case["place"], res["place"])))
    if case.get("draw"):
        res["snapshots"] = draw_check(case["draw"], reads, log)
        res["ok"] = res["ok"] and not res["snapshots"]
    if case.get("saves_before") and ctx.kind == "debug":    # core's store written so often before that line, last power-on
        line, n = case["saves_before"]
        run = (card.get("OMKIT/LOG", "CORE.LOG") or b"").rpartition(b"======== OMKit core ")[2]
        head, found, _ = run.partition(line)
        res["saves_before"] = head.count(b"store CORE: saved version")
        res["ok"] = res["ok"] and bool(found) and res["saves_before"] == n
    if case.get("absent_run"):              # lines the last power-on on this card must not have (a card used again)
        run = (card.get("OMKIT/LOG", "CORE.LOG") or b"").rpartition(b"======== OMKit core ")[2]
        res["present"] += [e.decode() for e in case["absent_run"] if e in run]
        res["ok"] = res["ok"] and bool(run) and not res["present"]
    if case.get("ini_after"):               # OMKIT.INI on the card after the session, every byte
        res["ini_after"] = (card.get("OMKIT", "OMKIT.INI") or b"").decode("latin-1")
        res["ok"] = res["ok"] and res["ini_after"].encode("latin-1") == case["ini_after"]
    if case.get("same"):                    # pictures of two keys that must be the same, or differ
        shot = lambda n: next(iter(d.glob(f"key{n:02d}_*.png"))).read_bytes()
        bad = [p for p in case["same"] if shot(p[0]) != shot(p[1])] + [p for p in case["differ"] if shot(p[0]) == shot(p[1])]
        res["pictures_wrong"] = bad
        res["ok"] = res["ok"] and not bad
    if case.get("shooting"):                # the picture mode's sign: there while the modules load, there at the end
        res["sign"] = [lit(d / f"{f}.png", SIGN_BOX) for f in ("loading1", "loading2", "shooting")]
        res["ok"] = res["ok"] and all(res["sign"])
    if "jpegs" in case:                     # the pictures the camera wrote; None - listed only
        try:
            files = [e for e in card.ls("DCIM/100OMSYS") if str(e[0]).rstrip().upper().endswith("JPG")]
        except SystemExit:
            files = []
        res["dcim"] = [list(map(str, f)) for f in files]
        res["ok"] = res["ok"] and (case["jpegs"] is None or len(files) == case["jpegs"])
    if case.get("profedit"):                # the profile's curve: "Sh" and the front dial's pictogram on the left, "Hi" and
        # the rear dial's on the right; "Mid" on both after INFO, the pictograms kept; the stock ones after the screen closed
        # Color/Vivid (5374): the stock words; the comma (core 1.31): the stub on 5374 (also after dial steps: the core
        # loop no longer puts the stock picture back) and on the curve, stock before the screen and after it
        res["dial"] = dial_report(d, reads, ("start", "vivid", "vivid2", "curve", "mid", "closed"), ())
        w = res["dial"]["words"]
        stock = [4221, 4222, 10922, 10923]
        res["dial_ok"] = (w["curve"] == [4216, 4215, 10923, 10922] and w["mid"] == [4339, 4339, 10923, 10922] and
                          w["closed"] == stock and w["start"] == stock and w["vivid"] == stock and w["vivid2"] == stock)
        res["comma"] = comma_words(reads, ("start", "vivid", "vivid2", "curve", "mid", "closed"))
        res["comma_ok"] = comma_ok(res["comma"], ("vivid", "vivid2", "curve", "mid"), ("start", "closed"))
        res["ok"] = res["ok"] and res["dial_ok"] and res["comma_ok"]
    if case.get("monoedit"):                # Color/Level: the camera's "Color" on the left, the module's "Level" (its picture
        # in the table, not the stub) on the right, the stock pictograms; the curve as on a colour profile; stock after
        res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
        res["dial"] = dial_report(d, reads, ("level", "curve", "closed"), ())
        w = res["dial"]["words"]
        res["pic_level_set"] = (reads.get("pic4224") or "") not in ("", reads.get("pic4236"))
        res["dial_ok"] = (res["items"][:2] == [5373, 5375] and w["level"] == [4221, 4224, 10922, 10923] and
                          w["curve"] == [4216, 4215, 10923, 10922] and w["closed"] == [4221, 4222, 10922, 10923] and
                          res["pic_level_set"])
        res["comma"] = comma_words(reads, ("start", "level", "curve", "closed"))   # core 1.31: blank on 5373 and 5375
        res["comma_ok"] = comma_ok(res["comma"], ("level", "curve"), ("start", "closed"))
        res["ok"] = res["ok"] and res["dial_ok"] and res["comma_ok"]
    if case.get("filmgrain"):               # the grain item under the cursor, its drawing: mode 8, the words 20 and 21
        res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
        e = reads.get("edp_grain")
        if e:
            ew = struct.unpack("<32I", bytes.fromhex(e))
            res["edp_grain"] = {"mode": ew[4], "names": f"{ew[20]:08x}", "tile": ew[21] & 0xff, "count": ew[21] >> 8 & 0xff,
                                "level": ew[21] >> 16 & 0xff}
        # the label rectangles before the screen opened: 0x3d9 and 0x3db stock 56 x 24 (core 1.29: never widened), the sample
        # and the comma too
        rect = lambda k: list(struct.unpack("<8H", bytes.fromhex(reads.get(k) or "00" * 16)[:16]))
        res["rects"] = {k: rect(k) for k in ("rect_front", "rect_rear")}
        res["ok"] = res["ok"] and res["rects"] == {"rect_front": [403, 85, 56, 24, 463, 85, 56, 24],
                                                   "rect_rear": [499, 85, 56, 24, 559, 85, 56, 24]} and             (reads.get("rect_sample") or "")[:64] == struct.pack("<16H", 459, 85, 24, 24, 519, 85, 24, 24, 486, 85, 10, 24, 546,
                                                                 85, 10, 24).hex()
        pics = {int(reads.get(f"pic{n}") or "00000000", 16).to_bytes(4, "big")[::-1].hex(): n
                for n in (4221, 4222, 4234, 4235, 4240, 4241)}
        for tag in ("cc", "grain"):         # where the dial labels were drawn (x, y, picture number)
            f, xy, seen = d / f"draw_{tag}.jsonl", None, []
            for line in (f.read_text().splitlines() if f.exists() else []):
                o = json.loads(line)
                if int(o["pc"], 16) == 0x60d4e1b8:
                    xy = (int(o["d0"], 16) & 0xffff, int(o["d1"], 16) & 0xffff)
                elif xy and f"{int(o['d0'], 16):08x}" in pics and (xy, pics[f"{int(o['d0'], 16):08x}"]) not in seen:
                    seen.append((xy, pics[f"{int(o['d0'], 16):08x}"]))
            res[f"labels_{tag}"] = seen
        # the GUI draws a label at its offset in the stock 56-wide widget: (56 - width) / 2 across, 0 down (core 1.29,
        # FILMLOOK 1.10: Prev 48, Next 51, Tile 40, Level 55 wide) - centred, every label on the same row
        # ("Level" on the left, over the rear dial, "Tile" on the right)
        res["labels_ok"] = (res["labels_cc"] == [((4, 0), 4234), ((2, 0), 4235)] and
                            res["labels_grain"] == [((0, 0), 4241), ((8, 0), 4240)])
        res["ok"] = res["ok"] and res["labels_ok"]
        # the comma's word: the stub on the look's item, the curve and the grain item, stock before and after the screen
        res["comma"] = comma_words(reads, ("start", "cc", "curve", "grain", "closed"))
        res["comma_ok"] = comma_ok(res["comma"], ("cc", "curve", "grain"), ("start", "closed"))
        res["ok"] = res["ok"] and res["comma_ok"]
        res["ok"] = (res["ok"] and res["items"][:1] == [5374] and bool(e) and res["edp_grain"]["mode"] == 8 and
                     res["edp_grain"]["count"] == 3 and res["edp_grain"]["level"] == 2 and res["edp_grain"]["tile"] == 1)
    if case.get("stocksliders"):            # the values read, in order (compared with a run without the hooks)
        res["values"] = [(int(m.group(1)), int(m.group(2))) for m in re.finditer(r'"get":\{"id":(\d+),"value":(-?\d+)\}', log)]
        want = case.get("values")
        if want is not None:
            res["ok"] = res["ok"] and res["values"] == want
    if case.get("filmoptics"):              # the row memory never an optics row's item; the five sign slots at our list of 5
        res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
        signs = [bytes.fromhex(reads.get(f"sign{k}") or "00" * 12) for k in range(5)]
        res["signs"] = [(b[1], f"{int.from_bytes(b[4:8], 'little'):08x}",
                         int.from_bytes(b[8:12], "little") - int.from_bytes(b[4:8], "little")) for b in signs]
        res["pics"] = {n: reads.get(f"pic{n}") for n in (11424, 4242, 4243)}
        res["ok"] = (res["ok"] and len(res["items"]) >= 10 and not {5370, 5372} & set(res["items"]) and
                     all(c == 5 and size == 80 and p == res["signs"][0][1] for c, p, size in res["signs"]) and
                     len(set(res["pics"].values())) == 3)
    if case.get("profsliders"):
        prof_sliders_check(res, log, reads, d)
    if case.get("switch_strengths"):        # filmopticsswitch: every row answer after a dial step the entry's strength
        res["switch"] = switch_report(ctx, d, case["switch_strengths"])
        res["ok"] = res["ok"] and res["switch"]["ok"]
    if case.get("filmfilter"):
        film_filter_check(res, log, card, d)
    if case.get("filmfav"):
        film_fav_check(res, log, reads, d)
    if case.get("filmfavagain"):
        res["hints"] = [int.from_bytes(bytes.fromhex(reads.get(k) or "00000000"), "little") for k in ("hint_dash", "hint_slot")]
        w = edp_words(reads, "again")
        # this power session (filmfav before it puts slots in force by itself): the row entered at the slot's state puts
        # it in force once, the step with the one slot nothing
        text = (card.get("OMKIT/LOG", "CORE.LOG") or b"").split(b"======== OMKit core")[-1]
        res["loaded"] = text.count(b"favourite 1 in force")
        res["ok"] = (res["ok"] and res["loaded"] == 1 and res["hints"] == [HINT_DEL, HINT_DEL] and len(w) > EDP_FAV and
                     w[EDP_MODE] == EDP_LOOK_FAV and w[EDP_FAV] == fav_word(2, 1, 1))
    if case.get("filmfavfast"):
        film_fav_fast_check(res, log, reads, d)
    if case.get("filmfavdraw"):
        film_fav_draw_check(res, log, reads, d)
    if case.get("filmfavover"):
        film_fav_over_check(res, log, reads, card, d)
    if case.get("filmfavpass"):
        film_fav_pass_check(res, log, reads)
    if case.get("filmfavlens"):
        w = {t: edp_words(reads, t) for t in ("look", "added", "row")}
        res["drawn"] = {t: [x[EDP_MODE], hex(x[EDP_INDEX]), hex(x[EDP_FAV]), fav_sum_text(x)] for t, x in w.items()
                        if len(x) > EDP_FSUM + 5}
        res["ok"] = (res["ok"] and len(res["drawn"]) == 3 and w["look"][EDP_MODE] == EDP_LOOK and
                     w["look"][EDP_INDEX] == 0 | 3 << 16 and w["added"][EDP_MODE] == EDP_LOOK and
                     w["row"][EDP_MODE] == EDP_LOOK_FAV and w["row"][EDP_FAV] == fav_word(0, 1, 1) and
                     fav_sum_text(w["row"]) == "LSo2")
    if case.get("filmfavboot"):
        w = {t: edp_words(reads, t) for t in ("down1", "down2")}
        res["drawn"] = {t: [x[EDP_MODE], hex(x[EDP_INDEX]), hex(x[EDP_FAV])] for t, x in w.items() if len(x) > EDP_FAV}
        res["ok"] = (res["ok"] and all(len(x) > EDP_FAV for x in w.values()) and w["down1"][EDP_MODE] == EDP_LOOK_FAV and
                     w["down1"][EDP_FAV] == fav_word(1, 1, 1) and
                     w["down2"][EDP_MODE] == EDP_LOOK and w["down2"][EDP_INDEX] & 0xffff == 2)
    if case.get("filmhint"):
        # INFO answered as handled: the views' update redraws the item and its hint at once (filmfavdraw). The optics
        # rows' frame draws no widget of the Color Creator layout (the slider rows order no Color Creator background):
        # Bloom 1's Reset is put, not drawn
        hints_check(res, reads, d, {"add": (KIND_ADD, HINT_ADD, None), "added": (KIND_ADDED, HINT_ADDED, None),
                                    "add2": (KIND_ADD, HINT_ADD, None), "added2": (KIND_ADDED, HINT_ADDED, None),
                                    "full": (KIND_FULL, HINT_FULL, None), "del": (KIND_DEL, HINT_DEL, None),
                                    "bloom0": (KIND_NONE, 0, None), "bloom1": (KIND_RESET, HINT_STOCK, []),
                                    "curve1": (KIND_RESET, HINT_STOCK, None), "curve0": (KIND_NONE, 0, None)})
    if case.get("filmframe"):
        film_frame_check(res, reads, d)
    if case.get("filmtouch"):
        film_touch_check(res, log, reads, d)
    if case.get("profhint"):
        hints_check(res, reads, d, {"vivid0": (KIND_NONE, 0, None), "vivid1": (KIND_RESET, HINT_STOCK, None),
                                    "vivid0b": (KIND_NONE, 0, None), "curve0": (KIND_NONE, 0, None),
                                    "curve1": (KIND_RESET, HINT_STOCK, None)})
    if case.get("filmfavstrip"):
        w = edp_words(reads, "strip")
        res["drawn"] = [w[EDP_MODE], hex(w[EDP_FAV])] if len(w) > EDP_FAV else None
        res["ok"] = res["ok"] and len(w) > EDP_FAV and w[EDP_MODE] == EDP_LOOK_FAV and w[EDP_FAV] == fav_word(2, 1, 1)
    if case.get("filmcurve"):               # the items under the cursor: never Color/Vivid or Color/Level (5374)
        res["items"] = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
        res["ok"] = res["ok"] and len(res["items"]) >= 6 and 5374 not in res["items"] and res["items"][0] == 5375
        # the dial labels and pictograms (left label, right label, left pictogram, right pictogram): on the curve "Sh" with
        # the front dial's pictogram on the left, "Hi" with the rear dial's on the right; after INFO "Mid" on both, the
        # pictograms kept; on the look's item and after the screen closed the stock pictograms. The widgets draw them in
        # layout order: pictograms left, right, then the labels left, right
        res["dial"] = dial_report(d, reads, ("cc", "curve", "mid", "hish", "back", "closed"), ("cc", "curve", "mid"))
        w, dr = res["dial"]["words"], res["dial"]
        res["dial_ok"] = (w["cc"] == [4234, 4235, 10922, 10923] and w["curve"] == [4216, 4215, 10923, 10922] and
                          w["mid"] == [4339, 4339, 10923, 10922] and w["hish"] == w["curve"] and w["back"] == w["cc"] and
                          w["closed"] == [4221, 4222, 10922, 10923] and
                          dr["drawn_cc"][:4] == [10922, 10923, 4234, 4235] and
                          dr["drawn_curve"][-4:] == [10923, 10922, 4216, 4215] and
                          dr["drawn_mid"][-3:] == [10923, 10922, 4339])
        # the comma's word (core 1.31): the stub on the look's item and on the curve, also after INFO; stock outside
        res["comma"] = comma_words(reads, ("start", "cc", "curve", "mid", "hish", "back", "closed"))
        res["comma_ok"] = comma_ok(res["comma"], ("cc", "curve", "mid", "hish", "back"), ("start", "closed"))
        res["ok"] = res["ok"] and res["dial_ok"] and res["comma_ok"]