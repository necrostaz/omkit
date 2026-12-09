"""The emulator's card image (om-emu's OMSD format: the stored sectors of a card): put a file into a directory, read a
file, delete one, list a directory. For the emulator tests only.

The card is formatted by the firmware itself (om-emu's `bin/card.mjs new`, FAT32 on its 8 GiB card). Names are 8.3; a
file name that is not (mixed case, longer, other characters) is written as a long name (FAT LFN entries and a short
alias NAME~N.EXT), as a computer would write it.

    python3 tests/emu/card.py <card> ls [DIR]
    python3 tests/emu/card.py <card> put <DIR> <NAME.EXT> <file>
    python3 tests/emu/card.py <card> rm <DIR> <NAME.EXT>
    python3 tests/emu/card.py <card> cat <DIR> <NAME.EXT> [out]
"""
import struct
import sys
from pathlib import Path

SECTOR = 512
EOC = 0x0FFFFFFF


class Card:
    def __init__(self, path: Path):
        self.path = path
        b = path.read_bytes()
        if b[:4] != b"OMSD":
            raise SystemExit("not an OMSD image")
        self.sectors, n = struct.unpack_from("<II", b, 8)
        self.data = {}
        for i in range(n):
            o = 16 + i * (4 + SECTOR)
            self.data[struct.unpack_from("<I", b, o)[0]] = bytearray(b[o + 4:o + 4 + SECTOR])
        mbr = self.sector(0)
        self.start = struct.unpack_from("<I", mbr, 0x1BE + 8)[0] if mbr[0x1FE:0x200] == b"\x55\xaa" and mbr[0] not in (0xEB, 0xE9) else 0
        b0 = self.sector(self.start)
        self.spc = b0[13]
        self.reserved = struct.unpack_from("<H", b0, 14)[0]
        self.nfats = b0[16]
        self.fatsz = struct.unpack_from("<I", b0, 36)[0]
        self.root = struct.unpack_from("<I", b0, 44)[0]
        if struct.unpack_from("<H", b0, 22)[0] or not self.fatsz:
            raise SystemExit("FAT32 expected")
        self.fat0 = self.start + self.reserved
        self.heap = self.fat0 + self.nfats * self.fatsz

    def sector(self, n: int) -> bytearray:
        return self.data.setdefault(n, bytearray(SECTOR))

    def save(self) -> None:
        keys = sorted(k for k, v in self.data.items() if any(v))
        out = bytearray(b"OMSD" + struct.pack("<III", 1, self.sectors, len(keys)))
        for k in keys:
            out += struct.pack("<I", k) + self.data[k]
        self.path.write_bytes(out)

    def fat_get(self, c: int) -> int:
        s = self.sector(self.fat0 + c * 4 // SECTOR)
        return struct.unpack_from("<I", s, c * 4 % SECTOR)[0] & 0x0FFFFFFF

    def fat_set(self, c: int, v: int) -> None:
        for f in range(self.nfats):
            s = self.sector(self.fat0 + f * self.fatsz + c * 4 // SECTOR)
            struct.pack_into("<I", s, c * 4 % SECTOR, v)

    def alloc(self) -> int:
        c = 3
        while self.fat_get(c):
            c += 1
        self.fat_set(c, EOC)
        for i in range(self.spc):
            self.data[self.cluster_sector(c) + i] = bytearray(SECTOR)
        return c

    def cluster_sector(self, c: int) -> int:
        return self.heap + (c - 2) * self.spc

    def chain(self, c: int) -> list[int]:
        out = []
        while 2 <= c < 0x0FFFFFF8:
            out.append(c)
            c = self.fat_get(c)
        return out

    def entries(self, cl: int):
        """(sector, offset, entry) for every used 8.3 entry of the directory; a free entry comes last, if there is one."""
        for c in self.chain(cl):
            for i in range(self.spc):
                s = self.sector(self.cluster_sector(c) + i)
                for o in range(0, SECTOR, 32):
                    if s[o] == 0:
                        return
                    if s[o] != 0xE5 and s[o + 11] != 0x0F:
                        yield s, o

    def find(self, cl: int, name: str):
        if not is_short(name):
            e = self.find_long(cl, name)
            return e[:2] if e else None
        key = short(name)
        for s, o in self.entries(cl):
            if bytes(s[o:o + 11]) == key:
                return s, o
        return None

    def slots(self, cl: int):
        """(sector, offset) of every 32-byte slot of the directory, in order."""
        for c in self.chain(cl):
            for i in range(self.spc):
                s = self.sector(self.cluster_sector(c) + i)
                for o in range(0, SECTOR, 32):
                    yield s, o

    def find_long(self, cl: int, name: str):
        """(sector, offset, LFN slots) of the 8.3 entry whose long name is name (without case)."""
        parts, run = {}, []
        for s, o in self.slots(cl):
            if s[o] == 0:
                return None
            if s[o] == 0xE5:
                parts, run = {}, []
                continue
            if s[o + 11] == 0x0F:
                parts[s[o] & 0x1F] = bytes(s[o + 1:o + 11] + s[o + 14:o + 26] + s[o + 28:o + 32])
                run.append((s, o))
                continue
            if parts:
                raw = b"".join(parts[k] for k in sorted(parts))
                long = raw.decode("utf-16-le", "replace").split("\0")[0]
                if long.lower() == name.lower() and s[o] != 0xE5:
                    return s, o, run
            parts, run = {}, []
        return None

    def free_entry(self, cl: int) -> tuple[bytearray, int]:
        for c in self.chain(cl):
            for i in range(self.spc):
                s = self.sector(self.cluster_sector(c) + i)
                for o in range(0, SECTOR, 32):
                    if s[o] in (0, 0xE5):
                        return s, o
        raise SystemExit("directory is full")

    def dir_cluster(self, name: str, create: bool = False) -> int:
        """Directory cluster; the path may be nested: OMKIT/MODULES or OMKIT\\MODULES."""
        cl = self.root
        for part in [x for x in name.replace("\\", "/").split("/") if x]:
            cl = self._subdir(cl, part, create)
        return cl

    def _subdir(self, parent: int, name: str, create: bool) -> int:
        e = self.find(parent, name)
        if e:
            s, o = e
            return struct.unpack_from("<H", s, o + 20)[0] << 16 | struct.unpack_from("<H", s, o + 26)[0]
        if not create:
            raise SystemExit(f"no directory {name}")
        c = self.alloc()
        for i in range(self.spc):
            self.data[self.cluster_sector(c) + i] = bytearray(SECTOR)
        s = self.sector(self.cluster_sector(c))
        self._entry(s, 0, short_raw(".", ""), 0x10, c, 0)
        self._entry(s, 32, short_raw("..", ""), 0x10, 0 if parent == self.root else parent, 0)
        s, o = self.free_entry(parent)
        self._entry(s, o, short(name), 0x10, c, 0)
        return c

    @staticmethod
    def _entry(s: bytearray, o: int, name: bytes, attr: int, c: int, size: int) -> None:
        s[o:o + 32] = bytes(32)
        s[o:o + 11] = name
        s[o + 11] = attr
        struct.pack_into("<H", s, o + 20, c >> 16)
        struct.pack_into("<H", s, o + 26, c & 0xFFFF)
        struct.pack_into("<I", s, o + 28, size)

    def rm(self, dirname: str, name: str) -> bool:
        cl = self.dir_cluster(dirname)
        e = self.find(cl, name) if is_short(name) else self.find_long(cl, name)
        if not e:
            return False
        s, o = e[:2]
        for ls, lo in (e[2] if len(e) > 2 else []):
            ls[lo] = 0xE5
        c = struct.unpack_from("<H", s, o + 20)[0] << 16 | struct.unpack_from("<H", s, o + 26)[0]
        for k in self.chain(c):
            self.fat_set(k, 0)
        s[o] = 0xE5
        return True

    def put(self, dirname: str, name: str, body: bytes) -> None:
        cl = self.dir_cluster(dirname, True)
        self.rm(dirname, name)
        first, prev = 0, 0
        size = self.spc * SECTOR
        for off in range(0, len(body), size):
            c = self.alloc()
            if prev:
                self.fat_set(prev, c)
            first = first or c
            prev = c
            part = body[off:off + size]
            for i in range(0, len(part), SECTOR):
                self.data[self.cluster_sector(c) + i // SECTOR] = bytearray(part[i:i + SECTOR].ljust(SECTOR, b"\0"))
        if is_short(name):
            s, o = self.free_entry(cl)
            self._entry(s, o, short(name), 0x20, first, len(body))
            if name == name.lower():
                s[o + 12] = 0x08 | (0x10 if "." in name else 0)   # NT case flags: base and extension in lower case
            return
        alias = self.alias(cl, name)
        units = name.encode("utf-16-le")
        units += b"\0\0" if len(units) % 26 else b""
        units = units.ljust(-(-len(units) // 26) * 26, b"\xff")
        n = len(units) // 26
        run = self.free_run(cl, n + 1)
        check = lfn_checksum(alias)
        for k in range(n):                  # the last part first, marked 0x40
            s, o = run[k]
            seq = n - k
            part = units[(seq - 1) * 26:seq * 26]
            s[o:o + 32] = bytes(32)
            s[o] = seq | (0x40 if k == 0 else 0)
            s[o + 1:o + 11] = part[0:10]
            s[o + 11] = 0x0F
            s[o + 13] = check
            s[o + 14:o + 26] = part[10:22]
            s[o + 28:o + 32] = part[22:26]
        s, o = run[n]
        self._entry(s, o, alias, 0x20, first, len(body))

    def alias(self, cl: int, name: str) -> bytes:
        """A free short alias BASE~N.EXT for a long name (as Windows makes them)."""
        base, dot, ext = name.rpartition(".") if "." in name else (name, "", "")
        keep = lambda x: "".join(c for c in x.upper() if c.isalnum() or c == "_")  # noqa: E731
        base, ext = keep(base) or "X", keep(ext)[:3]
        used = {bytes(s[o:o + 11]) for s, o in self.entries(cl)}
        for k in range(1, 100):
            tail = f"~{k}"
            cand = short_raw(base[:8 - len(tail)] + tail, ext)
            if cand not in used:
                return cand
        raise SystemExit("no free short alias")

    def free_run(self, cl: int, k: int):
        """k consecutive free slots of the directory."""
        run = []
        for s, o in self.slots(cl):
            run = run + [(s, o)] if s[o] in (0, 0xE5) else []
            if len(run) == k:
                return run
        raise SystemExit("directory is full")

    def get(self, dirname: str, name: str) -> bytes | None:
        e = self.find(self.dir_cluster(dirname), name)
        if not e:
            return None
        s, o = e
        c = struct.unpack_from("<H", s, o + 20)[0] << 16 | struct.unpack_from("<H", s, o + 26)[0]
        size = struct.unpack_from("<I", s, o + 28)[0]
        out = bytearray()
        for k in self.chain(c):
            for i in range(self.spc):
                out += self.sector(self.cluster_sector(k) + i)
        return bytes(out[:size])

    def ls(self, dirname: str) -> list[tuple[str, int, int]]:
        cl = self.dir_cluster(dirname)
        return [(bytes(s[o:o + 11]).decode("latin1"), s[o + 11], struct.unpack_from("<I", s, o + 28)[0]) for s, o in self.entries(cl)]


def is_short(name: str) -> bool:
    """An 8.3 name of one case (a computer writes it without long name entries)."""
    base, dot, ext = name.partition(".")
    ok = lambda x: all(c.isalnum() and c.isascii() or c == "_" for c in x)  # noqa: E731
    return (0 < len(base) <= 8 and len(ext) <= 3 and "." not in ext and ok(base) and ok(ext)
            and (name == name.upper() or name == name.lower()) and (not dot or ext))


def lfn_checksum(alias: bytes) -> int:
    s = 0
    for c in alias:
        s = ((s >> 1) | (s << 7 & 0x80)) + c & 0xFF
    return s


def short_raw(base: str, ext: str) -> bytes:
    return base.upper().ljust(8).encode() + ext.upper().ljust(3).encode()


def short(name: str) -> bytes:
    base, _, ext = name.partition(".")
    return short_raw(base, ext)


def main() -> int:
    card = Card(Path(sys.argv[1]))
    cmd, args = sys.argv[2], sys.argv[3:]
    if cmd == "ls":
        for row in card.ls(args[0] if args else ""):
            print(*row)
    elif cmd == "put":
        card.put(args[0], args[1], Path(args[2]).read_bytes())
        card.save()
    elif cmd == "rm":
        print(card.rm(args[0], args[1]))
        card.save()
    elif cmd == "cat":
        data = card.get(args[0], args[1])
        if data is None:
            raise SystemExit("no such file")
        if len(args) > 2:
            Path(args[2]).write_bytes(data)
        else:
            sys.stdout.write(data.decode("latin1"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
