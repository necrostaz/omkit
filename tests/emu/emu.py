"""OMKit's emulator tests: the loader, core and the modules run on the camera's own firmware in om-emu, the emulator of
the firmware (https://github.com/flatpanda/om-emu), with our patches to it. Guide: docs/emulator.md.

    python3 tests/emu/emu.py setup [--firmware FILE | --download]   om-emu at the pinned commit with our patches, the
                                                       firmware, the loader for the emulator, the blank card
    python3 tests/emu/emu.py build [--kind KIND]        core and the modules for the emulator, the card bundle
    python3 tests/emu/emu.py run [--kind KIND] [CASE ...]   the cases (all of the kind without a list), one at a time
    python3 tests/emu/emu.py list [--kind KIND]
    python3 tests/emu/emu.py all [--firmware FILE | --download]   setup, build and every case of both kinds (make test-emu)

KIND: debug, release or both (the default). Everything is made under build/emu/ of this tree. The firmware is not part
of OMKit: you get the official file yourself (docs/emulator.md, "The firmware"); --download has om-emu's own tool
fetch it from the manufacturer's update server. Environment: OMK_FIRMWARE=FILE (as
--firmware), OMK_EMU_DIR=<folder> (another om-emu folder, made by setup), NODE=<node binary>, TC=<toolchain prefix> (as
for make), OMK_STRICT=0 (the emulator's strict mode off, for a comparison only: a case does not pass so).
"""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]                                  # the public tree
sys.path.insert(0, str(HERE))
from card import Card  # noqa: E402

WORK = ROOT / "build" / "emu"
EMU = Path(os.environ.get("OMK_EMU_DIR", WORK / "om-emu")).resolve()
NODE = os.environ.get("NODE", "node")
PATCHES = HERE / "patches"
PLATFORM = ROOT / "release" / "platforms" / "om5m2" / "fw1100"
MODEL = "E148"
FW_NAME = "OLY_E_148_1100_0000_0000.BIN"
LOADER_PATCH = HERE / "loader_emu.json"
LOADER = WORK / "loader" / "E1489999.BIN"               # the patched firmware the emulator starts (--main)
BLANK = WORK / "blank.omsd"                             # a card the firmware formatted (bin/card.mjs new)
FIRMWARE = WORK / "firmware" / FW_NAME                 # setup's copy of the official file (om-emu's folder may be made again)
SAFE = WORK / "safe.bin"                                # the image engine's safe program, from the firmware file
BUNDLE = WORK / "bundle" / "OMKIT"                      # the card's data as a release ships it (the tree's tools)
MODULES = ("hello", "creatprf", "filmlook")
EXTENSIONS = ("hellox", "drawx")
STRICT = os.environ.get("OMK_STRICT", "1") not in ("0", "off", "")

# The image engine's safe program: 0x600 bytes of the firmware's data block (component 0x0106) at flash 0x44464400
# (the block starts at 0x42d40020), CRC-32 0x6276987c. core reads it from the NAND; the emulator models no NAND but the
# file system's area, so the tests put it into memory for core (cases.py, SAFE_DEBUG and SAFE_RELEASE)
SAFE_KIND, SAFE_AT, SAFE_LEN, SAFE_CRC = 0x0106, 0x44464400 - 0x42D40020, 0x600, 0x6276987C

# The firmware's places a healthy session never reaches (patch omkit-trip stops the session there): its restart on
# request (0x60058ae0, and 0x60058af1 on the NMI path) and its NMI handler (0x60059bb1). OM_EMU_TRIP in the environment
# replaces the list (empty: none)
TRIPS = "0x60058ae0:restart-request,0x60058af1:restart-after-nmi,0x60059bb1:nmi-handler"
# The strict mode's rule: a store through the cached view into the range the camera's memory guard watches (main up to
# the end of section 6) is an NMI and a restart on the camera; the emulator models no guard, so the tests fail on it
GUARD = (0x60000200, 0x60CBE800)
CORE_IMAGE = (0x63400000, 0x63500000)                   # core's own code (the store sites that are ours)
ERRLOG_STOCK = {"0x37005207"}                           # the firmware's error log codes of a stock start in the emulator
# Codes read and explained, not a finding: 0x3b100030 - the image layer's draw order builder (0x60888252) is given a
# buffer that is neither of the two the GUI registered; in the emulator the camera side answers 0. Reached by the
# editors' pictures
ERRLOG_KNOWN = {"0x3b100030"}
HEAD = "OMKit core "


def say(*a) -> None:
    print(*a, flush=True)


def sh(cmd: list, cwd: Path = ROOT, env: dict | None = None, quiet: bool = False) -> None:
    r = subprocess.run(cmd, cwd=cwd, env={**os.environ, **(env or {})},
                       stdout=subprocess.DEVNULL if quiet else None)
    if r.returncode:
        raise SystemExit(f"failed ({r.returncode}): {' '.join(map(str, cmd))}")


def firmware_tool():
    spec = importlib.util.spec_from_file_location("omkit_firmware", ROOT / "release" / "user" / "omkit_firmware.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def platform() -> dict:
    return json.loads((PLATFORM / "platform.json").read_text(encoding="utf-8"))


# ---- setup ----------------------------------------------------------------------------------------------------------

def pinned() -> tuple[str, str]:
    """The pinned upstream commit and its URL (patches/UPSTREAM: '<commit> <date> <url>')."""
    commit, _, url = (PATCHES / "UPSTREAM").read_text(encoding="ascii").split()[:3]
    return commit, url


def series() -> list[Path]:
    names = [x.strip() for x in (PATCHES / "series").read_text(encoding="ascii").splitlines()]
    return [PATCHES / x for x in names if x and not x.startswith("#")]


def stamp() -> str:
    """What the om-emu folder is made of: the pinned commit and the patches' bytes."""
    h = hashlib.sha256(pinned()[0].encode())
    for p in series():
        h.update(p.read_bytes())
    return h.hexdigest()


def find_firmware(given: str | None) -> Path | None:
    for f in (given, os.environ.get("OMK_FIRMWARE"), FIRMWARE, EMU / "fw" / FW_NAME):
        if f and Path(f).is_file():
            return Path(f).resolve()
    return None


def need_tools() -> None:
    """git and node 22 or newer (om-emu's requirement), with a clear word when one is missing"""
    if not shutil.which("git"):
        raise SystemExit("git not found: install it (docs/emulator.md, \"Requirements\")")
    try:
        out = subprocess.run([NODE, "--version"], capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        raise SystemExit(f"node not found ({NODE}): install Node.js 22 or newer and put it on PATH, or give NODE=<file> "
                         "(docs/emulator.md, \"Requirements\")") from None
    major = int(re.match(r"v(\d+)", out).group(1)) if re.match(r"v\d+", out) else 0
    if major < 22:
        raise SystemExit(f"node {out}: om-emu needs Node.js 22 or newer (docs/emulator.md, \"Requirements\")")


def setup(firmware: str | None, download: bool = False) -> None:
    need_tools()
    commit, url = pinned()
    mark = EMU / ".omkit-stamp"
    if not (mark.is_file() and mark.read_text(encoding="ascii").strip() == stamp()):
        if EMU.exists():
            say(f"om-emu: {EMU} is not the pinned commit with these patches: made again")
            shutil.rmtree(EMU)
        say(f"om-emu: cloning {url} at {commit[:12]}")
        EMU.parent.mkdir(parents=True, exist_ok=True)
        sh(["git", "-c", "core.autocrlf=false", "clone", "-q", url, str(EMU)])
        git = ["git", "-C", str(EMU), "-c", "core.autocrlf=false", "-c", "user.name=omkit", "-c", "user.email=omkit@localhost"]
        sh(git + ["checkout", "-q", "-B", "omkit", commit])
        for p in series():
            say(f"om-emu: patch {p.name}")
            sh(git + ["am", "-q", str(p)])
        mark.write_text(stamp() + "\n", encoding="ascii")
    env = {"OM_EMU_MODEL": MODEL}       # without it om-emu's tools take another model and download its firmware
    fw = find_firmware(firmware)
    if fw is None and download:
        say("firmware: om-emu's fetch-fw.mjs downloads it from the manufacturer's update server")
        sh([NODE, "emu/bin/fetch-fw.mjs", "--model", MODEL], cwd=EMU, env=env)
        fw = find_firmware(None)
    if fw is None:
        raise SystemExit(f"no firmware: give the official {FW_NAME} with --firmware FILE or OMK_FIRMWARE=FILE, or put it "
                         f"into {FIRMWARE.parent}, or let om-emu download it with --download (docs/emulator.md, \"The firmware\")")
    official = platform()["official_file"]
    data = fw.read_bytes()
    if len(data) != official["size"] or hashlib.sha256(data).hexdigest() != official["sha256"]:
        raise SystemExit(f"{fw}: not the official {FW_NAME} (size or SHA-256 differ)")
    for copy in (FIRMWARE, EMU / "fw" / FW_NAME):
        copy.parent.mkdir(parents=True, exist_ok=True)
        if fw != copy.resolve():
            shutil.copyfile(fw, copy)
    sh([NODE, "emu/bin/fetch-fw.mjs", "--model", MODEL], cwd=EMU, env=env)
    tool = firmware_tool()
    comps = tool.parse_container(data)
    block = next(c["payload"] for c in comps if c["kind"] == SAFE_KIND)
    safe = block[SAFE_AT:SAFE_AT + SAFE_LEN]
    if zlib.crc32(safe) != SAFE_CRC:
        raise SystemExit("the safe program's bytes in the firmware file are not the expected ones")
    SAFE.write_bytes(safe)
    LOADER.parent.mkdir(parents=True, exist_ok=True)
    LOADER.write_bytes(tool.apply_patch(data, platform(), json.loads(LOADER_PATCH.read_text(encoding="utf-8"))))
    say(f"loader: {LOADER.relative_to(ROOT)}")
    if not BLANK.is_file():
        say("card: a blank card, formatted by the firmware")
        tmp = WORK / "blank.tmp.omsd"
        tmp.unlink(missing_ok=True)
        sh([NODE, "emu/bin/card.mjs", "new", str(tmp), "--model", MODEL], cwd=EMU, env=env, quiet=True)
        tmp.replace(BLANK)
    say("setup: done")


# ---- build ----------------------------------------------------------------------------------------------------------

def make_args() -> list[str]:
    return [f"TC={os.environ['TC']}"] if os.environ.get("TC") else []


def out_dir(kind: str) -> Path:
    return WORK / kind


def emu_flash_read(out: Path) -> None:
    """A release image for the emulator: the emulator models no NAND but the file system's area, and core's read of the
    safe program (the firmware's flash read, 0x60179b28) would end the session. The release image is taken as it is,
    except its thunk _drv_fw_flash_read: the firmware call is replaced by nops and the answer is the destination address
    (a1, the third argument), as the firmware would answer; the safe program's bytes are put there by the case. The
    image as built is kept as CORE.SHIP"""
    mp = (out / "core.map").read_text()
    base = int(re.search(r"^\.text\s+0x([0-9a-f]+)", mp, re.M).group(1), 16)
    at = int(re.search(r"^\s+0x([0-9a-f]+)\s+_?drv_fw_flash_read$", mp, re.M).group(1), 16) - base
    body = bytearray((out / "core.body").read_bytes())
    if body[at + 9] != 0xDD or body[at + 0x13:at + 0x15] != bytes([0xF1, 0xD0]):
        raise SystemExit(f"_drv_fw_flash_read at {at + base:#x}: not the known thunk")
    body[at + 9:at + 16] = bytes([0xCB]) * 7                  # call f_flash_read -> nop x 7
    body[at + 0x13:at + 0x15] = bytes([0xF1, 0xD4])            # mov a0,d0 -> mov a1,d0
    sys.path.insert(0, str(ROOT / "tools"))
    import pack  # noqa: E402
    shutil.copyfile(out / "CORE.BIN", out / "CORE.SHIP")
    (out / "CORE.BIN").write_bytes(pack.pack(bytes(body)))


def task_entries(out: Path) -> list[int]:
    """The task entries the emulator's kernel guard must let start (patch omkit-extra-tasks): the loader's task (its
    body's code after 'mov 0x10' ... as the kernel takes it, in the disassembler's notation) and core's own task"""
    patch = json.loads(LOADER_PATCH.read_text(encoding="utf-8"))
    edit = next(e for e in patch["components"][0]["edits"] if e["name"] == "omk_hook")
    code = bytes.fromhex(" ".join(edit["bytes"]))
    task = int(edit["address"], 16) + code.index(b"\xdf\x00\x10") + 3
    entries = [task - 0x60021020 + 0x50000000]
    m = re.search(r"^\s+0x([0-9a-f]+)\s+_?drv_tramp_optics_worker$", (out / "core.map").read_text(), re.M)
    if m:
        entries.append(int(m.group(1), 16))
    return entries


def build(kind: str) -> None:
    out = out_dir(kind)
    shutil.rmtree(out, ignore_errors=True)      # objects of another tree or kind must not count as fresh
    extra = ["EXTRA=-DOMK_EMU"] if kind == "debug" else []
    sh(["make", "-s", f"BUILD={kind}", f"OUT={out}"] + extra + make_args(), quiet=True)
    if kind == "release":
        emu_flash_read(out)
    for m in MODULES:
        sh(["make", "-s", "-C", "src/modules", f"MOD={m}", f"BUILD={kind}", f"OUT={out / 'modules'}"] + make_args(), quiet=True)
    for e in EXTENSIONS:
        sh(["make", "-s", "-C", "src/ext", f"EXT={e}", f"BUILD={kind}", f"OUT={out / 'ext'}"] + make_args(), quiet=True)
    (out / "tasks.txt").write_text(",".join(hex(e) for e in task_entries(out)), encoding="ascii")
    say(f"build {kind}: core {(out / 'CORE.BIN').stat().st_size} bytes, modules {', '.join(m.upper() for m in MODULES)}, "
        f"extensions {', '.join(e.upper() for e in EXTENSIONS)}")


def bundle() -> None:
    """The card's data of a release: grain tiles, presets, the image engine's programs, the lens tables, OMKIT.INI"""
    shutil.rmtree(BUNDLE.parent, ignore_errors=True)
    BUNDLE.mkdir(parents=True)
    py = sys.executable
    sh([py, "tools/grainset.py", "copy", str(BUNDLE / "GRAIN")], quiet=True)
    sh([py, "tools/presetset.py", "copy", str(BUNDLE / "FILMLOOK")], quiet=True)
    sh([py, "tools/dspset.py", "copy", "dsp", str(BUNDLE / "DSP")], quiet=True)
    sh([py, "tools/dspset.py", "copy", "lens", str(BUNDLE / "LENS")], quiet=True)
    mods = re.search(r"^RELEASE_MODULES := (.*)$", (ROOT / "Makefile").read_text(), re.M).group(1).split()
    sh([py, "tools/cardini.py", "write", str(BUNDLE / "OMKIT.INI")] + mods, quiet=True)


# ---- run ------------------------------------------------------------------------------------------------------------

class Ctx:
    """What the cases see of a run: the kind, the build, the card's data, the firmware's bytes for core"""

    def __init__(self, kind: str):
        self.kind = kind
        self.out = out_dir(kind)
        self.core = self.out / "CORE.BIN"
        self.modules = self.out / "modules"
        self.bundle = BUNDLE
        self.root = ROOT
        self.cases = WORK / "cases" / kind

    def blob(self, name: str) -> bytes:
        if name == "safe":
            return SAFE.read_bytes()
        raise KeyError(name)

    def loader_addr(self, what: bytes) -> int:
        """The address of these bytes in the loader's body (the emulator's loader patch)"""
        patch = json.loads(LOADER_PATCH.read_text(encoding="utf-8"))
        edit = next(e for e in patch["components"][0]["edits"] if e["name"] == "omk_hook")
        return int(edit["address"], 16) + bytes.fromhex(" ".join(edit["bytes"])).index(what)

    def symbol(self, name: str) -> int:
        m = re.search(r"^\s+0x([0-9a-f]+)\s+_?" + re.escape(name) + r"$", (self.out / "core.map").read_text(), re.M)
        if not m:
            raise SystemExit(f"{name}: not in the map of the {self.kind} build (a case of the emulator's probes needs "
                             "the debug build)")
        return int(m.group(1), 16)


def strict_report(log: str) -> dict | None:
    """The strict mode's findings of a session: {"guarded": stores through the cached view into the watched range,
    "misaligned", "ours": the other stores of patched bytes and of core's code, by view, "stock": the count of stock
    sites, "dropped"}. The emulator keeps the first few addresses of a site only"""
    m = re.search(r"^\S+ strict (\{.*\})$", log, re.M)
    if not m:
        return None
    doc = json.loads(m.group(1))
    out = {"guarded": [], "misaligned": [], "ours": {"cached": 0, "uncached": 0}, "stock": 0, "other": [],
           "dropped": doc.get("dropped", 0)}
    for f in doc.get("findings", []):
        site = int(f["site"], 16)
        ours = bool(f.get("patched")) or CORE_IMAGE[0] <= site < CORE_IMAGE[1]
        addrs = [int(a, 16) for a in f.get("addrs", [f["addr"]])]
        if f["class"] == "misaligned":
            out["misaligned"].append(f"{f['site']} {f['dir']} {f['addr']} size {f['size']}")
        elif f["class"] == "image-store":
            hit = [a for a in addrs if GUARD[0] <= a < GUARD[1]]
            if hit:
                out["guarded"].append(f"{f['site']}{' (ours)' if ours else ' (stock)'} -> {hit[0]:#010x} x {f['n']}")
            elif ours:
                out["ours"]["cached" if addrs[0] < 0xA0000000 else "uncached"] += 1
            else:
                out["stock"] += 1
        else:
            out["other"].append(f"{f['class']} {f['site']} {f['addr']}")
    return out


def run(cases, ctx: Ctx, name: str) -> dict:
    case = cases.CASES[name]
    d = ctx.cases / name
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    card_path = d / "card.omsd"
    shutil.copyfile(ctx.cases / case["reuse"] / "card.omsd" if case.get("reuse") else BLANK, card_path)
    card = Card(card_path)
    cases.fill_card(ctx, case, card)
    card.save()
    scen = cases.scenario(ctx, dict(case, _dir=d))
    scen["main"] = os.path.relpath(LOADER, d)
    (d / "scen.json").write_text(json.dumps(scen, indent=1), encoding="utf-8")
    env = {"OM_EMU_MODEL": MODEL, "OM_EMU_CARD": str(card_path),
           "OM_EMU_EXTRA_TASKS": (ctx.out / "tasks.txt").read_text(encoding="ascii").strip(),
           "OM_EMU_TRIP": os.environ.get("OM_EMU_TRIP", TRIPS), "OM_STRICT": "1" if STRICT else ""}
    timeout = case.get("timeout", 150)
    with open(d / "run.log", "wb") as f:
        try:
            p = subprocess.run([NODE, str(HERE / "drive.mjs"), str(EMU), str(d / "scen.json")], cwd=EMU,
                               env={**os.environ, **env}, stdout=f, stderr=subprocess.STDOUT, timeout=timeout)
            rc = p.returncode
        except subprocess.TimeoutExpired:
            rc = "timeout"
    return report(cases, ctx, name, rc)


def debug_level(ctx: Ctx, name: str, fallback):
    """Whether an expected line is of the debug level: the case file's own list says so (fallback: lines a release build
    does not write, whatever their level), or in the debug run of the same case (run before the release one) the first
    line that has it is of the level D"""
    try:
        text = Card(WORK / "cases" / "debug" / name / "card.omsd").get("OMKIT/LOG", "CORE.LOG") or b""
    except (OSError, SystemExit):
        return fallback
    levels = [(m.group(1), m.group(2)) for m in re.finditer(rb"^\s*\d+ ([A-Z]) (.*)$", text, re.M)]

    def debug_only(e: bytes) -> bool:
        first = next((lv for lv, line in levels if e in line), None)
        return fallback(e) or first == b"D"
    return debug_only


def report(cases, ctx: Ctx, name: str, rc) -> dict:
    case = cases.CASES[name]
    if isinstance(case.get(ctx.kind), dict):        # what a case expects of this kind instead (its "release" or "debug")
        case = dict(case, **case[ctx.kind])
    d = ctx.cases / name
    log = (d / "run.log").read_text(encoding="utf-8", errors="replace")
    reads = {}
    for m in re.finditer(r'debug read (\{"id":"(\w+)".*)', log):
        try:
            reads[m.group(2)] = json.loads(m.group(1)).get("hex")
        except json.JSONDecodeError:
            reads[m.group(2)] = m.group(1)[:80]
    card = Card(d / "card.omsd")
    try:
        text = card.get("OMKIT/LOG", "CORE.LOG")
    except SystemExit:                  # no LOG folder: core did not run or wrote nothing
        text = None
    res = {"case": name, "kind": ctx.kind, "rc": rc, "done": reads.get("done"),
           "errors": re.findall(r"ERROR.*|FirmwareError.*|phase error.*|OM_EMU_TRIP: the firmware reached[^\\\"]*|"
                                r"(?:NavError|PlayError): (?:[^\"\\]|\\.)*", log)}
    if case.get("errors_ok"):           # the emulator's end of the session the case expects (a regular expression)
        res["errors"] = [e for e in res["errors"] if not re.search(case["errors_ok"], e)]
    if ctx.kind == "release":           # the lines of the debug level are not a release build's
        debug_only = debug_level(ctx, name, cases.debug_line)
        case = dict(case)
        for key in ("expect", "sequence"):
            if case.get(key):
                case[key] = [e for e in case[key] if not debug_only(e)]
        if case.get("counts"):
            case["counts"] = {e: n for e, n in case["counts"].items() if not debug_only(e)}
    ok_log = bool(text and HEAD.encode() in text and b" ready, api " in text)
    res["missing"] = [e.decode() for e in case.get("expect", []) if not text or e not in text]
    # The firmware's own error log in the session (the emulator's record): its codes with counts. Told, not judged
    codes: dict[str, int] = {}
    for m in re.finditer(r'"errlog":\{([^}]*)\}', log):
        for code, n in re.findall(r'"(0x[0-9a-f]+)":(\d+)', m.group(1)):
            codes[code] = codes.get(code, 0) + int(n)
    res["errlog_new"] = sorted(set(codes) - ERRLOG_STOCK - ERRLOG_KNOWN)
    strict = strict_report(log)
    absent = case.get("absent", []) + (cases.RELEASE_ABSENT if ctx.kind == "release" else [])
    res["present"] = [e.decode() for e in absent if text and e in text]       # lines that must not be there
    if text and HEAD.encode() in text and not re.search(rb"OMKit core \d+\.\d+ " + ctx.kind.encode() + rb" \(", text):
        res["present"].append(f"the log's first line does not name a {ctx.kind} build")
    res["written"] = []                 # files_absent: files core must not have written
    for folder, fname in case.get("files_absent", []):
        try:
            if card.get(folder, fname) is not None:
                res["written"].append(folder + "/" + fname)
        except SystemExit:
            pass
    if case.get("map_absent"):          # symbols the build must not have and strings its image must not
        found = sorted(set(re.findall(r"^\s+0x[0-9a-f]+\s+(\S*(?:" + case["map_absent"] + r")\S*)$",
                                      (ctx.out / "core.map").read_text(errors="replace"), re.M)))
        res["present"] += ["core.map: " + f for f in found[:8]]
    if case.get("bin_absent"):
        image = ctx.core.read_bytes()
        res["present"] += ["CORE.BIN: " + e.decode() for e in case["bin_absent"] if e in image]
    res["ok"] = (ok_log == case["log"] and not res["errors"] and not res["missing"] and not res["present"] and
                 not res["written"])
    if strict is not None:
        res["strict"] = {k: v for k, v in strict.items() if k in ("guarded", "misaligned") and v}
        res["ok"] = res["ok"] and not strict["guarded"] and not strict["misaligned"]
    elif STRICT:
        res["ok"] = False
        res["strict"] = "no strict report from the session"
    if case.get("sequence") and text:   # these lines in this order
        at, res["out_of_order"] = 0, []
        for e in case["sequence"]:
            k = text.find(e, at)
            if k < 0:
                res["out_of_order"].append(e.decode())
            else:
                at = k + len(e)
        res["ok"] = res["ok"] and not res["out_of_order"]
    if case.get("counts") and text:
        res["counts"] = {e.decode(): text.count(e) for e in case["counts"] if text.count(e) != case["counts"][e]}
        res["ok"] = res["ok"] and not res["counts"]
    cases.check(ctx, case, res, reads, log, card, d)
    return res


def run_kind(kind: str, names: list[str]) -> list[str]:
    need_tools()
    import cases
    ctx = Ctx(kind)
    if not ctx.core.is_file():
        raise SystemExit(f"no {kind} build: run `{Path(sys.argv[0]).name} build` first")
    # om-emu must be the pinned commit with these patches and have the firmware unpacked: its player would otherwise
    # download the firmware from the manufacturer by itself
    mark = EMU / ".omkit-stamp"
    blocks = list((EMU / "unpacked" / MODEL).glob("*.0100.bin")) + list((EMU / "unpacked" / MODEL).glob("*.0101.bin"))
    if not (LOADER.is_file() and BLANK.is_file() and SAFE.is_file() and len(blocks) == 2 and mark.is_file()
            and mark.read_text(encoding="ascii").strip() == stamp()):
        raise SystemExit(f"om-emu is not set up (or its patches changed): run `{Path(sys.argv[0]).name} setup` first")
    names = names or cases.names(kind)
    failed = []
    for name in names:
        if name not in cases.CASES:
            raise SystemExit(f"{name}: no such case")
        t = time.time()
        r = run(cases, ctx, name)
        (ctx.cases / name / "result.json").write_text(json.dumps(r, indent=1, ensure_ascii=False), encoding="utf-8")
        why = {k: v for k, v in r.items() if k not in ("case", "kind", "ok", "done") and v and k != "rc"}
        say(f"{'ok  ' if r['ok'] else 'FAIL'} {kind:7} {name:20} {time.time() - t:5.1f} s" +
            ("" if r["ok"] else f"  rc={r['rc']} {json.dumps(why)[:600]}"))
        if not r["ok"]:
            failed.append(f"{kind}:{name}")
    return failed


def main() -> int:
    ap = argparse.ArgumentParser(description="OMKit's emulator tests (docs/emulator.md)")
    ap.add_argument("cmd", choices=("setup", "build", "run", "list", "all"))
    ap.add_argument("cases", nargs="*")
    ap.add_argument("--kind", choices=("debug", "release", "both"), default="both")
    ap.add_argument("--firmware", metavar="FILE", help=f"the official {FW_NAME} (setup, all)")
    ap.add_argument("--download", action="store_true", help="no file: om-emu fetches it from the manufacturer (setup, all)")
    a = ap.parse_intermixed_args()
    kinds = ["debug", "release"] if a.kind == "both" else [a.kind]     # debug first: its logs tell a release run
                                                                         # which expected lines are of the debug level
    if a.cmd in ("setup", "all"):
        setup(a.firmware, a.download)
    if a.cmd in ("build", "all"):
        bundle()
        for k in kinds:
            build(k)
    if a.cmd == "list":
        import cases
        for k in kinds:
            say(f"{k}:", *cases.names(k))
    if a.cmd in ("run", "all"):
        failed = []
        for k in kinds:
            failed += run_kind(k, a.cases)
        if failed:
            say(f"emulator tests: {len(failed)} failed: {' '.join(failed)}")
            return 1
        say("emulator tests: all passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
