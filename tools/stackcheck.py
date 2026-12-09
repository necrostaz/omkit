#!/usr/bin/env python3
"""Check the stack frames of the code that runs on the firmware's own tasks (gcc -fstack-usage).

    python3 tools/stackcheck.py BUILD_DIR

The RAW phase's steps W, R and F (fxraw.c) run on the camera's job tasks, whose stacks are the firmware's and small: what
they need goes into the arena (fxr_t), not onto the stack. An inline function's arrays land in its caller's frame
whether its path runs or not, so a frame can grow by kilobytes without a visible change at the call. The camera ran
R's frame of 420 bytes and restarted at the first still with one of 1984 (a lens ring's work arrays inlined into it).

BUILD_DIR holds the .su files of a build made with EXTRA=-fstack-usage. Prints one line per checked frame and exits 1
when one is over its limit.
"""
import sys
from pathlib import Path

# fxraw.c's frames: the steps' entries, then any other function of the file
LIMITS = {"drv_fxr_raw": 512, "drv_fxr_w": 128, "drv_fxr_frame": 256}
OTHER = 768


def frames(path: Path) -> dict[str, int]:
    out = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        f = line.split("\t")
        if len(f) >= 2 and f[1].strip().isdigit():
            out[f[0].rsplit(":", 1)[-1]] = max(out.get(f[0].rsplit(":", 1)[-1], 0), int(f[1]))
    return out


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__.strip().splitlines()[2].strip())
        return 2
    su = Path(sys.argv[1]) / "fxraw.su"
    if not (Path(sys.argv[1]) / "fxraw.o").exists():
        print(f"  skip  stack: no fxraw.o in {sys.argv[1]} (the RAW phase is a debug build's)")
        return 0
    if not su.exists():
        print(f"  FAIL  {su}: not there (a build without EXTRA=-fstack-usage?)")
        return 1
    fr = frames(su)
    bad = False
    for name in sorted(fr, key=lambda n: (n not in LIMITS, n)):
        lim = LIMITS.get(name, OTHER)
        if name in LIMITS or fr[name] > lim:
            ok = fr[name] <= lim
            bad |= not ok
            print(f"  {'ok  ' if ok else 'FAIL'}  stack: {name} {fr[name]} bytes (at most {lim})")
    missing = [n for n in LIMITS if n not in fr]
    for n in missing:
        print(f"  FAIL  stack: {n} not in {su}")
    return 1 if bad or missing else 0


if __name__ == "__main__":
    sys.exit(main())
