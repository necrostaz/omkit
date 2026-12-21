"""Packed pictures: a module's on-demand pictures in PackBits runs (src/modules/creatprf/packbits.h), for a smaller
module file. Core reads and checks every byte of a module's on-demand data at start, so CREATPRF's 41 pictures (67 KB,
mostly runs of one value) cost about 90 ms of the boot as they were; packed they are about a third.

    python3 OMKit/tools/packpics.py SRC DST        # SRC/1_<id>.bin -> DST/1_<id>.bin, packed where it is smaller

A picture file: u16 width, u16 height (little endian), then its pixel bytes. Packed: u16 width | 0x8000, u16 height,
then the runs: a control byte c < 128 and c + 1 bytes as they are, or c >= 128 and one byte repeated c - 125 times.
A file that would not be smaller, and any file that is not a picture (type 1), is copied as it is. Each packed file
is unpacked again here and compared before it is written. The build runs this (src/modules/Makefile, PACKED_PICTURES)
"""
import shutil
import struct
import sys
from pathlib import Path

PACKED = 0x8000


def pack(data: bytes) -> bytes:
    out = bytearray()
    i, n = 0, len(data)
    while i < n:
        j = i
        while j < n and j - i < 130 and data[j] == data[i]:
            j += 1
        if j - i >= 3:
            out += bytes([j - i + 125, data[i]])
            i = j
            continue
        k, lit = i, bytearray()
        while k < n and len(lit) < 128 and not (k + 2 < n and data[k] == data[k + 1] == data[k + 2]):
            lit.append(data[k])
            k += 1
        out += bytes([len(lit) - 1]) + lit
        i = k
    return bytes(out)


def unpack(runs: bytes, want: int) -> bytes:
    out, i = bytearray(), 0
    while i < len(runs):
        c = runs[i]
        i += 1
        if c < 128:
            out += runs[i:i + c + 1]
            i += c + 1
        else:
            out += bytes([runs[i]]) * (c - 125)
            i += 1
    if len(out) != want:
        raise ValueError("runs give %d bytes, not %d" % (len(out), want))
    return bytes(out)


def pack_file(data: bytes) -> bytes:
    if len(data) < 4:
        return data
    w, h = struct.unpack_from("<HH", data)
    body = data[4:]
    if w & PACKED or len(body) != (w + 1) // 2 * h:
        raise ValueError("not a picture: %u x %u and %u bytes" % (w, h, len(body)))
    runs = pack(body)
    if 4 + len(runs) >= len(data):
        return data
    if unpack(runs, len(body)) != body:
        raise ValueError("the runs do not give the picture back")
    return struct.pack("<HH", w | PACKED, h) + runs


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
        return 2
    src, dst = Path(argv[1]), Path(argv[2])
    dst.mkdir(parents=True, exist_ok=True)
    for old in dst.iterdir():
        if old.is_file():
            old.unlink()
    before = after = 0
    for f in sorted(src.iterdir()):
        if not f.is_file():
            continue
        data = f.read_bytes()
        out = pack_file(data) if f.name.startswith("1_") else data
        if out is data:
            shutil.copyfile(f, dst / f.name)
        else:
            (dst / f.name).write_bytes(out)
        before += len(data)
        after += len(out)
    print("  pack  %s: %u -> %u bytes" % (dst.name, before, after))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
