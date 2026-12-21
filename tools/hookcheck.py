"""Check OMKit hook sites in an existing MN10300/AM33 text listing.

    python3 tools/hookcheck.py sample.txt --site 100

Synthetic sample.txt:
    100: 11  setlb
    101: 22 33 44 55  mov d0,d1

This reports setlb at 0x100 for Review. Review alone exits 3.
Repeat --site for non-overlapping hexadecimal starts (optional 0x).
ASCII rows use spaces or tabs, hex address, colon, byte pairs
and assembly. A contiguous bytes-only row continues the preceding instruction.
One optional GNU file format preamble (binary or elf32-mn10300).
Blank lines break continuations. Section headings and address <symbol>:
labels also separate spans. All sections must share one address space.
Gaps outside requested spans are allowed. The five-byte jump must fit
in one 16-byte instruction cache line. The displaced span covers whole
instructions until they total at least five bytes. Its end is the return
address. Check direct references into its interior, including any bytes
past the jump. A displaced mov from pc needs Review.

Optional: --image FILE --base HEX. Use a flat image with its first byte
at the given address. All listed bytes must match. Also look for possible
PC-relative call, calls and jmp (16/32-bit offsets) and little-endian
32-bit literals, including the uncached alias. These raw byte matches
need Review. Check starts against a wider listing before trusting them.

Subset: common integer, bit, memory, paired and AM33-2 floating-point
operations, setlb and loops, returns, traps, indirect jmp/calls (review
only), and direct transfers with a hex target, optional <label> and
optional call register list and size. Count break, unknown, udfNN and
udfuNN as possible data, with no known control flow. A final empty GNU
continuation marks a clipped instruction. A final GNU out-of-bounds row
marks missing bytes. None of these rows can establish a hook span.
End windows at instruction boundaries: objdump can also clip a row
without marking it. Other unsupported or malformed rows and omitted rows
(...) invalidate the listing. Checks cover supplied direct references.
Instruction encodings and operand semantics are outside their scope.
No conclusion about indirect targets, runtime behavior or safety is possible.
Exit codes in descending priority within and across sites:
  2  Incomplete or invalid input
  1  Conflict
  3  Manual Review required
  0  No finding in supplied text or optional image
Exit 0 cannot establish safety or confer approval.
"""

import argparse
import re
from bisect import bisect_right
from dataclasses import dataclass
from pathlib import Path
from struct import unpack_from
from typing import Optional


CLEAR = 0
CONFLICT = 1
INCOMPLETE = 2
REVIEW = 3
PRIORITY = (CLEAR, REVIEW, CONFLICT, INCOMPLETE)

WIDTH = 5
CACHE_LINE = 16
LIMIT = 1 << 32
HEX = r"(?:0[xX])?[0-9a-fA-F]{1,8}"
ROW = re.compile(rf"({HEX}):\s+((?:[0-9a-fA-F]{{2}}\s+)*[0-9a-fA-F]{{2}})(?:\s+(.+))?")
TAIL = re.compile(rf"({HEX}):(?:\s+((?:[0-9a-fA-F]{{2}}\s+){{0,7}})"
                  r"Address (0x[0-9a-fA-F]{1,8}) is out of bounds\.)?")
TAIL_BYTES = re.compile(rf"({HEX}):((?:\s+[0-9a-fA-F]{{2}}){{0,3}})")
PREAMBLE = re.compile(r"(?!(?:0[xX])?[0-9a-fA-F]+\s*:)[^:<>]+:"
                      r"\s+file\s+format\s+(?:binary|elf32-mn10300)")
HEADER = re.compile(rf"Disassembly\s+of\s+section\s+[\w.$-]+:|{HEX}\s+<[^<>]+>:")
LOOPS = {"setlb", "lra", "leq", "lne", "lgt", "lge", "llt", "lle",
         "lhi", "lcc", "lcs", "lls", "lvc", "lvs", "lnc", "lns"}
DIRECT = {"bra", "beq", "bne", "bgt", "bge", "blt", "ble", "bhi", "bcc",
          "bcs", "bls", "bvc", "bvs", "bnc", "bns", "jmp", "call", "calls"}
MOVE_LOOPS = {"mov_" + op for op in ("leq", "lne", "lgt", "lge", "llt", "lle",
                                      "lhi", "lcc", "lcs", "lls", "lra")}
FP_CONDITIONS = {"eq", "ne", "gt", "ge", "lt", "le", "uo", "lg", "leg",
                 "ug", "uge", "ul", "ule", "ue"}
DIRECT.update("fb" + condition for condition in FP_CONDITIONS)
LOOPS.update("fl" + condition for condition in FP_CONDITIONS)
TARGET = rf"({HEX})(?:\s+<[^<>]+>)?"
REG = r"(?:[ad][0-3]|r[0-7]|xr[0-9]|[ums]?sp|e?psw|mdr)"
UNSIGNED = r"(?:0[xX][0-9a-fA-F]{1,8}|[0-9]{1,10})"
NUMBER = rf"-?{UNSIGNED}"
VALUE = rf"(?:{REG}|{NUMBER})"
COMMA = r"\s*,\s*"
PAIR = rf"{VALUE}{COMMA}{REG}"
REG_PAIR = rf"{REG}{COMMA}{REG}"
POST_INC = rf"\(\s*{REG}\+{COMMA}{NUMBER}\s*\)"
MEM = rf"\(\s*(?:{NUMBER}|(?:{VALUE}{COMMA})?{REG}|{REG}\+(?:{COMMA}{NUMBER})?)\s*\)"
SAVED = r"(?:[ad][23]|other|exreg[01]|exother)"
REG_LIST = rf"\[\s*(?:{SAVED}(?:{COMMA}{SAVED})*)?\s*\]"
FRAME = rf"{REG_LIST}{COMMA}{UNSIGNED}"
CALL_ARGS = rf"(?:{COMMA}{FRAME})?"
STACK = r"\(\s*u?sp\s*\)"
SINGLE = r"fs(?:[0-9]|[12][0-9]|3[01])"
DOUBLE = r"fd(?:[12]?[02468]|30)"


def floating(op, args):
    if op == "fmov":
        single = rf"(?:{REG}|{MEM}|{SINGLE})"
        double = rf"(?:{MEM}|{DOUBLE})"
        return re.fullmatch(
            rf"(?:{single}|{NUMBER}){COMMA}{SINGLE}|{SINGLE}{COMMA}{single}"
            rf"|{double}{COMMA}{DOUBLE}|{DOUBLE}{COMMA}{double}"
            rf"|{VALUE}{COMMA}fpcr|fpcr{COMMA}{REG}", args)
    if op in {"fmadd", "fmsub", "fnmadd", "fnmsub"}:
        return re.fullmatch(COMMA.join([SINGLE] * 4), args)
    if op in {"ftoi", "itof", "ftod", "dtof"}:
        src = DOUBLE if op == "dtof" else SINGLE
        dst = DOUBLE if op == "ftod" else SINGLE
        return re.fullmatch(rf"{src}{COMMA}{dst}", args)
    if op in {"fabs", "fneg", "frsqrt", "fsqrt"}:
        return any(re.fullmatch(rf"{reg}(?:{COMMA}{reg})?", args)
                   for reg in (SINGLE, DOUBLE))
    if op in {"fadd", "fsub", "fmul", "fdiv", "fcmp"}:
        for reg in (SINGLE, DOUBLE):
            src = rf"(?:{SINGLE}|{NUMBER})" if reg == SINGLE else DOUBLE
            third = "" if op == "fcmp" else rf"(?:{COMMA}{reg})?"
            if re.fullmatch(rf"{src}{COMMA}{reg}{third}", args):
                return True
    return False


# Match complete operand forms so commas inside addresses and lists stay local.
def ordinary(op, args):
    if op == "nop":
        return not args
    if op.startswith("f") or op in {"itof", "dtof"}:
        return floating(op, args)
    if op == "dcpf":
        return re.fullmatch(MEM, args)
    if op == "movm":
        return re.fullmatch(rf"{STACK}{COMMA}{REG_LIST}|{REG_LIST}{COMMA}{STACK}", args)
    if op in {"mov", "movu", "movb", "movbu", "movh", "movhu"}:
        return re.fullmatch(rf"(?:{VALUE}|pc|{MEM}){COMMA}{REG}|{REG}{COMMA}{MEM}", args)
    if op in {"btst", "bset", "bclr"}:
        labeled = rf"\({HEX}\s+<[^<>]+>\)"
        return re.fullmatch(rf"{VALUE}{COMMA}(?:{MEM}|{REG}|{labeled})", args)
    if op in {"clr", "inc", "inc4", "not", "asl2", "ror", "rol", "ext",
              "mcst9", "mcst48", "getchx", "getclx"}:
        return re.fullmatch(REG, args)
    if op in {"extb", "extbu", "exth", "exthu"}:
        return re.fullmatch(rf"{REG}(?:{COMMA}{REG})?", args)
    if op in {"sat16", "swap", "swaph", "swhw", "bsch"}:
        return re.fullmatch(REG_PAIR, args)
    if op in {"mul", "mulu"}:
        return re.fullmatch(rf"{PAIR}|{REG_PAIR}{COMMA}{REG_PAIR}", args)
    if op in {"cmp", "div", "divu", "mac", "macu", "macb", "macbu", "mach", "machu",
              "dmach", "dmachu", "dmulh", "dmulhu", "mcste"}:
        return re.fullmatch(PAIR, args)
    if op in {"add", "addc", "sub", "subc", "and", "or", "xor", "asr", "lsr", "asl"}:
        return re.fullmatch(rf"{PAIR}(?:{COMMA}{REG})?", args)

    first, _, second = op.partition("_")
    if second in {"add", "sub", "mov", "asr", "lsr", "asl", "cmp"}:
        if first in {"add", "sub", "mov", "cmp"} and op != "cmp_cmp":
            return re.fullmatch(rf"{PAIR}{COMMA}{PAIR}", args)
        if first in {"and", "or", "xor", "swhw", "sat16", "dmach"}:
            return re.fullmatch(rf"{REG_PAIR}{COMMA}{PAIR}", args)
    return False


@dataclass
class Instruction:
    start: int
    data: bytearray
    line: int
    block: int
    review: Optional[str] = None
    target: Optional[int] = None
    opaque: Optional[str] = None

    @property
    def end(self):
        return self.start + len(self.data)


# GNU binutils 2.42, opcodes/m10300-opc.c and m10300-dis.c. These can occur
# in data interspersed with code. Keep the operand checks narrow.
def possible_data(op, args):
    if op == "break":
        return not args
    if op == "unknown":
        return not args or re.fullmatch(r"0x[0-9a-fA-F]{1,8}", args)
    if re.fullmatch(r"udf(?:0[0-9]|1[0-5])", op):
        return re.fullmatch(rf"(?:d[0-3]|{NUMBER}){COMMA}d[0-3]", args)
    if re.fullmatch(r"udf(?:2[0-9]|3[0-5])", op):
        return re.fullmatch(rf"d[0-3]{COMMA}d[0-3]", args)
    if re.fullmatch(r"udfu(?:0[0-9]|1[0-5])", op):
        return re.fullmatch(rf"{UNSIGNED}{COMMA}d[0-3]", args)
    return False


def instruction(start, data, assembly, number, block):
    fields = assembly.split(None, 1)
    op = fields[0]
    args = fields[1] if len(fields) == 2 else ""
    record = Instruction(start, data, number, block, f"displaced control flow ({op})")
    if op in DIRECT:
        match = re.fullmatch(TARGET + (CALL_ARGS if op == "call" else ""), args)
        if match:
            record.target = int(match[1], 16)
            return record
        if op in {"jmp", "calls"} and re.fullmatch(r"\(\s*a[0-3]\s*\)", args):
            return record
    elif not args and (op in LOOPS or op in {"retf", "rets", "rti", "trap", "rtm"}):
        return record
    elif op in {"ret", "retf"} and re.fullmatch(FRAME, args):
        return record
    elif op in MOVE_LOOPS and re.fullmatch(rf"{POST_INC}{COMMA}{REG}", args):
        return record
    elif op == "syscall" and re.fullmatch(UNSIGNED, args):
        return record
    elif possible_data(op, args):
        return Instruction(start, data, number, block, opaque="possible data")
    elif ordinary(op, args):
        record.review = "displaced mov reads pc" if op == "mov" and args.startswith("pc") else None
        return record
    raise ValueError(f"unsupported or missing assembly at line {number}")


def read_listing(lines):
    records = {}
    block = 0
    previous = None
    clipped = False
    pending = None
    for number, line in enumerate(lines, 1):
        line = line.strip(" \t\n")
        if not line.isascii() or not line.replace("\t", " ").isprintable():
            raise ValueError(f"invalid row at line {number}")
        if not line:
            previous = None
            continue
        if clipped:
            # GNU can wrap the last bytes after the diagnostic and a blank line.
            suffix = TAIL_BYTES.fullmatch(line)
            if pending and suffix and int(suffix[1], 16) == pending.end:
                pending.data.extend(bytearray.fromhex(suffix[2]))
                if pending.end > LIMIT:
                    raise ValueError(f"address overflow at line {number}")
                pending = None
                continue
            raise ValueError(f"non-final cut-off row before line {number}")
        if HEADER.fullmatch(line) or (not block and not records and PREAMBLE.fullmatch(line)):
            block = number
            previous = None
            continue
        match = ROW.fullmatch(line)
        if not match or line.endswith(" is out of bounds."):
            # A physical EOF and --stop-address produce different diagnostics.
            tail = TAIL.fullmatch(line)
            if not tail:
                raise ValueError(f"invalid row at line {number}")
            start = int(tail[1], 16)
            if tail[3] and start == int(tail[3], 16) and start not in records:
                data = bytearray.fromhex(tail[2])
                if start + len(data) > LIMIT:
                    raise ValueError(f"address overflow at line {number}")
                records[start] = Instruction(start, data, number, block, opaque="cut-off row")
                if len(data) == 4:
                    pending = records[start]
            elif not tail[3] and previous and (previous.end == start or
                    (len(previous.data) in (2, 3) and previous.start + 4 == start)):
                # --stop-address can clip a four-byte column to two or three bytes.
                previous.opaque = "cut-off row"
            else:
                raise ValueError(f"invalid cut-off row at line {number}")
            clipped = True
            continue
        address, data, assembly = match.groups()
        start = int(address, 16)
        data = bytearray.fromhex(data)
        if start + len(data) > LIMIT:
            raise ValueError(f"address overflow at line {number}")
        if assembly:
            if start in records:
                raise ValueError(f"duplicate address at line {number}")
            previous = instruction(start, data, assembly, number, block)
            records[start] = previous
        elif previous and previous.end == start:
            previous.data.extend(data)
        else:
            raise ValueError(f"orphan continuation at line {number}")

    previous = None
    for start in sorted(records):
        record = records[start]
        if previous and previous.end > start:
            raise ValueError(f"overlapping records at line {record.line} and line {previous.line}")
        previous = record
    return records


def direct_references(records):
    references = {}
    for record in records.values():
        if record.target is not None:
            references.setdefault(record.target, []).append(record.start)
    return references


def displaced(site, records):
    # drv_code_jump writes five bytes. A trampoline must displace the
    # entire last instruction even when only its first byte is replaced.
    jump_end = site + WIDTH
    cursor = site
    covered = []
    while cursor < jump_end:
        record = records.get(cursor)
        if not record:
            return covered, f"missing instruction at {cursor:#x}"
        if record.opaque:
            return covered, f"{record.opaque} at line {record.line}"
        if covered and record.block != covered[0].block:
            return covered, f"header at line {max(record.block, covered[0].block)} at {cursor:#x}"
        covered.append(record)
        cursor = record.end
    if cursor == LIMIT:
        return covered, "return address out of range"
    return covered, None


# GNU MN10300 objdump: opcode, signed PC displacement, then (call only)
# the saved-register mask and stack size. calls has a two-byte opcode.
TRANSFERS = {
    0xcc: ("jmp", "<h", 3), 0xdc: ("jmp", "<i", 5),
    0xcd: ("call", "<h", 5), 0xdd: ("call", "<i", 7),
    0xfa: ("calls", "<h", 4), 0xfc: ("calls", "<i", 6),
}
UNCACHED = 0x40000000
SHOW = 12


def candidates(image, base, size, targets):
    # Probe every byte, even on odd addresses. Keep enough overlap for
    # the longest instruction, but scan each possible start only once.
    low = {t & 255 for t in targets}
    image.seek(0)
    buf = b""
    while size:
        n = min(size, 1 << 20)
        want = min(size, n + 6)
        buf += image.read(want - len(buf))
        if len(buf) != want:
            raise ValueError("short image read")
        for i, byte in enumerate(buf[:n]):
            if byte in low and i + 4 <= want:
                word = unpack_from("<I", buf, i)[0]
                if word in targets or word - UNCACHED in targets:
                    yield base + i, word, "literal"
            if byte not in TRANSFERS:
                continue
            op, fmt, length = TRANSFERS[byte]
            if i + length > want or (op == "calls" and buf[i + 1] != 0xff):
                continue
            disp = unpack_from(fmt, buf, i + (2 if op == "calls" else 1))[0]
            target = (base + i + disp) % LIMIT
            if target in targets or target - UNCACHED in targets:
                yield base + i, target, op
        buf = buf[n:]
        base += n
        size -= n


def image_reviews(path, base, sites, records):
    targets = {}
    for site in sites:
        covered, problem = displaced(site, records)
        if not problem:
            for target in range(site + 1, covered[-1].end):
                targets[target] = site

    starts = sorted(records)
    reviews = {}
    counts = {}
    if not path.is_file():
        raise ValueError("expected a regular image file")
    with path.open("rb") as image:
        size = image.seek(0, 2)
        if not size or base + size > LIMIT:
            raise ValueError("empty or out-of-range image")
        for record in records.values():
            if record.start < base or record.end > base + size:
                raise ValueError(f"image does not cover line {record.line}")
            image.seek(record.start - base)
            if image.read(len(record.data)) != record.data:
                raise ValueError(f"image differs from listing at line {record.line}")
        for source, value, kind in candidates(image, base, size, targets):
            if kind != "literal":
                # Reject a start in a listed instruction. An opaque row says
                # nothing about code boundaries. Keep unmatched hits for review.
                pos = bisect_right(starts, source)
                row = records[starts[pos - 1]] if pos else None
                if row and not row.opaque and row.start < source < row.end:
                    continue
            for target in (value, value - UNCACHED):
                if target not in targets:
                    continue
                if kind != "literal" and source in records and records[source].target == target:
                    continue    # already reported as a direct reference
                site = targets[target]
                counts[site] = counts.get(site, 0) + 1
                if counts[site] <= SHOW:
                    alias = " (uncached alias)" if value != target else ""
                    message = f"Review: possible {kind} at {source:#x} -> {value:#x}{alias}"
                    reviews.setdefault(site, []).append(message)
    for site, count in counts.items():
        if count > SHOW:
            reviews[site].append(f"Review: {count - SHOW} more image matches")
    return reviews


def check(site, records, references, next_site=None, matches=None):
    jump_end = site + WIDTH
    covered, problem = displaced(site, records)
    cursor = covered[-1].end if covered else site
    reasons = []
    outcomes = {CLEAR}
    if site // CACHE_LINE != (jump_end - 1) // CACHE_LINE:
        reasons.append(f"Conflict: jump crosses a {CACHE_LINE}-byte instruction cache line")
        outcomes.add(CONFLICT)
    sources = (source for target in range(site + 1, max(jump_end, cursor))
               for source in references.get(target, ()))
    for source in sorted(sources):
        reasons.append(f"Conflict: direct reference {source:#x} -> {records[source].target:#x}")
        outcomes.add(CONFLICT)
    for record in covered:
        if record.review:
            outcomes.add(REVIEW)
            reasons.append(f"Review: {record.review} at {record.start:#x}")
    if next_site is not None and cursor > next_site:
        problem = f"displaced span overlaps site {next_site:#x}"
    if problem:
        reasons.insert(0, f"Incomplete: {problem}")
        outcomes.add(INCOMPLETE)
    if matches:
        reasons.extend(matches)
        outcomes.add(REVIEW)
    if not reasons:
        reasons.append("No finding in supplied listing" + (" or image" if matches is not None else ""))
    count = len(covered)
    size = f"{cursor - site}/{WIDTH}" if cursor < jump_end else str(cursor - site)
    coverage = f"{size} bytes, {count} instruction" + ("" if count == 1 else "s")
    if cursor >= jump_end and cursor < LIMIT:
        coverage += f", return {cursor:#x}"
    print(f"{site:#x} | {coverage} | " + " | ".join(reasons))
    return max(outcomes, key=PRIORITY.index)


class Parser(argparse.ArgumentParser):
    def error(self, message):
        # argparse can include untrusted command-line values in diagnostics.
        super().error("expected a listing and non-overlapping hook sites in hexadecimal")


def main():
    parser = Parser(description=__doc__, allow_abbrev=False,
                    formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("listing", type=Path)
    parser.add_argument("--site", action="append", required=True, metavar="HEX")
    parser.add_argument("--image", type=Path, metavar="FILE")
    parser.add_argument("--base", metavar="HEX")
    args = parser.parse_args()
    if (args.image is None) != (args.base is None):
        parser.exit(2, "error: supply --image FILE and --base HEX together\n")
    if args.base is not None and not re.fullmatch(HEX, args.base):
        parser.exit(2, "error: expected a hexadecimal base address\n")
    if any(not re.fullmatch(HEX, value) for value in args.site):
        parser.exit(2, "error: expected a hexadecimal site address\n")
    sites = sorted(int(value, 16) for value in args.site)
    if sites[-1] + WIDTH > LIMIT or any(a + WIDTH > b for a, b in zip(sites, sites[1:])):
        parser.exit(2, "error: duplicate, overlapping or out-of-range sites\n")
    try:
        with args.listing.open(encoding="ascii", errors="surrogateescape") as lines:
            records = read_listing(lines)
        matches = {}
        if args.image is not None:
            matches = image_reviews(args.image, int(args.base, 16), sites, records)
    except (OSError, UnicodeError):
        reason = "cannot read listing or image" if args.image is not None else "cannot read ASCII listing"
    except ValueError as error:
        reason = str(error)
    else:
        data = sum(r.opaque == "possible data" for r in records.values())
        clipped = sum(r.opaque == "cut-off row" for r in records.values())
        if data or clipped:
            print(f"Listing: possible data rows: {data}, cut-off rows: {clipped}")
        references = direct_references(records)
        outcomes = (check(site, records, references, following, matches.get(site, ()) if args.image else None)
                    for site, following in zip(sites, sites[1:] + [None]))
        return max(outcomes, key=PRIORITY.index)

    for site in sites:
        print(f"{site:#x} | coverage unknown | Incomplete: {reason}")
    return INCOMPLETE


if __name__ == "__main__":
    raise SystemExit(main())
