#!/usr/bin/env python3
"""Check the stack the RAW phase's steps take on the firmware's own tasks (gcc -fstack-usage).

    python3 tools/stackcheck.py BUILD_DIR

The RAW phase's steps W, R, F and H3 (fxraw.c) run on the camera's job tasks, whose stacks are the firmware's: what they
need goes into the arena (fxr_t), not onto the stack. An inline function's arrays land in its caller's frame whether
its path runs or not, so a frame can grow by kilobytes without a visible change at the call. Two checks, in both build
kinds:

  frames   each step's own frame (LIMITS) and any other function of fxraw.c (OTHER);
  chains   the deepest call chain from each step (CHAINS): the frames summed along the call graph of the build's objects
           (their relocations; a call through a pointer by INDIRECT). The firmware's functions the thunks call are not
           counted (their frames are not known); recursion is reported.

The limits are budgets, not measured ceilings: the task of R and F (the image task) has a stack of 14080 bytes, and how
deep the firmware is when it calls a step is not measured. BUILD_DIR holds the objects and the .su files of a build made
with EXTRA=-fstack-usage. Prints one line per checked frame and chain and exits 1 when one is over its limit.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from buildcheck import elf_read  # noqa: E402

OBJECT = "fxraw"
# The steps' own frames, then any other function of the file
LIMITS = {"drv_fxr_raw": 512, "drv_fxr_w": 128, "drv_fxr_frame": 256}
OTHER = 768
# The chains from the steps (their whole stacks with the core's functions they call: the DSP service, the log)
CHAINS = {"drv_fxr_raw": 2048, "drv_fxr_frame": 2048, "drv_fxr_w": 1024, "drv_fxr_plain_after": 1024,
          "drv_fxr_h3": 1024}
# Calls through a pointer: the executor calls the stages by fx_ops
INDIRECT = {(OBJECT, "fx_run"): [(OBJECT, "op_stage")]}


def base(name: str) -> str:
    """A name without the compiler's clone numbers (fx_run.constprop.0 -> fx_run.constprop, as the .su names it)"""
    parts = name.split(".")
    while len(parts) > 1 and parts[-1].isdigit():
        parts.pop()
    return ".".join(p for p in parts if not p.isdigit())


def su_frames(d: Path) -> dict[tuple[str, str], int]:
    out: dict[tuple[str, str], int] = {}
    for su in d.glob("*.su"):
        for line in su.read_text(encoding="utf-8", errors="replace").splitlines():
            f = line.split("\t")
            if len(f) >= 2 and f[1].strip().isdigit():
                key = (su.stem, base(f[0].rsplit(":", 1)[-1]))
                out[key] = max(out.get(key, 0), int(f[1]))
    return out


def call_graph(d: Path) -> dict[tuple[str, str], set[tuple[str, str]]]:
    """Who calls (or takes the address of) whom, by (object, function): from each object's relocations"""
    objs = {o.stem: elf_read(o) for o in d.glob("*.o")}
    glob: dict[str, tuple[str, str]] = {}
    for stem, e in objs.items():
        for s in e.symbols:
            if s.bind == 1 and s.shndx and s.kind in (0, 2):
                glob.setdefault(s.name, (stem, base(s.name)))
    graph: dict[tuple[str, str], set[tuple[str, str]]] = {}
    for stem, e in objs.items():
        funcs = sorted((s for s in e.symbols if s.kind == 2 and s.size), key=lambda s: (s.shndx, s.value))

        def owner(shndx: int, at: int):
            for s in funcs:
                if s.shndx == shndx and s.value <= at < s.value + s.size:
                    return s
            return None

        for f in funcs:
            graph.setdefault((stem, base(f.name)), set())
        for sec, rel in e.relocs.items():
            for off, _typ, si, add in rel:
                f = owner(sec, off)
                if f is None or si >= len(e.symbols):
                    continue
                t = e.symbols[si]
                if not t.shndx:
                    if not t.name:
                        continue
                    callee = glob.get(t.name, ("?", t.name))        # another object's (or the firmware's: no frame)
                elif t.kind == 2:
                    callee = (stem, base(t.name))
                elif t.kind in (0, 3):
                    g = owner(t.shndx, add + (t.value if t.kind == 0 else 0))
                    if g is None:
                        continue
                    callee = (stem, base(g.name))
                else:
                    continue
                if callee != (stem, base(f.name)):
                    graph[(stem, base(f.name))].add(callee)
    for k, v in INDIRECT.items():
        for g in list(graph):
            if g[0] == k[0] and g[1].split(".")[0] == k[1]:
                graph[g].update(v)
    return graph


def deepest(graph, frames, root):
    """The deepest chain from root: (bytes, [functions]), and the recursions met"""
    memo: dict = {}
    loops: set = set()

    def walk(fn, path):
        if fn in path:
            loops.add(fn)
            return 0, []
        if fn in memo:
            return memo[fn]
        best = (0, [])
        for c in graph.get(fn, ()):
            b = walk(c, path | {fn})
            if b[0] > best[0]:
                best = b
        r = (frames.get(fn, 0) + best[0], [fn] + best[1])
        memo[fn] = r
        return r

    return walk(root, frozenset()), loops


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__.strip().splitlines()[2].strip())
        return 2
    d = Path(sys.argv[1])
    su = d / f"{OBJECT}.su"
    if not (d / f"{OBJECT}.o").exists():
        print(f"  FAIL  stack: no {OBJECT}.o in {d} (the RAW phase is in both build kinds)")
        return 1
    if not su.exists():
        print(f"  FAIL  {su}: not there (a build without EXTRA=-fstack-usage?)")
        return 1
    frames = su_frames(d)
    fr = {n: b for (o, n), b in frames.items() if o == OBJECT}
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
    graph = call_graph(d)
    for root, lim in CHAINS.items():
        if (OBJECT, root) not in graph:
            print(f"  FAIL  stack: the chain from {root}: not in {OBJECT}.o")
            bad = True
            continue
        (total, chain), loops = deepest(graph, frames, (OBJECT, root))
        ok = total <= lim
        bad |= not ok
        path = " > ".join(f"{n} {frames.get((o, n), 0)}" for o, n in chain)
        print(f"  {'ok  ' if ok else 'FAIL'}  stack: the chain from {root} {total} bytes (at most {lim}): {path}"
              + (f"; recursion: {', '.join(n for _, n in sorted(loops))}" if loops else ""))
    return 1 if bad or missing else 0


if __name__ == "__main__":
    sys.exit(main())
