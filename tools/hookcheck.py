"""Check declared five-byte spans in an existing MN10300/AM33 text listing.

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
Gaps outside requested spans are allowed. Both ends of a span must be
instruction boundaries.

Subset: common integer, bit, memory, paired and AM33-2 floating-point
operations, setlb and loops, returns, traps, indirect jmp/calls (review
only), and direct transfers with a hex target, optional <label> and
optional call register list and size. Omitted rows (...), user-defined
udf operations, other unsupported operations and malformed rows invalidate
the listing. Checks cover text structure and supplied direct references.
Instruction encodings and operand semantics are outside their scope.
No conclusion about indirect targets, runtime behavior or safety is possible.
Exit codes in descending priority within and across sites:
  2  Incomplete or invalid input
  1  Conflict
  3  Manual Review required
  0  No finding in supplied text
Exit 0 cannot establish safety or confer approval.
"""

import argparse
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Optional


CLEAR = 0
CONFLICT = 1
INCOMPLETE = 2
REVIEW = 3
PRIORITY = (CLEAR, REVIEW, CONFLICT, INCOMPLETE)

WIDTH = 5
LIMIT = 1 << 32
HEX = r"(?:0[xX])?[0-9a-fA-F]{1,8}"
ROW = re.compile(rf"({HEX}):\s+((?:[0-9a-fA-F]{{2}}\s+)*[0-9a-fA-F]{{2}})(?:\s+(.+))?")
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
    end: int
    line: int
    block: int
    flow: Optional[str] = None
    target: Optional[int] = None


def instruction(start, end, assembly, number, block):
    fields = assembly.split(None, 1)
    op = fields[0]
    args = fields[1] if len(fields) == 2 else ""
    record = Instruction(start, end, number, block, op)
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
    elif ordinary(op, args):
        record.flow = None
        return record
    raise ValueError(f"unsupported or missing assembly at line {number}")


def read_listing(lines):
    records = {}
    block = 0
    previous = None
    for number, line in enumerate(lines, 1):
        line = line.strip(" \t\n")
        if not line.isascii() or not line.replace("\t", " ").isprintable():
            raise ValueError(f"invalid row at line {number}")
        if not line:
            previous = None
            continue
        if HEADER.fullmatch(line) or (not block and not records and PREAMBLE.fullmatch(line)):
            block = number
            previous = None
            continue
        match = ROW.fullmatch(line)
        if not match:
            raise ValueError(f"invalid row at line {number}")
        address, data, assembly = match.groups()
        start = int(address, 16)
        end = start + len(data.split())
        if end > LIMIT:
            raise ValueError(f"address overflow at line {number}")
        if assembly:
            if start in records:
                raise ValueError(f"duplicate address at line {number}")
            previous = instruction(start, end, assembly, number, block)
            records[start] = previous
        elif previous and previous.end == start:
            previous.end = end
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


def check(site, records, references):
    stop = site + WIDTH
    cursor = site
    covered = []
    problem = None
    while cursor < stop and cursor in records:
        record = records[cursor]
        if covered and record.block != covered[0].block:
            problem = f"header at line {max(record.block, covered[0].block)}"
            break
        if record.end > stop:
            problem = f"split instruction at line {record.line}"
            break
        covered.append(record)
        cursor = record.end

    reasons = []
    outcomes = {CLEAR}
    sources = (source for target in range(site + 1, stop)
               for source in references.get(target, ()))
    for source in sorted(sources):
        reasons.append(f"Conflict: direct reference {source:#x} -> {records[source].target:#x}")
        outcomes.add(CONFLICT)
    for record in covered:
        if record.flow:
            outcomes.add(REVIEW)
            reasons.append(f"Review: displaced control flow ({record.flow}) at {record.start:#x}")
    if cursor != stop:
        problem = problem or "missing instruction"
        reasons.insert(0, f"Incomplete: {problem} at {cursor:#x}")
        outcomes.add(INCOMPLETE)
    if not reasons:
        reasons.append("No finding in supplied listing")
    count = len(covered)
    coverage = f"{cursor - site}/{WIDTH} bytes, {count} instruction" + ("" if count == 1 else "s")
    print(f"{site:#x} | {coverage} | " + " | ".join(reasons))
    return max(outcomes, key=PRIORITY.index)


class Parser(argparse.ArgumentParser):
    def error(self, message):
        # argparse can include untrusted command-line values in diagnostics.
        super().error("expected a listing and non-overlapping five-byte sites in hexadecimal")


def main():
    parser = Parser(description=__doc__, allow_abbrev=False,
                    formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("listing", type=Path)
    parser.add_argument("--site", action="append", required=True, metavar="HEX")
    args = parser.parse_args()
    if any(not re.fullmatch(HEX, value) for value in args.site):
        parser.exit(2, "error: expected a hexadecimal site address\n")
    sites = sorted(int(value, 16) for value in args.site)
    if sites[-1] + WIDTH > LIMIT or any(a + WIDTH > b for a, b in zip(sites, sites[1:])):
        parser.exit(2, "error: duplicate, overlapping or out-of-range sites\n")
    try:
        with args.listing.open(encoding="ascii", errors="surrogateescape") as lines:
            records = read_listing(lines)
    except (OSError, UnicodeError):
        reason = "cannot read ASCII listing"
    except ValueError as error:
        reason = str(error)
    else:
        references = direct_references(records)
        outcomes = (check(site, records, references) for site in sites)
        return max(outcomes, key=PRIORITY.index)

    for site in sites:
        print(f"{site:#x} | coverage unknown | Incomplete: {reason}")
    return INCOMPLETE


if __name__ == "__main__":
    raise SystemExit(main())
