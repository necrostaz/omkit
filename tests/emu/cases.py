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
_ctx = None                                 # the run's Ctx (emu.py), set by fill_card, scenario and check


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
               b"group 4 index ", b" pictures set", b"grain: allocator mode "]
DEBUG_EXACT = {b"FILMLOOK: preset 1: "}
# What a release build's log must not have: a line of the debug level, the debug service, the probe line, the task dump,
# the test scenario
RELEASE_ABSENT = [b" D ", b" debug: ", b"power probe", b"I taskdump ", b"W taskdump ", b" shoot: ", b"power: rescue"]


def debug_line(e: bytes) -> bool:
    return e in DEBUG_EXACT or any(d in e for d in DEBUG_LINES)


def names(kind: str) -> list[str]:
    """The cases of a kind, in order (a case's "kinds" limits it; a case that reuses another's card comes after it)"""
    return [n for n, c in CASES.items() if kind in c.get("kinds", ("debug", "release"))]


def module(name: str, what: str = "good") -> bytes:
    """A module of the build of the run's kind (build/emu/<kind>/modules); "crc": one byte of it changed"""
    b = bytearray((_ctx.modules / f"{name}.OMM").read_bytes())
    if what == "crc":
        b[100] ^= 1
    return bytes(b)


def corrupt(what: str) -> bytes:
    """CORE.BIN of the build, good or damaged as the loader's refusal cases want it"""
    good = bytearray(_ctx.core.read_bytes())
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


def source(path: str) -> bytes:
    """A file for the card: "bundle:<path>" - of the card's data as a release ships it (build/emu/bundle/OMKIT), else a
    path in the tree"""
    if path.startswith("bundle:"):
        return (_ctx.bundle / path[7:]).read_bytes()
    return (_ctx.root / path).read_bytes()


def fill_card(ctx, case: dict, card: Card) -> None:
    global _ctx
    _ctx = ctx
    card.rm("", "MKITCOR.BIN")
    if case.get("ini_file"):                # a card's own OMKIT.INI
        card.put("OMKIT", "OMKIT.INI", source(case["ini_file"]))
    elif case.get("ini"):
        card.put("OMKIT", "OMKIT.INI", case["ini"])
    for folder in case.get("dirs", []):
        card.dir_cluster(folder, True)
    for where in case.get("card_rm", []):   # files a card of an earlier case has, gone before this one
        folder, _, fname = where.rpartition("/")
        assert card.rm(folder, fname), where
    for where, src in case.get("card_files", {}).items():
        folder, _, fname = where.rpartition("/")
        card.put(folder, fname, source(src))
    for where, data in case.get("card_bytes", {}).items():
        folder, _, fname = where.rpartition("/")
        card.put(folder, fname, data)
    for ext_name in case.get("extensions", []):     # the build's (build/emu/<kind>/ext)
        card.put("OMKIT/EXT", ext_name + ".OMX", (ctx.out / "ext" / f"{ext_name}.OMX").read_bytes())
    for mod_name, what in case.get("modules", {}).items():
        card.put("OMKIT/MODULES", mod_name + ".OMM", module("HELLO" if mod_name == "BAD" else mod_name, what))
    if case["file"] is not None:
        card.put("OMKIT", "CORE.BIN", corrupt(case["file"]))
        card.put("OMKIT", "RUNS.BIN", struct.pack("<I", 41))     # the log will show 0x2a: core reads the counter from the card
    else:
        card.dir_cluster("OMKIT", True)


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
# tables on this C3D kind for the strip; list: a drawing published; mode: the renderer's (EDP_MODE: 10 core.draw's); item:
# the item under the cursor (-111: not the strip); state: the GUI's
STOCK_STRIP = {"kind": 1, "list": 0, "mode": 0, "full": 0, "item": 111, "state": 0x418}
OURS_STRIP = {"kind": 1, "list": 1, "mode": 10, "full": 0, "item": 111, "state": 0x418}
OURS_FULL = {"kind": 7, "list": 1, "mode": 10, "full": 1, "item": 111, "state": 0x418}
LEFT = {"kind": 1, "list": 0, "full": 0, "state": 0x108}


def draw_ini(screen: str, *more: str) -> bytes:
    return ini("[core]", "log_level = debug", "[extensions]", "DRAWX = on", "[DRAWX]", f"screen = {screen}", *more)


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
    "profsafe": {"file": "good", "log": True, "reuse": "prof", "hold": "info",
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "expect": [b"safe mode: the last run's profile not set at the start (kept for the next)",
                            b"modules: none loaded this start (safe mode)"],
                 "absent_run": [b"in force from the start", b"profiles: installing hooks"]},
    "profback": {"file": "good", "log": True, "reuse": "profsafe",
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "expect": [b"profiles: the last run's colour profile 1 in force from the start, until its owner CREATPRF takes"],
                 # A fast first shot: one card write before the hooks (the start record with the run's count), no more
                 "saves_before": (b"profiles: installing hooks", 1)},
    # CREATPRF's store gone from the card, core's still names the profile: the module's word counts, the profile goes off
    # (one write of it in prof, so no .STB yet)
    "profgone": {"file": "good", "log": True, "reuse": "prof", "card_rm": ["OMKIT/STORE/CREATPRF.STA"],
                 "ini": ini("[core]", "log_level = debug", "[modules]", "CREATPRF = on"),
                 "expect": [b"profiles: the last run's colour profile 1 in force from the start, until its owner CREATPRF takes",
                            b"CREATPRF: no saved profile, colour profile 1 of core's start is off", b"profiles: stock profile 0 set by CREATPRF"],
                 "absent_run": [b"colour profile 1 restored"]},
    # CREATPRF after FILMLOOK: the GUI's first read of 111 comes before the profile's sign is set. It is answered Natural
    # until then, and the sign is on the shooting screen all the same (shooting.png); emu_load_wait makes the loading as
    # long as a camera's
    "proforder": {"kinds": ["debug"], "file": "good", "shooting": True, "log": True, "reuse": "prof", "modules": {"CREATPRF": "good", "FILMLOOK": "good"},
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
    "profagain": {"file": "good", "log": True, "reuse": "prof",
                  "expect": [b"stored picture mode 2", b"profiles: colour profile 1 set by CREATPRF", b"CREATPRF: colour profile 1 restored"]},
    "modagain": {"file": "good", "log": True, "reuse": "mod", "expect": [b"HELLO: privet, boot 2", b"season summer"]},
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
    "again": {"file": "good", "log": True, "reuse": "good", "expect": [b"boot 2 since the store was created",
                                                                       b"did not end with a power-off",
                                                                       b"config: no OMKIT.INI, template written",
                                                                       b"config OMKIT.INI",
                                                                       b"boot 1 since the store was created"],
              "sequence": [b"boot 1 since the store was created", b"boot 2 since the store was created"],
              "counts": {b"======== OMKit core ": 2}},
    "ini": {"file": "good", "log": True, "reuse": "again",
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
    "filmagain": {"file": "good", "log": True, "reuse": "film",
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
    "filmlongagain": {"file": "good", "log": True, "reuse": "filmlong",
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
    "filmgrainagain": {"file": "good", "log": True, "reuse": "filmgrain", "timeout": 120,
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
                              b"FILMLOOK: preset 1: halation 3", b"FILMLOOK: preset 2: halation 2", b"FILMLOOK: 16 pictures set",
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
    "filmopticsagain": {"file": "good", "log": True, "reuse": "filmoptics", "timeout": 200, "filmopticsagain": True,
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
                            b"grain: mask test step 1 (off) armed", b"FILMLOOK: preset 1 'Kodak Portra 400' (PORTRA400.ISP, CRC c0b41c3c) on, colour",
                            b"FILMLOOK: preset 2 'Kodak Tri-X 400' (TRIX.ISP, CRC 613cec15) on, black and white (no colour grain)",
                            b"grain: the look's stills: route GF, level off, chroma 0 (mask test)",
                            b"modules: 1 running, 0 failed"],
                 "absent": [b"not installed", b"grain not given", b"mask test: no store"]},
    "filmmaskagain": {"kinds": ["debug"], "file": "good", "log": True, "reuse": "filmmask", "timeout": 120,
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


def core_symbol(name: str) -> int:
    """An address of core's build for the emulator (its map)"""
    return _ctx.symbol(name)


PIC_TABLE = 0xA3435CCC                      # the UI's picture table: 17006 object pointers
WIDGET_DRAW = ["0x60d4e1b8", "0x60d4e1ca"]  # a layout widget's picture draw: d0 x, d1 y at the entry; d0 the object after      # 5374's stub, the look's Color/Level, Filter N, Color Vivid, the profiles' Level


# The look's column (pictprof.c look_cols): the grain item (5374) is the column's last item, after the lens item and the
# optics rows; the grain and lens items take the choice (the tile, the lens type) on the front dial (main) and the strength
# or the variant on the rear dial (sub). The film cases move and turn by the column
GRAIN_LAST = True       # the grain item is the column's last (after the lens item and the optics rows)


def look_col(lens: bool = False, rows: bool = True) -> list[int]:
    """The look's column after the strip (111): 5029, the curve, the grain item, the lens item, the rows - in the tree's order"""
    mid = ([5358] if lens else []) + ([5372, 5370] if rows else [])
    return [5029, 5375] + (mid + [5374] if GRAIN_LAST else [5374] + mid)


def walk(col: list[int], frm: int, to: int, wait: int = 1500) -> list[dict]:
    """up or down from item frm (111: the strip) to item to, without wrapping"""
    i, j = (col.index(x) + 1 if x != 111 else 0 for x in (frm, to))
    return [x for _ in range(abs(j - i)) for x in press("down" if j > i else "up", wait)]


def choice(n: int, wait: int = 1200, frame: str | None = None) -> list[dict]:
    """The grain or lens item: the choice n steps on (+1 the next tile or type) - the dial the tree gives it"""
    return turn("main", n, wait, frame) if GRAIN_LAST else turn("sub", -n, wait, frame)


def level(n: int, wait: int = 1200, frame: str | None = None) -> list[dict]:
    """The grain or lens item: the strength or the variant n steps up"""
    return turn("sub", -n, wait, frame) if GRAIN_LAST else turn("main", n, wait, frame)


def film_grain(d: Path) -> list[dict]:
    """The look's grain item (5374, the column's last): Portra 400 - the choice's dial to the next tile, the strength's
    +1 four times (Low, Med, High, High at the end), -1, a long OK (Off), +1; the tile back; the item under the cursor read
    (2148); the drawing's words (editor.c drv_edp_shared) after the steps; the screen closed. The dials and the way down
    to the item: the tree's (look_col, choice, level)"""
    col = look_col()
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
    s += walk(col, 5375, col[col.index(5374) - 1])                                 # (the rows, the lens item before it)
    s += tr("grain") + press("down", 1500) + item("item") + off + [read("cm_grain", COMMA_WORD, 4)]   # 5374: Tile/Level
    s += [read(f"pic{n}", PIC_TABLE + 4 * n, 4) for n in (4221, 4222, 4234, 4235, 4240, 4241)]
    s += choice(1, 2500)                                                           # the next tile (COLOR400), loaded
    s += [x for _ in range(4) for x in level(1, 1500)]                             # Low, Med, High, High
    s += level(-1, 1500) + [read("edp_grain", core_symbol("drv_edp_shared"), 128)]
    s += hold("ok", 2500, 2000) + [{"frame": "grain_reset.png"}]                  # Off
    s += level(1, 1500) + choice(-1, 2500) + item("back")                          # Low; CLASS400 again
    s += choice(1, 100) + choice(-1, 3000)                                         # COLOR400 and back within the load
                                                                                   # delay: CLASS400 loaded again
    s += press("ok", 3000) + [{"frame": "grain_closed.png"}, {"token": "WAIT:3000"}, read("cm_closed", COMMA_WORD, 4)]
    return s


# The left column's sign slots (pictprof.c, the optics rows): their layout records {count byte at -3, list start, end}
SIGN_RECS = [0x610C4AB0 + 88 * k for k in range(5)]


def film_optics(d: Path) -> list[dict]:
    """The optics rows (case filmoptics): see the case. The row memory read after every move (GET:2148), frames on the rows"""
    item = lambda name: [{"token": "GET:2148", "max": 2000}, {"frame": f"opt_{name}.png"}]
    col = look_col()
    s = press("ok", 1500) + press("ok", 1500)
    s += turn("sub", 1, 900) + turn("sub", 1, 2500, "opt_slot.png")               # Natural -> Vivid -> the slot
    s += walk(col, 111, 5372) + item("bloom")                                      # 5029, 5375, (5374,) Bloom
    s += [read(f"sign{k}", a - 4, 12) for k, a in enumerate(SIGN_RECS)]
    s += [read(f"pic{n}", PIC_TABLE + 4 * n, 4) for n in (11424, 4242, 4243)]
    s += [x for _ in range(6) for x in turn("main", 1)] + item("max")             # 1..5, the stop at 5
    s += turn("main", -1) + turn("sub", 1) + turn("sub", -1)                       # 4, 3, 4
    s += press("left", 1200) + press("right", 1200) + item("four")                 # 3, 4
    s += hold("ok", 2500, 2000) + item("reset")                                    # 0
    s += turn("main", 1) + item("one")                                             # 1
    s += press("down", 1500) + item("halation") + turn("main", 1) + turn("main", 1, 1200, "opt_h2.png")   # 1, 2
    if GRAIN_LAST:                          # the grain item after Halation: down to it, on to the strip, back up
        s += press("down", 1500) + item("grain") + press("down", 1500) + item("wrap") + press("up", 1500) + item("wrap_up")
        s += press("up", 1500) + item("wrap_halation")
    else:
        s += press("down", 1500) + item("wrap") + press("up", 1500) + item("wrap_up")   # the strip, Halation again
    s += press("ok", 2000) + item("closed") + press("ok", 1500) + press("ok", 2000) + item("reopen")
    s += turn("main", 1, 1200, "opt_h3.png")                                       # Halation 3: the cursor came back there
    s += walk(col, 5370, 5029) + item("cc")                                        # Bloom, (5374,) 5375, 5029
    s += turn("main", 1, 3000, "opt_trix.png")                                     # preset 2, Tri-X
    s += walk(col, 5029, 5372) + item("trix_bloom") + turn("main", 1)              # Bloom 1
    s += press("down", 1500) + turn("main", 1) + turn("main", 1, 1200, "opt_trix_h.png")              # Halation 1, 2
    s += walk(col, 5370, 5029) + turn("main", -1, 3000, "opt_portra.png")          # Portra 400
    s += walk(col, 5029, 5372) + item("portra_bloom") + turn("main", 1)            # Bloom 2
    s += press("ok", 2000) + [{"frame": "opt_end.png"}, {"token": "WAIT:6000"}]   # the store written
    return s


def stock_sliders(d: Path) -> list[dict]:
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


def film_optics_again(d: Path) -> list[dict]:
    """filmopticsagain: the restored Bloom of Portra 400 on its row, +1"""
    s = press("ok", 1500) + press("ok", 2000) + [{"frame": "opt_again_open.png"}]
    s += walk(look_col(), 111, 5372) + [{"token": "GET:2148", "max": 2000}, {"frame": "opt_again.png"}]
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


def film_curve(d: Path) -> list[dict]:
    """FILMLOOK 1.4, column [111, 5029, 5375]: Portra 400 - the curve (Hi, Sh, two dials at once, Mid by
    INFO, a long OK, a step after it), a step down past the curve (2148 read: not 5374); Tri-X - the curve Sh +1, a step down
    past it. The item under the cursor is read (2148) after every move. The dial labels and pictograms (core 1.28): their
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
    s += press("down", 1500) + item("trix") + turn("main", 1, 1500)                # Sh +1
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


def path_addr() -> int:
    """The address of the loader's path of CORE.BIN in its body (the emulator's loader patch)"""
    return _ctx.loader_addr(b"C:\\OMKIT")


C3D_ID = 0xA26439E8                         # the running C3D drawing's id (CPU 1's bridge): 0 none, 8 a kind-7 one
# The strip's word of the five display tables (editor.c kt): its address, its target as kind 1 and as kind 7
KIND_TABLES = [(0x6051CCCC, 0x6030ED92, 0x6030EDAC), (0x6051CCF8, 0x6030F19C, 0x6030F1B7), (0x6051CD24, 0x6030F3D1, 0x6030F439),
               (0x6051CD50, 0x6030F5B2, 0x6030F627), (0x6051CD7C, 0x6030F7F3, 0x6030F80D)]


def draw_steps(todo: list[tuple]) -> list[dict]:
    """open: the picture mode screen; key: a press and a wait (ms); hold: a key held, then a wait; c3d: what CPU 1 would
    say runs; snap: the words draw_check() looks at"""
    steps = []
    for what, *a in todo:
        if what == "open":
            steps += press("ok", 1500) + press("ok", 1500)
        elif what == "key":
            steps += press(*a)
        elif what == "hold":
            steps += hold(*a)
        elif what == "wait":
            steps += [{"token": f"WAIT:{a[0]}"}]
        elif what == "c3d":
            steps += [{"debug": {"id": "c3d", "op": "write", "addr": hex(C3D_ID), "hex": struct.pack("<I", a[0]).hex()}, "max": 80}]
        else:
            steps += [read(f"{a[0]}_edp", core_symbol("drv_edp_shared") + 0x40000000, 128), read(f"{a[0]}_state", GUI_STATE, 4)]
            steps += [read(f"{a[0]}_kt{k}", t[0] + 0x40000000, 4) for k, t in enumerate(KIND_TABLES)]
            steps += [{"token": "GET:2148", "max": 400}, {"frame": f"draw_{a[0]}.png"}]
    return steps


def draw_check(todo: list[tuple], reads: dict, log: str) -> dict:
    """Every snapshot of draw_steps against what it must show: {snapshot: {word: (seen, wanted)}} of what differs"""
    items = [int(m.group(1)) for m in re.finditer(r'"get":\{"id":2148,"value":(-?\d+)\}', log)]
    wrong = {}
    for k, (_, tag, want) in enumerate(t for t in todo if t[0] == "snap"):
        words = struct.unpack("<32I", bytes.fromhex(reads.get(f"{tag}_edp") or "ff" * 128))
        at = [int.from_bytes(bytes.fromhex(reads.get(f"{tag}_kt{i}") or "00" * 4), "little") for i in range(len(KIND_TABLES))]
        state = bytes.fromhex(reads.get(f"{tag}_state") or "00" * 4)
        item = items[k] if k < len(items) else None
        seen = {"kind": 1 if at == [t[1] for t in KIND_TABLES] else 7 if at == [t[2] for t in KIND_TABLES] else at,
                "list": int(words[23] != 0), "mode": words[4], "full": words[26], "state": state[0] << 8 | state[1], "item": item}
        if want.get("item", 0) < 0:
            seen["item"] = item if item is None or item == -want["item"] else want["item"]
        bad = {w: (seen[w], v) for w, v in want.items() if seen[w] != v}
        if bad:
            wrong[tag] = bad
    return wrong


def scenario(ctx, case: dict) -> dict:
    global _ctx
    _ctx = ctx
    steps = [{"token": "WAIT:3000"}, {"debug": {"id": "h", "op": "halt"}, "max": 80}]
    bits = {"id": "w", "op": "write", "addr": hex(SECTIONS), "hex": struct.pack("<I", 0x3FF).hex()}
    if case.get("sections", True) is True:
        steps.append({"debug": bits, "max": 80})
    if case.get("path_ms"):
        steps.append({"debug": {"id": "p", "op": "write", "addr": hex(path_addr() + 3), "hex": b"X".hex()}, "max": 80})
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
                  {"debug": {"id": "p", "op": "write", "addr": hex(path_addr() + 3), "hex": b"O".hex()}, "max": 80},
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
        steps += draw_steps(case["draw"])
    if case.get("filmcurve"):
        steps += film_curve(case["_dir"])
    if case.get("filmgrain"):
        steps += film_grain(case["_dir"])
    if case.get("filmoptics"):
        steps += film_optics(case["_dir"])
    if case.get("filmopticsagain"):
        steps += film_optics_again(case["_dir"])
    if case.get("stocksliders"):
        steps += stock_sliders(case["_dir"])
    steps += cells
    steps += [{"token": "WAIT:6000"}, read("buf", LOADER_BUF, 16), read("persist", 0xA3457FF0, 8)]
    steps += [read(n, a, size) for n, a, size in case.get("reads", [])]
    if case.get("screen"):
        steps += press("ok", 1200) + press("ok", 2500) + [{"frame": "screen.png"}] + press("menu", 1500) + press("menu", 1500) + [{"token": "WAIT:4000"}]
    if held:
        steps += [{"input": {"type": "key", "id": held, "action": "up"}}]
    if case.get("shooting"):
        steps += [{"frame": "shooting.png"}]
    steps += press("menu", 1500) + [{"frame": "end.png"}, read("done3", LOADER_DONE, 4)]
    # main: the .BIN itself, for the emulator's --main; patch: its manifest, for the old copy (drive.mjs takes the one
    # the emulator in use understands)
    return {"model": "E148", "patch": "../E148_omkit_stub_emu.mf.json", "main": "../../../omkit_stub/build/E148_omkit_stub_emu.BIN",
            "record": "run.jsonl", "steps": steps}


def check(ctx, case: dict, res: dict, reads: dict, log: str, card: Card, d: Path) -> None:
    """The case's own checks after the common ones (emu.py report): they add to res and may clear res["ok"]"""
    global _ctx
    _ctx = ctx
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
                            res["labels_grain"] == ([((0, 0), 4241), ((8, 0), 4240)] if GRAIN_LAST else
                                                    [((8, 0), 4240), ((0, 0), 4241)]))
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