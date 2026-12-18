"""Synthetic listing checks for the standalone command."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


CHECKER = Path(__file__).resolve().parents[1] / "tools" / "hookcheck.py"
SPAN = "100: 11 22 33 44 55  mov d0,d1\n"


class HookCheckTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.path = Path(directory.name) / "sample.txt"

    def check(self, listing, status, *sites):
        if listing is not None:
            self.path.write_text(listing, encoding="ascii")
        args = [sys.executable, str(CHECKER), str(self.path)]
        for site in sites:
            args.extend(["--site", site])
        result = subprocess.run(args, capture_output=True, text=True)
        self.assertNotIn("Traceback", result.stderr)
        self.assertNotIn("can't open file", result.stderr)
        self.assertNotIn("11 22", result.stdout + result.stderr)
        self.assertEqual(result.returncode, status, result.stdout + result.stderr)
        if status == 2:
            self.assertTrue(result.stderr or "Incomplete" in result.stdout)
            if len(sites) == 1:
                self.assertNotIn("No finding", result.stdout)
        return result.stdout

    def test_layouts(self):
        for listing in (SPAN, "  100:\t11 22 33 44 55 \tmov\td0,d1\n"):
            with self.subTest(listing=listing):
                report = self.check(listing, 0, "100")
                self.assertIn("No finding in supplied listing", report)
                self.assertIn("5/5", report)

    def test_split_instruction(self):
        report = self.check("100: 11 22 33  mov d0,d1\n103: 44 55\n", 0, "100")
        self.assertIn("1 instruction", report)

    def test_bad_records(self):
        for row in ("garbage", "200: zz zz  nop", "200: 11  nop\x00",
                    "200: 11  bra", "200: 11  bra unknown", "200: 11  ???",
                    "200: 11  mov", "200: 11 22", "104: 11  nop",
                    "100: 11  nop", "ffffffff: 11 22  nop"):
            with self.subTest(row=row):
                self.check(SPAN + row, 2, "100")

    def test_missing_evidence(self):
        for listing in (None, "", " \n", "100: 11 22\n102: 33 44 55  nop",
                        "100: 11  nop\n102: 22 33 44  nop",
                        "100: 11 22 33 44  nop", "ff: 11 22 33 44 55 66  nop",
                        "100: 11 22 33 44 55 66  mov d0,d1"):
            with self.subTest(listing=listing):
                self.check(listing, 2, "100")

    def test_declarations(self):
        for sites in ((), ("xyz",), ("fffffffc",), ("100", "0x0100"),
                      ("100", "104")):
            with self.subTest(sites=sites):
                self.check(SPAN, 2, *sites)

    def test_direct_targets(self):
        for target, status in (("100", 0), ("101", 1), ("0x104", 1), ("105", 0)):
            with self.subTest(target=target):
                row = "200:\taa bb \tbeq\t" + target + " <sample>\n"
                report = self.check(SPAN + row, status, "100")
                self.assertNotIn("sample", report)
                if status:
                    self.assertIn("Conflict", report)
                    self.assertIn("0x200", report)

    def test_review_only(self):
        report = self.check("100: 11 22  bra 300\n102: 33 44 55  mov d0,d1", 3, "100")
        self.assertIn("Review", report)

    def test_loop_and_return_reviews(self):
        for assembly in ("setlb", "lra", "leq", "lne", "lgt", "lcs", "rets",
                         "ret [d2,d3],8", "retf\t[], 0", "retf", "rti"):
            with self.subTest(assembly=assembly):
                listing = "100: 11 22  " + assembly + "\n102: 33 44 55  mov d0,d1"
                report = self.check(listing, 3, "100")
                self.assertIn("Review", report)
                self.assertIn(assembly.split()[0], report)
                self.assertNotIn("[", report)

    def test_headers_and_whitespace(self):
        header = ("\n  sample.o:   file format elf32-mn10300\n\n"
                  "Disassembly of section .text:\n\n00000100 <sample+0x4>:\n")
        report = self.check(header + "\t100:  11\t22  33 44 55 \t mov\td0,  d1  \n",
                            0, "100")
        self.assertIn("No finding", report)
        self.assertNotIn("sample", report)
        self.check(header, 2, "100")
        self.check("demo.bin: file format binary\n" + SPAN, 0, "100")

    def test_malformed_headers(self):
        for line in ("200: file format binary", "200 <sample>: aa bb",
                     "Disassembly of section :", "sample.o: file format binary"):
            with self.subTest(line=line):
                self.check(SPAN + line, 2, "100")
        self.check("200: file format binary\n" + SPAN, 2, "100")
        self.check(SPAN + "105 <sample>:\n105: aa bb\n", 2, "100")

    def test_unknown_assembly(self):
        for assembly in ("unknownsecret", "setlb d0", "lunknown", "ret [d2],", "ret [,],4"):
            with self.subTest(assembly=assembly):
                report = self.check(SPAN + "\n200: aa  " + assembly, 2, "100")
                self.assertIn("assembly at line 3", report)
                self.assertNotIn(assembly, report)

    def test_cli(self):
        for args, status in (([], 2), (["--unknown"], 2), (["--help"], 0)):
            result = subprocess.run([sys.executable, str(CHECKER)] + args,
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, status)
            if status:
                self.assertIn("usage:", result.stderr)
            else:
                for text in ("Review alone exits 3", "2  Incomplete or invalid input",
                             "1  Conflict", "3  Manual Review", "0  No finding in supplied text",
                             "cannot establish safety or confer approval"):
                    self.assertIn(text, result.stdout)

    def test_adjacent_sites(self):
        listing = SPAN + "105: 11 22 33 44 55  jmp 105\n"
        report = self.check(listing, 3, "105", "100")
        first, second = report.splitlines()
        self.assertIn("No finding", first)
        self.assertIn("Review", second)

    def test_review_priority_across_sites(self):
        listing = (SPAN + "200: aa bb cc dd ee  setlb\n"
                   "300: aa  nop\n400: aa  bra 101\n")
        for sites, status, findings in (
                (("100", "200"), 1, ("Conflict", "Review")),
                (("200", "300"), 2, ("Review", "Incomplete")),
                (("100", "200", "300"), 2, ("Conflict", "Review", "Incomplete"))):
            with self.subTest(sites=sites):
                report = self.check(listing, status, *sites)
                self.assertEqual(report, self.check(listing, status, *reversed(sites)))
                lines = report.splitlines()
                self.assertEqual(len(lines), len(sites))
                for line, site, finding in zip(lines, sites, findings):
                    self.assertTrue(line.startswith(f"0x{site} | "))
                    self.assertIn(finding, line)

    def test_review_priority_within_site(self):
        start = "100: aa  setlb\n"
        review = "Review: displaced control flow (setlb) at 0x100"
        report = self.check(start, 2, "100")
        self.assertEqual(report, "0x100 | 1/5 bytes, 1 instruction | "
                         f"Incomplete: missing instruction at 0x101 | {review}\n")
        report = self.check(start + "101: bb cc dd ee  nop\n200: aa  bra 102", 1, "100")
        self.assertEqual(report, "0x100 | 5/5 bytes, 2 instructions | "
                         f"Conflict: direct reference 0x200 -> 0x102 | {review}\n")

    def test_sorted_mixed_results(self):
        listing = SPAN + "300: 11 22  call 102,[d2],4\n200: 11  nop\n"
        report = self.check(listing, 2, "200", "100")
        self.assertEqual(report, self.check(listing, 2, "100", "200"))
        first, second = report.splitlines()
        self.assertIn("Conflict", first)
        self.assertIn("Incomplete", second)
        self.assertIn("1/5", second)

    def test_separate_blocks(self):
        for header in ("Disassembly of section .data:", "102 <private>:",
                       "other.o: file format binary"):
            with self.subTest(header=header):
                listing = "100: aa bb  nop\n" + header + "\n102: cc dd ee  nop\n"
                report = self.check(listing, 2, "100")
                self.assertNotIn("5/5", report)
                self.assertNotIn("private", report)
                self.assertIn("line 2", report)
        listing = ("Disassembly of section .text:\n" + SPAN +
                   "Disassembly of section .other:\n200: aa  bra 102\n")
        self.assertIn("Conflict", self.check(listing, 1, "100"))

    def test_preambles(self):
        header = "mock objects/sample.o: file format elf32-mn10300\n"
        self.check(header + SPAN, 0, "100")
        for prefix in ("a.o: file format binary\na.o: file format binary\n",
                       "Disassembly of section .text:\na.o: file format binary\n",
                       "100: 00: file format binary\n"):
            with self.subTest(prefix=prefix):
                self.check(prefix + SPAN, 2, "100")

    def test_lines_and_redaction(self):
        for raw in (b"104: aa  nop", b"200: aa  nop\xff", b"200: aa  nop\x00",
                    b"...", b"200: aa  private", b"200: aa  .byte 0x11"):
            with self.subTest(raw=raw):
                self.path.write_bytes(SPAN.encode("ascii") + b"\n" + raw)
                report = self.check(None, 2, "100")
                self.assertIn("line 3", report)
                self.assertNotIn("private", report)
        result = subprocess.run([sys.executable, str(CHECKER), str(self.path),
                                 "--site", "100", "--private-option"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 2)
        self.assertNotIn("private", result.stdout + result.stderr)

    def test_operand_errors(self):
        for assembly in ("mov (4,a0,d0", "mov (4,,a0),d0", "mov d0,(a1,)",
                         "mov d0,d1,d2", "mov d0,private", "mov d0,()",
                         "mov d0,((a1))", "add 0x,d1", "cmp d0,d1)",
                         "mov d0,(4,a1)junk", "ret [private],4", "jmp (a0,4)",
                         "movb d0", "inc d0,d1", "private d0,d1"):
            with self.subTest(assembly=assembly):
                report = self.check(SPAN + "200: aa  " + assembly, 2, "100")
                self.assertIn("line 2", report)
                self.assertNotIn("private", report)

    def test_reference_order(self):
        listing = SPAN + "300: aa  bra 101\n200: bb  bra 104\n400: cc  bra 101\n"
        report = self.check(listing, 1, "100")
        self.assertEqual(report.count("Conflict"), 3)
        self.assertLess(report.index("0x200"), report.index("0x300"))
        self.assertLess(report.index("0x300"), report.index("0x400"))

    def test_integer_and_memory(self):
        operations = ("mov (12,a0),d0", "mov d1,(-4, sp)", "mov (d0,a1),d2",
                      "movbu (a0),d1", "movhu (0x1200),d0", "movb d0,(a2)",
                      "movh d1,(2,a1)", "movm [d2,d3,a2,a3],(sp)",
                      "movm (sp),[d2,d3,a2,a3]", "add -16,sp", "sub d0,d1",
                      "cmp 0,d2", "inc a0", "and 0xff,d0", "or d0,d1",
                      "xor d1,d2", "asl 2,d1", "lsr d0,d1", "extbu d2",
                      "mov r0,r1", "add r0,r1,r2")
        self.check_operations(operations)

    def test_indirect_and_system_reviews(self):
        for assembly in ("jmp (a1)", "calls (a3)", "trap", "rtm", "syscall 2"):
            with self.subTest(assembly=assembly):
                listing = "100: aa bb  " + assembly + "\n102: cc dd ee  nop"
                report = self.check(listing, 3, "100")
                self.assertIn("Review", report)
                self.assertNotIn("Conflict", report)
                self.assertNotIn("(a", report)

    def test_bits_and_lists(self):
        listing = ("100: 10 20  bset d0,(a1)\n102: 30 40 50  btst 3,(5,a0)\n"
                   "200: 60  movm [d3,other,exreg1],(usp)\n201: 70  movhu (r3+),r4\n"
                   "202: 80  bclr 2,(0x4321)\n203: 90  call 103 <private>,[a2,other],8")
        report = self.check(listing, 1, "100")
        self.assertIn("Conflict", report)
        self.assertNotIn("private", report)
        for args in ("[d2,,a2],(sp)", "(sp),[unknown]", "[d2],(sp),d1"):
            with self.subTest(args=args):
                self.check(SPAN + "200: aa  movm " + args, 2, "100")

    def test_header_lookalikes(self):
        for name in ("000000100", "0x100 ", "100 <private>", "100\t"):
            with self.subTest(name=name):
                report = self.check(name + ": file format binary\n" + SPAN, 2, "100")
                self.assertIn("line 1", report)

    def test_incomplete_with_findings(self):
        listing = ("100: aa  setlb\n101: bb cc dd ee ff  nop\n"
                   "200: aa  bra 102\n")
        report = self.check(listing, 2, "100")
        for text in ("1/5", "Review", "Conflict", "Incomplete", "line 2"):
            self.assertIn(text, report)

    def test_invalid_frame_and_system_numbers(self):
        for assembly in ("ret [d2],bad", "call 200,[],abc", "syscall dead"):
            with self.subTest(assembly=assembly):
                self.check(SPAN + "200: aa  " + assembly, 2, "100")

    def test_am33_integer(self):
        operations = ("mcst9 r3", "mcst48 d2", "getchx d1", "getclx d0",
                      "mac -3,r4", "macbu d2,r1", "machu 12,r3", "dmachu r2,a3",
                      "dmulhu 19,r1", "sat16 r1,r0", "swap d0,d1", "swaph r3,a2",
                      "swhw r1,a3", "bsch d0,r3", "mcste 1,r0", "mul d1,r3,r4,d2",
                      "mulu r2,d0,d1,a3", "mov (r1+,8),d3")
        self.check_operations(operations)
        for op in ("udf00 d0,d1", "macunknown r0,r1", "swap 4,d2", "mul r0,r1,r2",
                   "mulu r0,r1,2,r3", "getclx 3"):
            with self.subTest(op=op):
                self.check(SPAN + "200: aa  " + op, 2, "100")

    def check_operations(self, operations):
        rows = "".join(f"{i:x}: aa  {op}\n" for i, op in enumerate(operations, 0x200))
        self.assertIn("No finding", self.check(SPAN + rows, 0, "100"))

    def test_combined_operations(self):
        self.check_operations(("add_mov 2,r0,3,r1", "sub_asr d1,r3,r2,a1",
                               "dmach_cmp r1,d3,2,d0", "sat16_cmp a0,r0,d2,r5"))
        for op in ("mov_lne", "mov_lra"):
            listing = f"100: aa bb cc dd ee  {op} (r3+,8),d2"
            report = self.check(listing, 3, "100")
            self.assertIn("Review", report)
            self.assertIn(op, report)
        for op in ("add_jmp r0,r1,r2,r3", "mov_lbad (r3+,4),d0", "mov_leq r3,d0",
                   "add_add r1,r2,r3", "sat16_add 3,r1,r2,r3", "add_add_add d0,d1,d2,d3"):
            with self.subTest(op=op):
                self.check(SPAN + "200: aa  " + op, 2, "100")

    def test_floating_forms(self):
        self.check_operations(("dcpf (d2,a0)", "btst 2,(abc <private>)",
                               "fmov (r4+,8),fd2", "fmov fs31,(d3,a0)", "fmov fpcr,r3",
                               "fmov -8,fpcr", "fmov r7,fs0", "fmov fs4,fs5",
                               "fadd fs2,fs4", "fsub -3,fs0,fs1", "fdiv fd30,fd4,fd8",
                               "fmadd fs0,fs2,fs4,fs6", "fcmp 5,fs2", "fsqrt fd16",
                               "fneg fs0,fs7", "ftoi fs6,fs2", "ftod fs7,fd6",
                               "dtof fd4,fs31"))
        for op in ("fmov fs32,fs0", "fmov fd3,fd2", "ftod fd0,fs2", "fadd fs1,fd2",
                   "fsub fd4,fd2,fs6", "fmov (r1),fpcr", "fmadd fs0,fs1,fs2",
                   "fcmp fd0", "funknown fs1,fs2", "fbxyz 103", "fluo 104"):
            with self.subTest(op=op):
                self.check(SPAN + "200: aa  " + op, 2, "100")

    def test_floating_control(self):
        listing = ("100: aa bb  fluo\n102: cc dd ee  fbule 300 <private>\n"
                   "200: aa  fbleg 104 <private>\n201: bb  bclr 1,(103 <private>)")
        report = self.check(listing, 1, "100")
        self.assertEqual(report.count("Review"), 2)
        self.assertEqual(report.count("Conflict"), 1)
        self.assertIn("0x200 -> 0x104", report)
        self.assertNotIn("private", report)
