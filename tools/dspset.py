"""The bundled programs and lens tables of the raw phase (OMKit/resources/dsp and OMKit/resources/lens): check them
against their manifests and copy them to a card.

    python3 OMKit/tools/dspset.py check [dsp|lens [DIR]]
    python3 OMKit/tools/dspset.py copy dsp|lens DEST [DIR]
    python3 OMKit/tools/dspset.py manifest dsp|lens [DIR]

Two sets: `dsp` - the image engine's programs (.DSP, docs/formats/dsp.md, sections 2 and 6; the card's OMKIT/DSP)
and `lens` - the lens tables (.LNS, docs/formats/dsp.md, section 7; the card's OMKIT/LENS). DIR is the set folder
(default: the one in the source tree) with manifest.json and the files it lists. `check` (both sets without arguments) verifies every
listed file: its size and SHA-256, and the file itself - the checks core makes when it loads it (a program: its head,
sizes, CRC, zero row tails, the local memory areas, and the name in the head equal to the file's; a table: its head,
records and CRC), plus the manifest's fields. A file of the set's type in DIR that the manifest does not list is an
error too, so the folder and the manifest cannot drift apart. `copy` checks first, then writes the listed files to DEST;
other files in DEST are kept. `manifest` writes DIR/manifest.json from the files in DIR (after the files change), then
checks it.

Standard library only: a release must not depend on the tools that made the files.
"""
from __future__ import annotations

import hashlib
import json
import shutil
import struct
import sys
import zlib
from pathlib import Path

RESOURCES = Path(__file__).resolve().parent.parent / "resources"

# Programs (src/core/include/omk_dsp.h, src/core/dsp.c dsp_image_parse)
DSP_MAGIC, DSP_FORMAT, DSP_HEAD, DSP_ROW, DSP_WORD, DSP_WORDS_MAX = b"OMKD", 1, 64, 64, 40, 8192
DSP_WIN_WRITE, DSP_WIN_READ, DSP_RESULT_MAX = 0x1700, 0x2000, 256
DSP_HEAD_FMT = "<4sHHIHHHHHHHHIII16sHHI"
# Lens tables (src/core/include/omk_lens.h, src/core/lens.c lens_table_parse)
LNS_MAGIC, LNS_VERSION, LNS_HEAD, LNS_REC_HEAD, LNS_RECS, LNS_MODE_MAX = b"OLNS", 1, 32, 24, 32, 3
LNS_FILE_MAX = 0x4000

SETS = {
    "dsp": {"dir": RESOURCES / "dsp", "ext": "DSP", "card": "OMKIT/DSP", "format": "OMKit raw phase programs"},
    "lens": {"dir": RESOURCES / "lens", "ext": "LNS", "card": "OMKIT/LENS", "format": "OMKit lens tables"},
}


def _area_ok(at: int, n: int, limit: int) -> bool:
    return not (at | n) & 3 and at <= limit and n <= limit - at


def _name(raw: bytes) -> str:
    name = raw.split(b"\0")[0]
    if not name or raw[len(name):].strip(b"\0") or not all(32 <= c < 127 for c in name):
        raise ValueError("name")
    return name.decode("ascii")


def parse_dsp(data: bytes) -> dict:
    """Head of a program image of format 1; ValueError with the reason if core would refuse it."""
    if len(data) < DSP_HEAD:
        raise ValueError("shorter than the head")
    (magic, fmt, head, words, row, word, param_bytes, param_local, const_bytes, const_local, result_bytes,
     result_local, est_us, flags, crc, raw_name, lint, deadline_ms, _reserved) = struct.unpack_from(DSP_HEAD_FMT, data)
    if magic != DSP_MAGIC or fmt != DSP_FORMAT:
        raise ValueError("not a DSP image of format 1")
    if head != DSP_HEAD or row != DSP_ROW or word != DSP_WORD or not 1 <= words <= DSP_WORDS_MAX:
        raise ValueError("head, row or word sizes, or the words, out of range")
    rows = words * DSP_ROW
    if len(data) != DSP_HEAD + rows + (const_bytes + DSP_ROW - 1) // DSP_ROW * DSP_ROW:
        raise ValueError("not the size its head says")
    if zlib.crc32(data[:0x24] + bytes(4) + data[0x28:]) != crc:
        raise ValueError("CRC")
    if any(any(data[DSP_HEAD + i * DSP_ROW + DSP_WORD: DSP_HEAD + (i + 1) * DSP_ROW]) for i in range(words)):
        raise ValueError("a row's tail not zero")
    if (not _area_ok(param_local, param_bytes, DSP_WIN_WRITE) or not _area_ok(const_local, const_bytes, DSP_WIN_WRITE)
            or not _area_ok(result_local, result_bytes, DSP_WIN_READ) or result_bytes > DSP_RESULT_MAX
            or (param_bytes and const_bytes and param_local < const_local + const_bytes
                and const_local < param_local + param_bytes)):
        raise ValueError("parameters, constants or result out of the local memory")
    return {"name": _name(raw_name), "words": words, "param_bytes": param_bytes, "const_bytes": const_bytes,
            "result_bytes": result_bytes, "flags": flags}


def parse_lens(data: bytes) -> dict:
    """Head and records of a lens table of version 1; ValueError with the reason if core would refuse it."""
    if len(data) < LNS_HEAD or len(data) > LNS_FILE_MAX:
        raise ValueError("not the length a table may have")
    magic, version, n, raw_name, n0 = struct.unpack_from("<4sHH16sH", data)
    if magic != LNS_MAGIC or version != LNS_VERSION:
        raise ValueError("not a lens table of version 1")
    if not 1 <= n <= LNS_RECS:
        raise ValueError("no records or too many")
    if zlib.crc32(data[LNS_HEAD:]) != struct.unpack_from("<I", data, 28)[0]:
        raise ValueError("CRC")
    off = LNS_HEAD
    for _ in range(n):
        if len(data) - off < LNS_REC_HEAD:
            raise ValueError("not the length its records say")
        size, n10, width = struct.unpack_from("<HHH", data, off)
        mode, levels, bases = data[off + 6], data[off + 7], data[off + 8]
        if (size < LNS_REC_HEAD or size & 15 or size > len(data) - off or mode > LNS_MODE_MAX or not width or not n10
                or (mode >= 2) != (not bases) or levels > (3 if mode == LNS_MODE_MAX else 16) or bases > 8):
            raise ValueError("a record's fields or length")
        off += size
    if off != len(data):
        raise ValueError("not the length its records say")
    return {"name": _name(raw_name), "records": n}


def _parse(kind: str, data: bytes) -> dict:
    return parse_dsp(data) if kind == "dsp" else parse_lens(data)


def _entry(kind: str, file: str, data: bytes) -> dict:
    c = _parse(kind, data)
    e = {"file": file, "name": c["name"], "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
    if kind == "dsp":
        e["words"] = c["words"]
    else:
        e["records"] = c["records"]
    return e


def check(kind: str, folder: Path | None = None) -> list[dict]:
    """The manifest's entries after every check; SystemExit with all problems found otherwise."""
    s = SETS[kind]
    folder = folder or s["dir"]
    man = json.loads((folder / "manifest.json").read_text(encoding="ascii"))
    bad = []
    if (man.get("format"), man.get("version"), man.get("dir")) != (s["format"], 1, s["card"]):
        bad.append(f"manifest: format, version or dir is not ({s['format']!r}, 1, {s['card']!r})")
    entries = man.get("files", [])
    files = [e["file"] for e in entries]
    if not files or len(set(f.upper() for f in files)) != len(files):
        bad.append("no entries, or a repeated file name")
    for e in entries:
        stem, _, ext = e["file"].partition(".")
        if not (1 <= len(stem) <= 8 and ext == s["ext"] and stem.isascii() and stem.isalnum() and stem == stem.upper()):
            bad.append(f"{e['file']}: not an 8.3 upper-case .{s['ext']} name")
            continue
        p = folder / e["file"]
        if not p.is_file():
            bad.append(f"{e['file']}: missing")
            continue
        data = p.read_bytes()
        if len(data) != e["size"] or hashlib.sha256(data).hexdigest() != e["sha256"]:
            bad.append(f"{e['file']}: size or SHA-256 differs from the manifest")
            continue
        try:
            got = _entry(kind, e["file"], data)
        except ValueError as err:
            bad.append(f"{e['file']}: {err}")
            continue
        if got != e:
            bad.append(f"{e['file']}: the file says {got}, the manifest {e}")
        if kind == "dsp" and got["name"] != stem:
            bad.append(f"{e['file']}: the name in its head is {got['name']!r}")
    extra = sorted(p.name for p in folder.iterdir() if p.suffix.upper() == "." + s["ext"] and p.name not in files)
    if extra:
        bad.append(f"not in the manifest: {', '.join(extra)}")
    if bad:
        raise SystemExit(f"{kind} set check failed:\n  " + "\n  ".join(bad))
    return entries


def copy(kind: str, dest: Path, folder: Path | None = None) -> list[dict]:
    folder = folder or SETS[kind]["dir"]
    entries = check(kind, folder)
    dest.mkdir(parents=True, exist_ok=True)
    for e in entries:
        shutil.copyfile(folder / e["file"], dest / e["file"])
    return entries


def write_manifest(kind: str, folder: Path | None = None) -> list[dict]:
    s = SETS[kind]
    folder = folder or s["dir"]
    entries = []
    for p in sorted(folder.iterdir()):
        if p.suffix.upper() == "." + s["ext"]:
            try:
                entries.append(_entry(kind, p.name, p.read_bytes()))
            except ValueError as err:
                raise SystemExit(f"{p.name}: {err}")
    man = {"format": s["format"], "version": 1, "dir": s["card"], "files": entries}
    (folder / "manifest.json").write_text(json.dumps(man, indent=1) + "\n", encoding="ascii", newline="\n")
    return check(kind, folder)


def _show(kind: str, entries: list[dict]) -> None:
    for e in entries:
        what = f"{e['words']} words" if kind == "dsp" else f"{e['records']} records"
        print(f"{e['file']:13} {e['name']:16} {e['size']:7}  {what}")
    print(f"{len(entries)} {'programs' if kind == 'dsp' else 'lens tables'}: OK")


def main(argv: list[str]) -> int:
    if argv and argv[0] == "check" and len(argv) == 1:
        for kind in SETS:
            _show(kind, check(kind))
        return 0
    if len(argv) in (2, 3) and argv[0] == "check" and argv[1] in SETS:
        _show(argv[1], check(argv[1], Path(argv[2]) if len(argv) == 3 else None))
        return 0
    if len(argv) in (3, 4) and argv[0] == "copy" and argv[1] in SETS:
        entries = copy(argv[1], Path(argv[2]), Path(argv[3]) if len(argv) == 4 else None)
        print(f"{argv[2]}: {len(entries)} files")
        return 0
    if len(argv) in (2, 3) and argv[0] == "manifest" and argv[1] in SETS:
        _show(argv[1], write_manifest(argv[1], Path(argv[2]) if len(argv) == 3 else None))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
