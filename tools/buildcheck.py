#!/usr/bin/env python3
"""Check the build kind of OMKit images: a release image has nothing of the debug build.

    python3 tools/buildcheck.py [--kind release|debug] [--map core.map] CORE.BIN [NAME.OMM ...]
    python3 tools/buildcheck.py --same RELEASE.map DEBUG.map

core and the modules are built in two kinds (docs/build.md, "Release and debug builds"). The code of the debug kind -
the debug service over USB, the task dump, the probes of the camera's state, the test scenario, the log's debug level -
is compiled only with OMK_DEBUG, and this tool checks the result:

  CORE.BIN   names its kind in the text of the log's first line ("OMKit core 1.46 release"). A release image holds
             none of the texts and none of the hardware register addresses listed below; with --map (the linker's map
             of that build) also none of the debug kind's functions and object files.
  NAME.OMM   a debug build of a module holds the text of its debug marker line (OMK_LOG_D in its module_init); a
             release build does not.

A release image also holds what the RAW phase needs (REQUIRED_NAMES with --map), and none of its debug texts.

--same compares the RAW phase's stage functions of two builds - a release's and a debug's, by their linkers' maps (the
object file fxraw.o each map names): the stages (st_*), the layers' and the lens's helpers (fxbh_*, fxh2_*, fxlens_*), the
plan (fx_plan_make) and the executor (fx_run) must be the same bytes in both, so that what a debug build's probe ran on
the camera is what a release build runs. The objects are compared, not the images: the linker relaxes the code of
mn10300 (a call's length follows its distance). A relocation's bytes are masked; its place, type and target must be the
same (a target in the same section by the function and offset it points to; a string's by its section alone). The
stages with a debug trace point (SAME_TRACED) differ by it and are left out.

Without --kind the kind found in CORE.BIN is taken (the modules must be of the same kind). Prints one line per file and
exits 1 when a check fails.
"""
import argparse
import re
import struct
import sys
from pathlib import Path
from typing import NamedTuple

KIND_RE = re.compile(rb"OMKit core (\d+\.\d+) (release|debug) ")
MODULE_MARK = b"a debug build of the module"

# Texts of log lines, settings and files that only the debug kind has
DEBUG_TEXTS = [
    b"power probe", b"viewfinder", b"taskdump", b"[debug]", b"debug:", b"RAM log", b"OMKDBG", b"SHOOT.RUN", b"SHOOT.END",
    b"shoot:", b"hands_free", b"hands-free", b"power_rescue", b"rescue", b"mask_test", b"chroma_test", b"census",
    b"dial trace", b"emu:", b"emu_restart", b"stuck", b"watchdog", b"NMI record", b"core_events", b"fw_cache_inv",
    b"boot: config", b"boot: installing", b"stack: %u of %u bytes used", b"subprocessor clock", b"schedule", b"crumb", b"bench", b"heartbeat",
    b"worker_test", b"bisect", b"lens_jobs", b"lens_y_signed",
]
# Hardware registers only the debug kind reads or writes (little-endian words in the code): the video compositor block
# (the screen or viewfinder word of the probe line), the subprocessor clock, the reset cause
DEBUG_WORDS = {0x9C000000: "video compositor registers", 0x9C000178: "video compositor register 0x178",
               0x98E00000: "subprocessor clock registers", 0x8FF000B0: "reset cause register"}
# Functions of the debug kind (the linker's map): by prefix and by name
DEBUG_PREFIXES = ("dbg_", "taskdump_", "shoot_", "hf_", "dring_", "drv_usb_", "drv_restart_", "drv_emu_", "bis_",
                  "rescue_", "optics_bench", "optics_schedule", "crumb_")
DEBUG_NAMES = {
    "drv_power_probe", "drv_ui_probe", "drv_task_read", "drv_obj_read", "drv_mutex_read", "drv_keep_area", "drv_ptp_add",
    "drv_ptp_call", "drv_ptp_entry", "drv_ptp_send", "drv_ptp_recv", "drv_ptp_recv_len", "drv_ptp_history",
    "drv_mem_readable", "drv_rename", "drv_shutter", "drv_key", "drv_dial", "drv_dial_slot", "drv_dial_step", "drv_reset", "drv_fw_reset", "drv_ok_key", "drv_key_api",
    "drv_app_event", "drv_rtc", "drv_crash_read", "drv_look_trace", "drv_prof_lv_read", "drv_isp_census",
    "drv_look_choose", "drv_look_find", "drv_ev_other_cpu", "drv_edp_gaps", "drv_grain_route_state", "drv_exif_count",
    "log_tee", "log_card", "log_checkpoint", "log_room", "store_card", "core_card_write", "core_card_ok", "core_run",
    "power_cancels", "power_hook_count", "cfg_once", "cfg_once_drop", "cfg_once_str", "omk_ms_add",
}
DEBUG_OBJECTS = ("taskdump.o", "dring.o", "debug.o", "shoot.o", "uiscript.o", "handsfree.o", "memprobe.o", "fxprobe.o")
# The RAW phase: its debug build's functions (the probes, a lens set forced) and texts (its keys, the trace, the dump, the
# full report)
DEBUG_PREFIXES += ("mem_probe_", "drv_fx_")
DEBUG_NAMES |= {"drv_tramp_fx_step", "drv_probe_crumb", "drv_probe_window", "lens_raw_force"}
DEBUG_TEXTS += [b"fx_trace", b"fx_raw", b"fx_lens_set", b"fx_hold", b"fx_dump", b"crumbs before", b"fx: raw R job",
                b"fx: raw W job", b"fx: raw F job", b"fx: raw dump", b"fx: R job", b"raw phase (debug)"]
# ... but these are a release build's too: the image heap's lease (fxlease.c)
RELEASE_PREFIXES = ("drv_fx_lease_", "drv_fx_heap_")
# Functions a release image must have: the RAW phase's steps and its program loader (a release build that lost them
# would run no effect and say nothing)
REQUIRED_NAMES = {"drv_fxr_raw", "drv_fxr_frame", "drv_fxr_h3", "drv_fxr_w", "drv_fxr_setup", "dsp_prog_load",
                  "drv_fx_lease_take", "fxphase_setup"}

# --same: the phase's object, its functions compared, and the stages with a trace point (they differ by it)
SAME_OBJECT = "fxraw.o"
SAME_RE = re.compile(r"^(st_\w+|fxbh_\w+|fxh2_\w+|fxlens_\w+|fx_plan_make|fx_run)(\.\w+\.\d+)*$")
SAME_TRACED = {"st_lensk", "st_lensl", "st_edge", "st_h2src"}
SAME_DEBUG = {"st_mark"}                # the debug mark: a debug build's stage alone
SAME_SKIP_RE = re.compile(r"_why$")     # a code's text (the report's): inlined or not by the report around it


CORE_HEAD = 16                          # CORE.BIN: its head (magic, size, CRC, version), then the image at .text


def image_pointer(data: bytes, at: int, base: int | None) -> bool:
    """A match at `at` whose last byte begins an aligned word of the image that is an address inside the image: the low
    bytes of a pointer to the image's own data after zero bytes (a table of descriptors), not a register's address.
    base - the image's address (.text in the map), None - not known: every match counts"""
    k = at + 3
    if base is None or at % 4 == 0 or (k - CORE_HEAD) % 4 or k + 4 > len(data):
        return False
    (word,) = struct.unpack_from("<I", data, k)
    return base <= word < base + len(data) - CORE_HEAD


def map_symbols(text: str) -> set[str]:
    """The names the linker's map places at an address (lines "   0x6345a010   _name")"""
    return {m.group(1).lstrip("_") for m in re.finditer(r"^\s+0x[0-9a-f]+\s+(_?[A-Za-z]\w*)$", text, re.M)}


def check_core(data: bytes, kind: str | None, map_text: str | None, check_raw: bool = True) -> tuple[str | None, list[str]]:
    faults = []
    kinds = {m.group(2).decode() for m in KIND_RE.finditer(data)}
    if len(kinds) != 1:
        return None, [f"the image names {len(kinds)} build kinds (the text 'OMKit core N.NN release|debug')"]
    found = kinds.pop()
    if kind and found != kind:
        faults.append(f"the image is a {found} build, {kind} expected")
    symbols = map_symbols(map_text) if map_text is not None else None
    text_at = re.search(r"^\.text\s+0x([0-9a-f]+)", map_text, re.M) if map_text is not None else None
    base = int(text_at.group(1), 16) if text_at else None
    if found == "release":
        for t in DEBUG_TEXTS:
            if t in data:
                faults.append(f"text of the debug build: {t.decode()!r}")
        for word, name in DEBUG_WORDS.items():
            pat = struct.pack("<I", word)
            at = [m.start() for m in re.finditer(re.escape(pat), data)]
            if any(not image_pointer(data, i, base) for i in at):
                faults.append(f"the word {word:#010x} ({name}) is in the image")
        if symbols is not None:
            bad = sorted(s for s in symbols if s in DEBUG_NAMES or (s.startswith(DEBUG_PREFIXES) and
                                                                     not s.startswith(RELEASE_PREFIXES)))
            if bad:
                faults.append("functions of the debug build: " + ", ".join(bad))
            objs = [o for o in DEBUG_OBJECTS if re.search(r"[/\\]" + re.escape(o) + r"\b", map_text)]
            if objs:
                faults.append("object files of the debug build: " + ", ".join(objs))
            if check_raw:
                faults += check_required(symbols)
    elif symbols is not None and "dbg_service" not in symbols:
        faults.append("a debug build without the debug service (dbg_service is not in the map)")
    return found, faults


def check_required(symbols: set[str]) -> list[str]:
    miss = sorted(REQUIRED_NAMES - symbols)
    return ["functions the release needs are not in the map: " + ", ".join(miss)] if miss else []


# ---- ELF32 little-endian relocatable objects (mn10300): sections, symbols, relocations ----

class Sym(NamedTuple):
    name: str
    value: int
    size: int
    kind: int                           # STT_*: 0 NOTYPE, 1 OBJECT, 2 FUNC, 3 SECTION
    shndx: int                          # 0 - undefined (another object's)
    bind: int                           # STB_*: 0 LOCAL, 1 GLOBAL


class Elf(NamedTuple):
    sections: list[tuple[str, int, bytes]]  # name, type, bytes
    symbols: list[Sym]
    relocs: dict[int, list[tuple[int, int, int, int]]]     # the section a table applies to: (offset, type, symbol, addend)


def elf_read(path: Path) -> Elf:
    data = path.read_bytes()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise ValueError(f"{path}: not a 32-bit little-endian ELF file")
    shoff, = struct.unpack_from("<I", data, 32)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 46)
    hdrs = [struct.unpack_from("<IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    strs = data[hdrs[shstrndx][4]:hdrs[shstrndx][4] + hdrs[shstrndx][5]]

    def cstr(tab: bytes, at: int) -> str:
        return tab[at:tab.index(b"\0", at)].decode("ascii", "replace")

    sections = [(cstr(strs, h[0]), h[1], data[h[4]:h[4] + h[5]] if h[1] != 8 else b"") for h in hdrs]
    symbols: list[Sym] = []
    relocs: dict[int, list[tuple[int, int, int, int]]] = {}
    for h in hdrs:
        if h[1] == 2:                       # SHT_SYMTAB
            names = data[hdrs[h[6]][4]:hdrs[h[6]][4] + hdrs[h[6]][5]]
            for k in range(h[5] // 16):
                nm, val, size, info, _, ndx = struct.unpack_from("<IIIBBH", data, h[4] + 16 * k)
                name = cstr(names, nm) if info & 15 != 3 else sections[ndx][0]
                symbols.append(Sym(name.lstrip("_") if info & 15 != 3 else name, val, size, info & 15, ndx, info >> 4))
    for h in hdrs:
        if h[1] == 4:                       # SHT_RELA: (offset, info, addend)
            relocs[h[7]] = [(o, i & 0xff, i >> 8, a) for o, i, a in
                            (struct.unpack_from("<IIi", data, h[4] + 12 * k) for k in range(h[5] // 12))]
    return Elf(sections, symbols, relocs)


def elf_functions(e: Elf) -> dict[str, Sym]:
    """The object's functions by name (a local name the first time it is seen)"""
    out: dict[str, Sym] = {}
    for s in e.symbols:
        if s.kind == 2 and s.size and s.name not in out:
            out[s.name] = s
    return out


def elf_where(e: Elf, shndx: int, at: int) -> str:
    """A place in a section: the function and offset in it for code, else the section's name"""
    for s in e.symbols:
        if s.kind == 2 and s.shndx == shndx and s.value <= at < s.value + max(s.size, 1):
            return f"{s.name}+{at - s.value:#x}"
    return e.sections[shndx][0]


def elf_body(e: Elf, f: Sym) -> tuple[bytes, list[tuple[int, int, str]]]:
    """A function's bytes with its relocations' bytes zeroed, and its relocations: (offset in it, type, target)"""
    code = bytearray(e.sections[f.shndx][2][f.value:f.value + f.size])
    out = []
    for off, typ, si, add in e.relocs.get(f.shndx, []):
        if not f.value <= off < f.value + f.size:
            continue
        k = off - f.value
        width = {1: 4, 2: 2, 3: 1, 4: 4, 5: 2, 6: 1}.get(typ, 0)  # R_MN10300_32 16 8 PCREL32 PCREL16 PCREL8
        code[k:k + width] = bytes(len(code[k:k + width]))
        s = e.symbols[si] if si < len(e.symbols) else None
        if s is None:
            target = "?"
        elif s.kind == 3 or (s.kind == 0 and s.name.startswith(".L")):
            # a section's symbol or a local label (kept for the linker's relaxation): where in the section
            at = add + (s.value if s.kind == 0 else 0)
            sec = e.sections[s.shndx][0] if s.shndx < len(e.sections) else "?"
            target = elf_where(e, s.shndx, at) if sec == ".text" else sec
        else:                               # a static variable's name without the compiler's number (cs.4)
            name = re.sub(r"\.\d+$", "", s.name) if s.kind == 1 else s.name
            target = f"{name}{add:+d}" if add else name
        out.append((k, typ, target))
    return bytes(code), out


def map_object(map_text: str, name: str) -> Path | None:
    m = re.search(r"^\s*\.text\s+0x[0-9a-f]+\s+0x[0-9a-f]+\s+(\S*[/\\]" + re.escape(name) + r")$", map_text, re.M)
    return Path(m.group(1)) if m else None


def check_same(map_a: Path, map_b: Path) -> int:
    objs = []
    for m in (map_a, map_b):
        o = map_object(m.read_text(encoding="utf-8", errors="replace"), SAME_OBJECT)
        if o is None or not o.exists():
            print(f"  FAIL  same: {SAME_OBJECT} not found by {m}")
            return 1
        objs.append(o)
    ea, eb = elf_read(objs[0]), elf_read(objs[1])
    fa, fb = elf_functions(ea), elf_functions(eb)

    def base(n: str) -> str:
        return n.split(".", 1)[0]

    def picked(names) -> set[str]:
        return {n for n in names if SAME_RE.match(n) and base(n) not in SAME_TRACED | SAME_DEBUG and
                not SAME_SKIP_RE.search(base(n))}

    pick_a, pick_b = picked(fa), picked(fb)
    faults = []
    for n in sorted(pick_a ^ pick_b):
        faults.append(f"{n}: a function of {objs[0] if n in pick_a else objs[1]} alone (inlined in the other build?)")
    same = 0
    for n in sorted(pick_a & pick_b):
        ca, ra = elf_body(ea, fa[n])
        cb, rb = elf_body(eb, fb[n])
        if ca != cb:
            at = next((i for i in range(min(len(ca), len(cb))) if ca[i] != cb[i]), min(len(ca), len(cb)))
            faults.append(f"{n}: the bytes differ ({len(ca)} and {len(cb)} bytes, first at {at:#x})")
        elif ra != rb:
            d = next((i for i in range(min(len(ra), len(rb))) if ra[i] != rb[i]), min(len(ra), len(rb)))
            faults.append(f"{n}: the relocations differ (#{d}: {ra[d] if d < len(ra) else '-'} and "
                          f"{rb[d] if d < len(rb) else '-'})")
        else:
            same += 1
    for f in faults:
        print(f"  FAIL  same: {f}")
    if not faults:
        traced = sorted(n for n in fa if base(n) in SAME_TRACED)
        print(f"  ok    same: {same} functions of the RAW phase the same in both builds ({SAME_OBJECT}); "
              f"with a trace point, not compared: {', '.join(traced) or '-'}")
    return 1 if faults or not same else 0


def check_module(data: bytes, kind: str) -> list[str]:
    has = MODULE_MARK in data
    if kind == "release" and has:
        return ["the module is a debug build (its debug marker line is in the file)"]
    if kind == "debug" and not has:
        return ["the module is not a debug build (no debug marker line in the file)"]
    return []


def main() -> int:
    ap = argparse.ArgumentParser(description="Check the build kind of CORE.BIN and of modules")
    ap.add_argument("--kind", choices=("release", "debug"))
    ap.add_argument("--map", help="the linker's map of the core build (core.map)")
    ap.add_argument("--no-raw", action="store_true", help="skip om5m2 RAW-phase required-symbol check")
    ap.add_argument("--same", nargs=2, metavar=("RELEASE.map", "DEBUG.map"),
                    help="compare the RAW phase's stage functions of two builds")
    ap.add_argument("files", nargs="*")
    args = ap.parse_args()
    if args.same:
        return check_same(Path(args.same[0]), Path(args.same[1]))
    if not args.files:
        ap.error("no image to check")
    kind = args.kind
    failed = False
    files = sorted(args.files, key=lambda f: not f.upper().endswith(".BIN"))   # core first: it names the kind
    for name in files:
        data = Path(name).read_bytes()
        if name.upper().endswith(".BIN"):
            map_text = Path(args.map).read_text(encoding="utf-8", errors="replace") if args.map else None
            found, faults = check_core(data, kind, map_text, check_raw=not args.no_raw)
            kind = kind or found
            what = f"{found or '?'} build, {len(data)} bytes" + ("" if args.map else " (no map: texts and words only)")
        else:
            if not kind:
                print(f"  FAIL  {name}: no --kind and no CORE.BIN to take it from")
                failed = True
                continue
            faults = check_module(data, kind)
            what = f"{kind} build, {len(data)} bytes"
        if faults:
            failed = True
            print(f"  FAIL  {name}: {what}")
            for f in faults:
                print(f"        {f}")
        else:
            print(f"  ok    {name}: {what}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
