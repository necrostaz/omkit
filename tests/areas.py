"""Which topics a change touches: the paths of the tree (as git names them) by topic, for choosing the tests of a change
(tests/emu/emu.py run --changed BASE; make test CHANGED=BASE). A pattern is a shell pattern over the whole path; '*' also
crosses '/'.

A path of a topic's area touches that topic. A path of WIDE and of no topic (core, the platform, the SDK, the build)
touches the topics in WIDE_TOPICS. A path of ALL (the runner, the driver, the emulator's patches) touches every case.
Other paths (documentation, the host tests) touch none of the emulator's cases; for the host tests a path of HOST_ALL
(the host tests themselves, this file) touches every group.

    python3 tests/areas.py --changed BASE [--host]    the topics the changes since BASE touch, by commas: "all" for
                                                     every case (every host group with --host), "none" for none
"""
import shutil
import subprocess
import sys
from fnmatch import fnmatchcase
from pathlib import Path

AREAS = {
    "loader": ["src/stub/*", "tests/emu/loader_emu.json", "release/user/omkit_firmware.py"],
    "debugsvc": ["src/core/debug.c", "src/core/dring.c", "src/core/taskdump.c", "src/core/memprobe.c",
                 "src/core/handsfree.c", "src/core/include/omk_debug*.h", "tools/omkdebug.py"],
    "power": ["src/core/power.c", "src/core/store.c"],
    "ini": ["src/core/cfg.c", "src/core/ini.c", "src/core/modsw.c", "tools/cardini.py"],
    "modules": ["src/core/module.c", "src/core/api.c", "src/modules/hello/*", "src/modules/Makefile",
                "src/modules/module.ld", "src/sdk/*", "tools/mkmod.py"],
    "ext": ["src/ext/*", "src/platform/*/ext/*", "src/core/hook.c", "src/core/svc.c", "src/sdk/include/omk_draw.h"],
    "creatprf": ["src/modules/creatprf/*", "resources/modules/creatprf/*", "src/core/prof.c", "tools/mkicons_creatprf.py"],
    "filmlook": ["src/modules/filmlook/*", "resources/modules/filmlook/*", "resources/presets/*", "src/core/look.c",
                 "src/core/isp.c", "tools/presetset.py", "tools/mkicons_film.py"],
    "grain": ["src/core/grain.c", "tools/grainset.py", "resources/modules/filmlook/grain/*"],
    "fx": ["src/core/fx*.c", "src/core/lens.c", "src/core/dsp.c", "src/core/include/omk_fx*.h", "resources/dsp/*",
           "resources/lens/*", "tools/fx/*", "tools/dspset.py"],
    "dsp": ["src/core/dsp.c", "src/core/include/omk_dsp*.h", "tools/dspset.py"],
}

# A topic that a change of another one may break: the grain and the effects are drawn and chosen in the looks' column
ALSO = {"grain": {"filmlook"}, "fx": {"filmlook"}}

WIDE = ["src/core/*", "src/platform/*", "src/sdk/*", "Makefile", "release/platforms/*", "tools/pack.py",
        "tools/buildcheck.py", "tools/stackcheck.py"]
WIDE_TOPICS = {"core", "loader", "modules", "power"}

ALL = ["tests/emu/*"]
HOST_ALL = ["tests/host/*", "tests/areas.py", "Makefile"]


def topics(paths, extra: dict | None = None) -> tuple[set[str], bool]:
    """The topics the paths touch and whether a path touches every case. extra: more areas (an extension's)"""
    areas = {**AREAS}
    for topic, pats in (extra or {}).items():
        areas[topic] = areas.get(topic, []) + list(pats)
    found, every = set(), False
    for p in paths:
        p = p.strip().replace("\\", "/")
        if not p:
            continue
        if any(fnmatchcase(p, pat) for pat in ALL):
            every = True
            continue
        hit = {t for t, pats in areas.items() if any(fnmatchcase(p, pat) for pat in pats)}
        if not hit and any(fnmatchcase(p, pat) for pat in WIDE):
            hit = set(WIDE_TOPICS)
        found |= hit
    for t in list(found):
        found |= ALSO.get(t, set())
    return found, every


def git(root, *args: str) -> str | None:
    """git's answer in the tree, or None. In WSL a work tree made by Git for Windows names its repository by a Windows
    path the Linux git cannot open: git.exe (WSL's interop) is asked then"""
    for exe in ("git", "git.exe"):
        if shutil.which(exe):
            r = subprocess.run([exe, *args], cwd=root, capture_output=True, text=True)
            if r.returncode == 0:
                return r.stdout
    return None


def changed_paths(base: str, root=None) -> list[str]:
    """The tree's paths changed since the fork from BASE: the commits (BASE...HEAD), the work tree and new files"""
    root = root or Path(__file__).resolve().parents[1]
    out = []
    for args in (("diff", "--name-only", f"{base}...HEAD"), ("diff", "--name-only", "HEAD"),
                 ("ls-files", "--others", "--exclude-standard")):
        text = git(root, *args)
        if text is None:
            raise SystemExit(f"git {' '.join(args)}: no answer (is {base} a branch or commit of this repository?)")
        out += text.splitlines()
    return sorted(set(p for p in out if p.strip()))


def main(argv: list[str]) -> int:
    if len(argv) < 2 or argv[0] != "--changed" or set(argv[2:]) - {"--host"}:
        raise SystemExit("usage: python3 tests/areas.py --changed BASE [--host]")
    paths = changed_paths(argv[1])
    found, every = topics(paths)
    if "--host" in argv[2:]:
        every = any(fnmatchcase(p, pat) for p in paths for pat in HOST_ALL)
    print("all" if every else ",".join(sorted(found)) or "none")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
