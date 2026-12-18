#!/usr/bin/env python3
"""CIM-FAULT: new file. Runs every fault-injection test case in gem5 and checks it.

Run from anywhere:  python3 tests/test-progs/cim/run_fault_tests.py [case-name ...]
Full gem5 output of every case: tests/test-progs/cim/fault_test_logs/<case>.log

For each case it checks:
  - the test program's own result ("CHECK PASS": dst == CPU value XOR listed flips,
    padding and sources untouched)
  - the expected number of flipped bits and expected FaultModel messages
  - ADDRESSES: the physical address of every dst row seen by the allocator
    (cim_vtop in the program) must be the one gem5 uses for the operation
    ("rowop ..., dest 0x..." and "dest row 0x...")
"""
import os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "../../.."))
GEM5 = os.path.join(ROOT, "build/X86/gem5.opt")
BIN = "tests/test-progs/cim/bin/cim_test_fault_layout"
F = "tests/test-progs/cim/data/faults/"
LOGS = os.environ.get("FAULT_TEST_LOGS", os.path.join(HERE, "fault_test_logs"))
CPU = os.environ.get("FAULT_TEST_CPU", "")   # e.g. o3 for the out-of-order CPU
OUT = os.environ.get("FAULT_TEST_OUT", "/tmp/fault_test_m5out")

# name, fault file (None = none), program args "op width n skip [mode]", extra gem5 flags,
# expected flips (None = only PASS needed), messages that must appear, messages that must not
T = F + "masks_targeted.txt"
CASES = [
 dict(n="01_no_fault_file",      f=None, a="xor 32 1000 0", flips=0, want=["fault data missing, no fault file given"], addr=False),
 dict(n="02_row_not_in_file",    f=T, a="xor 32 1000 3", flips=0, want=["no data for this row"]),
 dict(n="03_row_with_no_flips",  f=F+"masks_no_fault.txt", a="xor 32 1000 0", flips=0, want=["no fault (mask 0)"]),
 dict(n="04a_first_bit",         f=T, a="xor 32 1000 0", flips=1, want=["fault applied", "element 0 bit 0"]),
 dict(n="04b_last_element_bit",  f=T, a="xor 32 1000 1", flips=1, want=["fault applied", "element 999 bit 31"]),
 dict(n="04c_bit_in_padding",    f=T, a="xor 32 1000 2", flips=0, want=["all outside the written part"]),
 dict(n="05a_element_int8",      f=F+"masks_elements.txt", a="xor 8 1000 0", flips=1, want=["element 5 bit 0"]),
 dict(n="05b_element_int16",     f=F+"masks_elements.txt", a="xor 16 1000 1", flips=1, want=["element 5 bit 3"]),
 dict(n="05c_element_int32",     f=F+"masks_elements.txt", a="xor 32 1000 2", flips=1, want=["element 5 bit 7"]),
 dict(n="06a_all_bits_flipped",  f=F+"masks_full_row.txt", a="xor 32 1000 0", flips=32000, want=["fault applied"]),
 dict(n="06b_every_second_bit",  f=F+"masks_full_row.txt", a="xor 32 1000 1", flips=16000, want=["fault applied"]),
 dict(n="07_length_not_x8",      f=F+"masks_len.txt", a="xor 8 1001 0", flips=2, want=["2 of 3 listed", "(1001 bytes written)"]),
 dict(n="08_exactly_one_row",    f=T, a="xor 8 8192 2", flips=1, want=["element 8191 bit 7", "(8192 bytes written)"]),
 dict(n="09_two_rows",           f=F+"masks_multirow.txt", a="xor 32 3000 0", flips=4, want=["(8192 bytes written)", "(3808 bytes written)", "2 of 3 listed"]),
 dict(n="10_sources_untouched",  f=T, a="xor 32 1000 0", flips=1, want=["sources_changed=0"]),
 dict(n="11_in_place",           f=T, a="xor 32 1000 0 inplace", flips=1, want=["fault applied"]),
 dict(n="12a_op_and",            f=T, a="and 32 1000 0", flips=1, want=["fault applied"]),
 dict(n="12b_op_or",             f=T, a="or 32 1000 0", flips=1, want=["fault applied"]),
 dict(n="12c_op_not",            f=T, a="not 32 1000 0", flips=1, want=["fault applied"]),
 dict(n="12d_op_add",            f=T, a="add 32 1000 0", flips=1, want=["fault applied"]),
 dict(n="14a_random_int32",      f=F+"masks_random.txt", a="xor 32 1000 0", flips=None, want=["FaultModel: dest row"]),
 dict(n="14b_random_int16_row10", f=F+"masks_random.txt", a="xor 16 2000 10", flips=None, want=["FaultModel: dest row"]),
 dict(n="14c_random_int8_full",  f=F+"masks_random.txt", a="xor 8 8192 20", flips=3, want=["fault applied"]),
 dict(n="15_allocator_avoids",   f=T, a="xor 32 1000 0 reliab", flips=0, want=["no data for this row"], poolrow_min=3),
 dict(n="16a_print_words_0",     f=T, a="xor 32 1000 0", flags=["--fault-print-words=0"], flips=1, want=["fault applied"], never=[" word 0 "]),
 dict(n="16b_print_all_words",   f=T, a="xor 32 1000 0", flags=["--fault-print-words=1000"], flips=1, want=["word 499"], never=["more words not shown"]),
 dict(n="17_missing_file",       f=None, a="xor 32 1000 0", flags=["--fault-file=tests/test-progs/cim/data/faults/does_not_exist.txt"], flips=0, want=["cannot open"], addr=False),
]


def run_case(c):
    name = c["n"]
    cmd = [GEM5, "-d", os.path.join(OUT, name), "configs/cim/cim.py"]
    if c["f"]:
        cmd.append("--fault-file=" + c["f"])
    cmd += c.get("flags", [])
    if CPU:
        cmd.append("--cpu=" + CPU)
    prog_file = c["f"] or "-"
    cmd.append('--cmd=%s %s %s' % (BIN, prog_file, c["a"]))
    p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    out = p.stdout + p.stderr
    open(os.path.join(LOGS, name + ".log"), "w").write(out)

    problems, notes = [], []
    if p.returncode != 0:
        problems.append("gem5 exit code %d" % p.returncode)
    if "CHECK PASS" not in out:
        fl = [l for l in out.splitlines() if "CHECK FAIL" in l]
        problems.append("program did not pass: " + (fl[0] if fl else "no CHECK line"))
    m = re.search(r"SUMMARY expected_flips=(\d+) observed_flips=(\d+)", out)
    if m:
        notes.append("flips expected %s observed %s" % (m.group(1), m.group(2)))
        if c["flips"] is not None and int(m.group(2)) != c["flips"]:
            problems.append("expected %d flipped bits, saw %s" % (c["flips"], m.group(2)))
    else:
        problems.append("no SUMMARY line")
    for w in c.get("want", []):
        if w not in out:
            problems.append("missing message: " + w)
    for w in c.get("never", []):
        if w in out:
            problems.append("unexpected text: " + w)

    # addresses: allocator view (cim_vtop) against what gem5 used
    alloc = re.findall(r"ALLOC dst row \d+ virtual \S+ physical (0x[0-9a-f]+) \(pool row (\d+)\)", out)
    alloc_addr = [int(a, 16) for a, _ in alloc]
    if c.get("addr", True):
        used = [int(a, 16) for a in re.findall(r"FaultModel: dest row (0x[0-9a-f]+)", out)]
        op = re.search(r"FaultModel: rowop \d+, dest (0x[0-9a-f]+)", out)
        if not alloc_addr or not op:
            problems.append("addresses not found in the output")
        else:
            if int(op.group(1), 16) != alloc_addr[0]:
                problems.append("address mismatch: allocator %#x, gem5 operation %s" % (alloc_addr[0], op.group(1)))
            if used != alloc_addr:
                problems.append("dst rows: allocator %s, gem5 %s" % ([hex(x) for x in alloc_addr], [hex(x) for x in used]))
            notes.append("dst " + ",".join(hex(x) for x in alloc_addr) + " == gem5 " + ",".join(hex(x) for x in used))
    if "poolrow_min" in c and alloc:
        row = int(alloc[0][1])
        notes.append("allocator put dst on pool row %d" % row)
        if row < c["poolrow_min"]:
            problems.append("dst is on faulty pool row %d" % row)
    return name, problems, notes


def main():
    os.makedirs(LOGS, exist_ok=True)
    os.makedirs(OUT, exist_ok=True)
    want = sys.argv[1:]
    cases = [c for c in CASES if not want or any(w in c["n"] for w in want)]
    with ThreadPoolExecutor(max_workers=4) as ex:
        results = list(ex.map(run_case, cases))
    bad = 0
    for name, problems, notes in results:
        print("%-4s %-26s %s" % ("FAIL" if problems else "PASS", name, "; ".join(notes)))
        for pr in problems:
            print("       problem:", pr)
        bad += bool(problems)

    # repeatability: case 04a must give the same FaultModel lines twice
    if not want or "04a" in " ".join(want):
        c = [x for x in CASES if x["n"] == "04a_first_bit"][0]
        c2 = dict(c, n="18_repeat_of_04a")
        _, pr2, _ = run_case(c2)
        key = lambda f: [l for l in open(os.path.join(LOGS, f + ".log")) if "FaultModel" in l or "FAULT" in l or "CHECK" in l]
        same = key("04a_first_bit") == key("18_repeat_of_04a") and not pr2
        print("%-4s %-26s %s" % ("PASS" if same else "FAIL", "18_repeat_of_04a", "same output twice"))
        bad += (not same)
    print("\n%d case(s) failed" % bad if bad else "\nall cases passed")
    sys.exit(1 if bad else 0)


main()
