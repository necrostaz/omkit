"""OMKit's emulator tests: the loader, core and the modules run on the camera's own firmware in om-emu, the emulator of
the firmware (https://github.com/flatpanda/om-emu), with our patches to it. Guide: docs/emulator.md.

    python3 tests/emu/emu.py setup [--firmware FILE | --download]   om-emu at the pinned commit with our patches, the
                                                       firmware, the loader for the emulator, the blank card
    python3 tests/emu/emu.py build [--kind KIND]        core and the modules for the emulator, the card bundle
    python3 tests/emu/emu.py run [--kind KIND] [CASE ...] [--tag T,..] [--changed [BASE]] [--smoke] [--failed]
                                 [--private | --no-private] [--dry] [--wait]
                                                       the cases chosen (all of the kind without a choice), one at a time
    python3 tests/emu/emu.py list [--kind KIND]
    python3 tests/emu/emu.py tool NAME [ARG ...]        a tool an extension registered (not a case)
    python3 tests/emu/emu.py all [--firmware FILE | --download]   setup, build and every case of both kinds (make test-emu)

--other-emu DIR (setup, run, tool, all): the cases on another om-emu folder, as it is - a newer om-emu with our patches,
to check it before the pin moves (docs/emulator.md, section 8). setup only unpacks the firmware there; the runs, their
summary and history go to <work>/other-emu/<folder's name>/, and each says that it was not the pinned om-emu.

KIND: debug, release or both (the default). Everything is made under build/emu/ of this tree, or under OMK_EMU_WORK.
The firmware is not part of OMKit: you get the official file yourself (docs/emulator.md, "The firmware"); --download
has om-emu's own tool fetch it from the manufacturer's update server. Environment: OMK_FIRMWARE=FILE (as --firmware),
OMK_EMU_DIR=<folder> (another om-emu folder, made by setup), OMK_EMU_WORK=<folder> (the folder of the builds, cases and
the emulator's data instead of build/emu: a fast local disk), OMK_EMU_EXT=<file>[<sep><file>...] (extensions: more
cases, os.pathsep between files, as --ext), OMK_EMU_LOCK=<file> (the lock of one emulator per machine),
OMK_EMU_WAIT=<seconds> (wait so long for a busy emulator; --wait: an hour), NODE=<node binary>, TC=<toolchain prefix> (as for make), OMK_STRICT=0 (the
emulator's strict mode off, for a comparison only: a case does not pass so).
"""
import argparse
import contextlib
import datetime
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]                                  # the public tree
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(ROOT / "tests"))
sys.modules.setdefault("emu", sys.modules[__name__])   # an extension's `import emu` is this module, not a second copy
from card import Card  # noqa: E402
import areas  # noqa: E402
import tags  # noqa: E402

WORK = Path(os.environ.get("OMK_EMU_WORK") or ROOT / "build" / "emu").expanduser().resolve()
EMU = Path(os.environ.get("OMK_EMU_DIR") or WORK / "om-emu").expanduser().resolve()
NODE = os.environ.get("NODE", "node")
PATCHES = HERE / "patches"
PLATFORM = ROOT / "release" / "platforms" / "om5m2" / "fw1100"
MODEL = "E148"
FW_NAME = "OLY_E_148_1100_0000_0000.BIN"
OTHER = False                                           # --other-emu: EMU is not the pinned commit with our patches
RUNS = WORK                                             # the cases' folders, summary.json, history.jsonl
LOADER_PATCH = HERE / "loader_emu.json"
LOADER = WORK / "loader" / "E1489999.BIN"               # the patched firmware the emulator starts (--main)
BLANK = WORK / "blank.omsd"                             # a card the firmware formatted (bin/card.mjs new)
FIRMWARE = WORK / "firmware" / FW_NAME                 # setup's copy of the official file (om-emu's folder may be made again)
SAFE = WORK / "safe.bin"                                # the image engine's safe program, from the firmware file
BUNDLE = WORK / "bundle" / "OMKIT"                      # the card's data as a release ships it (the tree's tools)
MODULES = ("hello", "creatprf", "filmlook")
EXTENSIONS = ("hellox", "drawx", "modpage")
STRICT = os.environ.get("OMK_STRICT", "1") not in ("0", "off", "")

# The image engine's safe program: 0x600 bytes of the firmware's data block (component 0x0106) at flash 0x44464400
# (the block starts at 0x42d40020), CRC-32 0x6276987c. core reads it from the NAND; the emulator models no NAND but the
# file system's area, so the tests put it into memory for core (cases.py, SAFE_DEBUG and SAFE_RELEASE)
SAFE_KIND, SAFE_AT, SAFE_LEN, SAFE_CRC = 0x0106, 0x44464400 - 0x42D40020, 0x600, 0x6276987C

# The firmware's data-cache write-back of a range (fw.ld f_dcache_wbinv), which core calls around each word it writes
# outside the guarded range: it polls a register the emulator does not model (patch omkit-dcache-wbinv answers it
# at its entry). Its one caller is the thunk drv_dcache_wbinv_fw, which keeps 4 bytes and calls with a frame of 32: the
# address its own caller goes on at is 36 above the sp there
DCACHE_WBINV = "0x60844232:36"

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


def git(*args: str) -> str | None:
    """git's answer in this tree, or None. In WSL a work tree made by Git for Windows names its repository by a Windows
    path the Linux git cannot open: git.exe (WSL's interop) is asked then"""
    for exe in ("git", "git.exe"):
        if shutil.which(exe):
            r = subprocess.run([exe, *args], cwd=ROOT, capture_output=True, text=True)
            if r.returncode == 0:
                return r.stdout
    return None


# ---- one emulator per machine ---------------------------------------------------------------------------------------

LOCK = Path(os.environ.get("OMK_EMU_LOCK") or
            ("/tmp/omkit-emu.lock" if os.name == "posix" else Path(tempfile.gettempdir()) / "omkit-emu.lock"))
WAIT = float(os.environ.get("OMK_EMU_WAIT") or 0)       # seconds to wait for a busy emulator (--wait)


class Busy(Exception):
    pass


def _try_lock(f) -> bool:
    try:
        if os.name == "posix":
            import fcntl
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        else:
            import msvcrt
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        return True
    except OSError:
        return False


def _unlock(f) -> None:
    try:
        if os.name == "posix":
            import fcntl
            fcntl.flock(f, fcntl.LOCK_UN)
        else:
            import msvcrt
            f.seek(0)
            msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)
    except OSError:
        pass


def foreign_session() -> bool:
    """An emulator session that does not take the lock (a player started by hand or by an older runner): its process"""
    if not shutil.which("pgrep"):
        return False
    return subprocess.run(["pgrep", "-f", "emu/bin/pla[y].mjs"], capture_output=True).returncode == 0


@contextlib.contextmanager
def emulator_lock(wait: float | None = None):
    """One emulator session on the machine at a time: an exclusive flock(2) on LOCK, held for the session. It is the
    lock flock(1) takes, so a shell script shares it (flock -w SECONDS "$OMK_EMU_LOCK" node ...). Busy: wait up to
    `wait` seconds (WAIT by default), then Busy. A session that does not take the lock (foreign_session) counts as busy
    too, and once one was seen the machine must stay quiet for 5 s: such a runner starts its next case in a moment"""
    wait = WAIT if wait is None else wait
    LOCK.parent.mkdir(parents=True, exist_ok=True)
    f = open(LOCK, "a+")
    t0, told, seen, held = time.monotonic(), False, False, False
    try:
        while True:
            if _try_lock(f):
                held = True
                if not foreign_session() and not (seen and (time.sleep(5) or foreign_session())):
                    break
                seen = True
                _unlock(f)
                held = False
            if time.monotonic() - t0 >= wait:
                raise Busy(f"the emulator is busy (lock {LOCK}{', a session without the lock' if seen else ''}): "
                           "wait with --wait or OMK_EMU_WAIT=SECONDS")
            if not told:
                say(f"waiting for the emulator (lock {LOCK})")
                told = True
            time.sleep(2)
        yield
    finally:
        if held:
            _unlock(f)
        f.close()


# ---- extensions -----------------------------------------------------------------------------------------------------

API = 1
# The keys of a case the runner itself reads (cases.py's are taken from its cases): an extension's steps and checks
# must use other keys
RUNNER_KEYS = {"file", "log", "kinds", "sessions", "timeout", "errors_ok", "expect", "sequence", "counts", "absent",
               "files_absent", "map_absent", "bin_absent", "debug", "release", "feature", "tags"}


class Registry:
    """What extensions add (docs/emulator.md, "Cases of your own module"). An extension is a Python file with API = 1
    and register(r); the runner imports it and calls register with this object. It adds, it does not change: a case of
    an existing name, a key the public cases use, a source prefix or a blob name taken is refused"""

    def __init__(self, cases):
        self.cases = cases
        self.public_keys = RUNNER_KEYS | {k for c in cases.CASES.values() for k in c}
        self.private: dict[str, tuple[str, ...]] = {}       # case -> its tags
        self.sources: dict[str, Path] = {}
        self.blobs: dict = {}
        self.modules: dict = {}
        self.step_fns: dict = {}
        self.check_fns: dict = {}
        self.area_table: dict[str, list[str]] = {}
        self.tools: dict = {}
        self.where = ""

    def _refuse(self, what: str) -> None:
        raise SystemExit(f"extension {self.where}: {what}")

    def case(self, name: str, spec: dict, tags: tuple[str, ...] = (), feature: str | None = None) -> None:
        if name in self.cases.CASES:
            self._refuse(f"case {name}: a case of that name exists (an extension adds cases, it does not change them)")
        spec = dict(spec)
        if feature:
            spec["feature"] = feature
        self.cases.CASES[name] = spec
        self.private[name] = tuple(tags)

    def source(self, prefix: str, root) -> None:
        """card_files and ini_file: "<prefix>:<path>" is the file <root>/<path>"""
        if prefix == "bundle" or prefix in self.sources:
            self._refuse(f"source {prefix}: taken")
        self.sources[prefix] = Path(root)

    def blob(self, name: str, fn) -> None:
        """pre_bytes: (address, name) - fn(ctx) gives the bytes"""
        if name == "safe" or name in self.blobs:
            self._refuse(f"blob {name}: taken")
        self.blobs[name] = fn

    def module(self, name: str, fn) -> None:
        """modules: {name: "good" | "crc"} - fn(ctx) gives the path of the .OMM of the run's kind (ctx.kind)"""
        self.modules[name] = fn

    def steps(self, key: str, fn) -> None:
        """fn(ctx, case, folder) -> the steps of a case with this key, after the public ones and before the end's"""
        if key in self.public_keys or key in self.step_fns:
            self._refuse(f"key {key}: the public cases or another extension use it")
        self.step_fns[key] = fn

    def check(self, key: str, fn) -> None:
        """fn(ctx, case, res, reads, log, card, folder): after the public checks; adds to res and may clear res["ok"]"""
        if key in self.public_keys or key in self.check_fns:
            self._refuse(f"key {key}: the public cases or another extension use it")
        self.check_fns[key] = fn

    def areas(self, table: dict) -> None:
        """{topic: [patterns of the tree's paths]} for run --changed (tests/areas.py)"""
        for t, pats in table.items():
            self.area_table.setdefault(t, []).extend(pats)

    def tool(self, name: str, fn) -> None:
        """emu.py tool NAME [ARG ...]: fn(ctx, args) -> exit code; not a case, not part of a run"""
        if name in self.tools:
            self._refuse(f"tool {name}: taken")
        self.tools[name] = fn

    # -- the runner's side --
    def resolve(self, ctx, case: dict) -> dict:
        """The case with what only an extension knows turned into bytes on the card (card_bytes): its source prefixes
        in card_files and ini_file, its modules"""
        case = dict(case)
        data = dict(case.get("card_bytes", {}))

        def src(path: str):
            prefix, sep, rest = path.partition(":")
            return (self.sources[prefix] / rest).read_bytes() if sep and prefix in self.sources else None
        files = {}
        for where, path in case.get("card_files", {}).items():
            b = src(path)
            if b is None:
                files[where] = path
            else:
                data[where] = b
        if case.get("ini_file") and src(case["ini_file"]) is not None:
            case["ini"] = src(case.pop("ini_file"))
        mods = {}
        for name, what in case.get("modules", {}).items():
            if name in self.modules:
                b = bytearray(Path(self.modules[name](ctx)).read_bytes())
                if what == "crc":
                    b[100] ^= 1
                data[f"OMKIT/MODULES/{name}.OMM"] = bytes(b)
            else:
                mods[name] = what
        case.update(card_files=files, card_bytes=data, modules=mods)
        return case

    def add_steps(self, ctx, case: dict, steps: list) -> None:
        insert_before_end(case, steps, [s for key, fn in self.step_fns.items() if case.get(key)
                                        for s in fn(ctx, case, case["_dir"])])

    def checks(self, ctx, case, res, reads, log, card, d) -> None:
        for key, fn in self.check_fns.items():
            if case.get(key):
                fn(ctx, case, res, reads, log, card, d)


def insert_before_end(case: dict, steps: list, extra: list) -> None:
    """More steps before a scenario's end (cases.scenario: the cells read again, the wait for the log, the reads of the
    loader's words): where an extension's steps and a tool's go"""
    if not extra:
        return
    end = [i for i, s in enumerate(steps) if s == {"token": "WAIT:6000"}]
    if not end:
        raise SystemExit("cases.scenario: the end's wait not found, more steps have no place")
    at = end[-1] - len(case.get("cells", []))
    steps[at:at] = extra


def load_extensions(cases, files: list[str]) -> Registry:
    r = Registry(cases)
    for i, f in enumerate(files):
        p = Path(f).expanduser()
        if not p.is_file():
            raise SystemExit(f"extension {f}: no such file")
        spec = importlib.util.spec_from_file_location(f"omkit_emu_ext{i}", p)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        if getattr(mod, "API", None) != API:
            raise SystemExit(f"extension {f}: API {getattr(mod, 'API', None)}, this runner has API {API}")
        r.where = str(p)
        mod.register(r)
    r.where = ""
    return r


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
    if OTHER:                           # another om-emu, as it is: not made again, only given the firmware
        if not (EMU / "emu" / "bin" / "play.mjs").is_file():
            raise SystemExit(f"--other-emu {EMU}: not an om-emu folder (no emu/bin/play.mjs)")
        say(f"om-emu: {EMU} as it is, {emu_commit()} (--other-emu: not the pinned {commit[:12]} with our patches)")
    elif not (mark.is_file() and mark.read_text(encoding="ascii").strip() == stamp()):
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
    say(f"loader: {LOADER}")
    if not BLANK.is_file():
        say("card: a blank card, formatted by the firmware")
        tmp = WORK / "blank.tmp.omsd"
        tmp.unlink(missing_ok=True)
        with emulator_lock():           # the firmware runs in the emulator to format it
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

    def __init__(self, kind: str, ext: Registry | None = None):
        self.kind = kind
        self.out = out_dir(kind)
        self.core = self.out / "CORE.BIN"
        self.modules = self.out / "modules"
        self.bundle = BUNDLE
        self.root = ROOT
        self.work = WORK
        self.cases = RUNS / "cases" / kind
        self.ext = ext

    def blob(self, name: str) -> bytes:
        if name == "safe":
            return SAFE.read_bytes()
        if self.ext and name in self.ext.blobs:
            return self.ext.blobs[name](self)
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


def wbinv_report(log: str, words: list[int] | None, later: list[int] = []) -> dict:
    """The calls of the firmware's data-cache write-back, which the emulator only answers: {"calls", "lines", "from"}, and
    "wrong" against the firmware words the case's code is to change. Around each word one line of 16 bytes, before and
    after: a line with none of the words, another length, a caller outside core's code or a word without its two calls.
    later: words the case changes once more by themselves"""
    m = re.search(r"^\S+ dcache_wbinv (\[.*\])$", log, re.M)
    calls = json.loads(m.group(1)) if m else None
    if calls is None:
        return {"calls": None, "wrong": ["no record of the calls from the session"]}
    seen: dict[int, int] = {}
    wrong = []
    for c in calls:
        a, back = int(c["addr"], 16), int(c["from"], 16)
        seen[a] = seen.get(a, 0) + c["n"]
        if c["len"] != 16 or a & 15 or not CORE_IMAGE[0] <= back < CORE_IMAGE[1] or GUARD[0] <= a < GUARD[1]:
            wrong.append(f"{c['addr']} length {c['len']} from {c['from']} x {c['n']}")
    out = {"calls": sum(seen.values()), "lines": len(seen), "from": sorted({c["from"] for c in calls})}
    for w in later:
        seen[w & ~15] = seen.get(w & ~15, 0) - 2
    if words is not None:
        need: dict[int, int] = {}
        for w in words:
            need[w & ~15] = need.get(w & ~15, 0) + 2
        wrong += [f"{a:#010x}: none of the words to change" for a in seen if a not in need]
        wrong += [f"{a:#010x}: {seen.get(a, 0)} calls, not {n} or whole times that" for a, n in need.items() if not seen.get(a) or seen[a] % n]
        times = {seen[a] // n for a, n in need.items() if seen.get(a)}
        if len(times) > 1:      # the claim is written whole each time: one line more often than the others is a word too many
            wrong.append(f"the lines were not all written equally often: {sorted(times)} times")
    return dict(out, wrong=wrong)


def earlier(cases, case: dict) -> list[str]:
    """The cases whose sessions run first on a case's card (its "sessions", and theirs before them), in order: a case of
    several power-ons on one card runs them all itself, it takes no other case's card"""
    out = []
    for n in case.get("sessions", ()):
        for m in earlier(cases, cases.CASES[n]) + [n]:
            if m not in out:
                out.append(m)
    return out


def drive(ctx: Ctx, cases, case: dict, d: Path, steps: list | tuple = ()):
    """One power-on: the case's files put on the card d/card.omsd, its scenario (with `steps` before its end) run by
    drive.mjs under the lock. Returns the driver's exit code or "timeout" """
    if ctx.ext:
        case = ctx.ext.resolve(ctx, case)
    case = dict(case, _dir=d)
    card_path = d / "card.omsd"
    card = Card(card_path)
    cases.fill_card(ctx, case, card)
    card.save()
    scen = cases.scenario(ctx, case)
    if ctx.ext:
        ctx.ext.add_steps(ctx, case, scen["steps"])
    insert_before_end(case, scen["steps"], list(steps))
    scen["main"] = os.path.relpath(LOADER, d)
    (d / "scen.json").write_text(json.dumps(scen, indent=1), encoding="utf-8")
    env = {"OM_EMU_MODEL": MODEL, "OM_EMU_CARD": str(card_path),
           "OM_EMU_EXTRA_TASKS": (ctx.out / "tasks.txt").read_text(encoding="ascii").strip(),
           "OM_EMU_TRIP": os.environ.get("OM_EMU_TRIP", TRIPS), "OM_STRICT": "1" if STRICT else "",
           "OM_EMU_DCACHE_WBINV": DCACHE_WBINV}
    with emulator_lock(), open(d / "run.log", "wb") as f:
        try:
            return subprocess.run([NODE, str(HERE / "drive.mjs"), str(EMU), str(d / "scen.json")], cwd=EMU,
                                  env={**os.environ, **env}, stdout=f, stderr=subprocess.STDOUT,
                                  timeout=case.get("timeout", 150)).returncode
        except subprocess.TimeoutExpired:
            return "timeout"


def session(ctx: Ctx, name: str, case: dict, steps: list | tuple = (), folder: Path | None = None):
    """A case's sessions as the cases make them - the card (cases.fill_card), the scenario (cases.scenario) with `steps`
    before its end; first the sessions of the cases it names in "sessions" on the same card, each in a folder of its own
    (session<N>-<case>) - under the lock, without the case's report. For a case's run and for an extension's tools
    (emu.py tool). Returns (the driver's exit code, "timeout" or the earlier session that failed, the session's folder:
    card.omsd, scen.json, run.log)"""
    import cases
    d = folder or ctx.cases / name
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    shutil.copyfile(BLANK, d / "card.omsd")
    for k, n in enumerate(earlier(cases, case)):
        sub = d / f"session{k + 1}-{n}"
        sub.mkdir()
        shutil.copyfile(d / "card.omsd", sub / "card.omsd")
        rc = drive(ctx, cases, cases.CASES[n], sub)
        if rc != 0:
            return f"the earlier session {n}: {rc}", d
        shutil.copyfile(sub / "card.omsd", d / "card.omsd")
    return drive(ctx, cases, case, d, steps), d


def run(cases, ctx: Ctx, name: str) -> dict:
    rc, _ = session(ctx, name, cases.CASES[name])
    return report(cases, ctx, name, rc)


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
    if isinstance(rc, str) and rc.startswith("the earlier session"):
        res["errors"].append(rc)
    if ctx.kind == "release":           # the lines of the debug level are not a release build's: the static list
        debug_only = cases.debug_line   # cases.DEBUG_LINES (a release run does not read the debug run's log)
        case = dict(case)
        for key in ("expect", "sequence"):
            if case.get(key):
                case[key] = [e for e in case[key] if not debug_only(e)]
        if case.get("counts"):
            case["counts"] = {e: n for e, n in case["counts"].items() if not debug_only(e)}
    ok_log = bool(text and HEAD.encode() in text and b" ready, api " in text)
    res["missing"] = [e.decode() for e in case.get("expect", []) if not text or e not in text]
    if ctx.kind == "release" and res["missing"] and text:
        res["hint"] = "a line a release build does not write (the debug level): add it to cases.DEBUG_LINES"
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
    calls = wbinv_report(log, case["cache_words"]() if case.get("cache_words") else None,
                         case["cache_later"]() if case.get("cache_later") else [])
    if case.get("cache_words") or calls["calls"]:
        res["wbinv"] = calls
        res["ok"] = res["ok"] and not calls["wrong"]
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
    if ctx.ext:
        ctx.ext.checks(ctx, case, res, reads, log, card, d)
    return res


def check_setup(kind: str) -> None:
    if not out_dir(kind).joinpath("CORE.BIN").is_file():
        raise SystemExit(f"no {kind} build: run `{Path(sys.argv[0]).name} build` first")
    # om-emu must be the pinned commit with these patches and have the firmware unpacked: its player would otherwise
    # download the firmware from the manufacturer by itself
    # (--other-emu: any commit, but set up all the same)
    mark = EMU / ".omkit-stamp"
    blocks = list((EMU / "unpacked" / MODEL).glob("*.0100.bin")) + list((EMU / "unpacked" / MODEL).glob("*.0101.bin"))
    pinned_ok = mark.is_file() and mark.read_text(encoding="ascii").strip() == stamp()
    if not (LOADER.is_file() and BLANK.is_file() and SAFE.is_file() and len(blocks) == 2 and (pinned_ok or OTHER)):
        again = " --other-emu " + str(EMU) if OTHER else ""
        raise SystemExit(f"om-emu is not set up (or its patches changed): run `{Path(sys.argv[0]).name} setup{again}` first")


def emu_commit() -> str:
    """The om-emu folder's commit: its hash, date and subject (git), for a run on another om-emu"""
    r = subprocess.run(["git", "-C", str(EMU), "log", "-1", "--format=%h %cs %s"], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else "no git commit"


def emulator() -> dict:
    """What the runs ran on: the pinned om-emu or (--other-emu) another one"""
    if not OTHER:
        return {"pinned": True, "upstream": pinned()[0][:12], "dir": str(EMU)}
    return {"pinned": False, "dir": str(EMU), "commit": emu_commit()}


def use_other_emu(folder: str) -> None:
    """--other-emu: EMU is that folder, taken as it is; the runs go to a folder of their own, so that the pinned om-emu's
    results, the last summary and the times stay as they were"""
    global EMU, OTHER, RUNS, SUMMARY, HISTORY
    EMU = Path(folder).expanduser().resolve()
    OTHER = True
    RUNS = WORK / "other-emu" / EMU.name
    SUMMARY, HISTORY = RUNS / "summary.json", RUNS / "history.jsonl"


# ---- choosing the cases ---------------------------------------------------------------------------------------------

SUMMARY = WORK / "summary.json"         # the last run: each case's kind, result and seconds
HISTORY = WORK / "history.jsonl"        # every run, a line each: the times the estimates and "slow" come from


def last_seconds() -> dict[tuple[str, str], float]:
    """(case, kind) -> the seconds of its last run"""
    out = {}
    if HISTORY.is_file():
        for line in HISTORY.read_text(encoding="utf-8").splitlines():
            try:
                for r in json.loads(line)["results"]:
                    out[(r["case"], r["kind"])] = r["seconds"]
            except (ValueError, KeyError):
                pass
    return out


def case_tags(cases, ext: Registry, name: str, kind: str, times: dict) -> tuple[str, set[str]]:
    case = cases.CASES[name]
    feat = tags.feature(name, case)
    if not feat:
        raise SystemExit(f"{name}: no feature (give the case a \"feature\" or a rule in tests/emu/tags.py)")
    t = {feat} | tags.tags(name) | set(case.get("tags", ()))
    if case.get("sessions"):
        t.add("sessions")
    if name in ext.private:
        t |= {"private"} | set(ext.private[name])
    if times.get((name, kind), 0) > tags.SLOW_S:
        t.add("slow")
    return feat, t


def choose(a, cases, ext: Registry, kind: str, times: dict) -> list[str]:
    """The cases of a kind the options choose, in the cases' order"""
    every = cases.names(kind)
    for n in a.cases:
        if n not in cases.CASES:
            raise SystemExit(f"{n}: no such case")
    meta = {n: case_tags(cases, ext, n, kind, times) for n in every}
    want = set(a.cases)
    chosen = bool(a.cases or a.tag or a.changed or a.smoke or a.failed)
    if a.tag:
        ts = {t for x in a.tag for t in x.split(",") if t}
        want |= {n for n in every if meta[n][1] & ts}
    if a.smoke:
        want |= {n for n in every if "smoke" in meta[n][1]}
    if a.changed:
        topics, all_cases = areas.topics(areas.changed_paths(a.changed, ROOT), ext.area_table)
        if all_cases:
            want |= set(every)
        elif topics:
            want |= {n for n in every if meta[n][1] & topics or "smoke" in meta[n][1]}
    if a.failed:
        try:
            last = json.loads(SUMMARY.read_text(encoding="utf-8"))["results"]
        except (OSError, ValueError, KeyError):
            last = []
        want |= {r["case"] for r in last if not r["ok"] and r["kind"] == kind}
    names = every if not chosen else [n for n in every if n in want]
    if a.private is False:
        names = [n for n in names if n not in ext.private]
    elif a.private is True and not chosen:
        names = [n for n in names if n in ext.private]
    return names


def run_kind(kind: str, names: list[str], ext: Registry, results: list) -> list[str]:
    need_tools()
    import cases
    check_setup(kind)
    ctx = Ctx(kind, ext)
    failed = []
    for name in names:
        t = time.time()
        r = run(cases, ctx, name)
        took = time.time() - t
        (ctx.cases / name / "result.json").write_text(json.dumps(r, indent=1, ensure_ascii=False), encoding="utf-8")
        why = {k: v for k, v in r.items() if k not in ("case", "kind", "ok", "done") and v and k != "rc"}
        say(f"{'ok  ' if r['ok'] else 'FAIL'} {kind:7} {name:20} {took:5.1f} s" +
            ("" if r["ok"] else f"  rc={r['rc']} {json.dumps(why)[:600]}"))
        results.append({"case": name, "kind": kind, "ok": r["ok"], "seconds": round(took, 1)})
        if not r["ok"]:
            failed.append(f"{kind}:{name}")
    return failed


def write_summary(results: list, started: str) -> None:
    doc = {"started": started, "commit": (git("rev-parse", "--short", "HEAD") or "").strip(), "tree": str(ROOT),
           "emulator": emulator(), "results": results}
    SUMMARY.parent.mkdir(parents=True, exist_ok=True)
    SUMMARY.write_text(json.dumps(doc, indent=1), encoding="utf-8")
    with open(HISTORY, "a", encoding="utf-8") as f:
        f.write(json.dumps(doc) + "\n")


def main() -> int:
    ap = argparse.ArgumentParser(description="OMKit's emulator tests (docs/emulator.md)")
    ap.add_argument("cmd", choices=("setup", "build", "run", "list", "all", "tool"))
    ap.add_argument("cases", nargs="*", help="run: the cases; tool: its name and arguments")
    ap.add_argument("--kind", choices=("debug", "release", "both"), default="both")
    ap.add_argument("--firmware", metavar="FILE", help=f"the official {FW_NAME} (setup, all)")
    ap.add_argument("--download", action="store_true", help="no file: om-emu fetches it from the manufacturer (setup, all)")
    ap.add_argument("--ext", action="append", default=[], metavar="FILE", help="an extension: more cases (and OMK_EMU_EXT)")
    ap.add_argument("--tag", action="append", default=[], metavar="T,..", help="the cases of these topics (tests/emu/tags.py)")
    ap.add_argument("--changed", nargs="?", const="develop", metavar="BASE",
                    help="the cases of the topics the changes since BASE touch (tests/areas.py), and the smoke set")
    ap.add_argument("--smoke", action="store_true", help="the smoke set (tests/emu/tags.py SMOKE)")
    ap.add_argument("--failed", action="store_true", help="the cases that failed in the last run")
    ap.add_argument("--private", dest="private", action="store_true", default=None,
                    help="with no other choice: only the extensions' cases")
    ap.add_argument("--no-private", dest="private", action="store_false", help="without the extensions' cases")
    ap.add_argument("--dry", action="store_true", help="the plan only: the cases, their topics, the time estimated")
    ap.add_argument("--other-emu", metavar="DIR",
                    help="another om-emu folder, as it is (not the pinned one): to check a newer om-emu; marked so")
    ap.add_argument("--wait", action="store_true",
                    help="a busy emulator: wait for it (OMK_EMU_WAIT seconds, an hour by default) instead of stopping")
    a = ap.parse_intermixed_args()
    global WAIT
    if a.wait and not WAIT:
        WAIT = 3600.0
    kinds = ["debug", "release"] if a.kind == "both" else [a.kind]
    if a.other_emu:
        use_other_emu(a.other_emu)
    files = [f for f in os.environ.get("OMK_EMU_EXT", "").split(os.pathsep) if f] + a.ext
    import cases
    ext = load_extensions(cases, files)
    if a.cmd == "tool":
        if not a.cases or a.cases[0] not in ext.tools:
            raise SystemExit(f"tool: one of {', '.join(sorted(ext.tools)) or 'none (no extension registered a tool)'}")
        kind = kinds[0]
        need_tools()
        check_setup(kind)
        try:
            return ext.tools[a.cases[0]](Ctx(kind, ext), a.cases[1:]) or 0
        except Busy as e:
            say(e)
            return 3
    if a.cmd in ("setup", "all"):
        setup(a.firmware, a.download)
    if a.cmd in ("build", "all"):
        bundle()
        for k in kinds:
            build(k)
    if a.cmd == "list":
        for k in kinds:
            say(f"{k}:", *cases.names(k))
    if a.cmd in ("run", "all"):
        times = last_seconds()
        plan = {k: choose(a, cases, ext, k, times) for k in kinds}
        other = f" on another om-emu, NOT the pinned one: {EMU} ({emu_commit()})" if OTHER else ""
        if other:
            say(f"om-emu:{other}; the runs in {RUNS}")
        if a.dry or a.changed:
            for k in kinds:
                est = sum(times.get((n, k), 20.0) for n in plan[k])
                say(f"{k}: {len(plan[k])} cases, about {est / 60:.1f} min")
                for n in plan[k]:
                    feat, t = case_tags(cases, ext, n, k, times)
                    say(f"  {n:22} {feat:9} {','.join(sorted(t - {feat}))}")
            if a.dry:
                return 0
        failed, results = [], []
        started = datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds")
        try:
            for k in kinds:
                failed += run_kind(k, plan[k], ext, results)
        except Busy as e:
            say(e)
            return 3
        finally:
            if results:
                write_summary(results, started)
        if failed:
            say(f"emulator tests: {len(failed)} failed{other}: {' '.join(failed)}")
            return 1
        say(f"emulator tests: all passed ({len(results)}){other}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
