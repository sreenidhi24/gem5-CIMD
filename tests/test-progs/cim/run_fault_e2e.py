#!/usr/bin/env python3
"""CIM-FAULT: new file. End-to-end runs: reliable allocation + fault injection in gem5.

  python3 tests/test-progs/cim/run_fault_e2e.py

1. cim_test_fault_e2e  for rf = 0, 1, 2, 3: 16 trials each (16 different subarrays) on the
   complete fault file masks_complete.txt. Prints how many trials leave dst without a flip,
   and the mean fault probability of the row dst was placed on.
2. cim_example_vector_add: a normal program (C = A + B), with the complete fault file for
   rf = 0, 1, 2, and once without a fault file.
Full gem5 output: tests/test-progs/cim/fault_test_logs/e2e_*.log
"""
import os, re, subprocess
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "../../.."))
GEM5 = os.path.join(ROOT, "build/X86/gem5.opt")
BIN = "tests/test-progs/cim/bin/"
FILE = "tests/test-progs/cim/data/faults/masks_complete.txt"
LOGS = os.path.join(HERE, "fault_test_logs")
OUT = os.environ.get("FAULT_TEST_OUT", "/tmp/fault_test_m5out")

# rf = 0 reserves exactly 3 rows (no choice); "noselect" = allocator without the fault file
JOBS = [("e2e_noselect", "cim_test_fault_e2e %s 1 16 noselect" % FILE, FILE)]
JOBS += [("e2e_rf%d" % rf, "cim_test_fault_e2e %s %d 16" % (FILE, rf), FILE) for rf in (0, 1, 2, 3)]
JOBS += [("e2e_pudim_rf%d" % rf, "cim_test_fault_e2e %s %d 16 pudim" % (FILE, rf), FILE) for rf in (0, 1, 2, 3)]
JOBS += [("e2e_example_noselect", "cim_example_vector_add %s 1 noselect" % FILE, FILE)]
JOBS += [("e2e_example_rf%d" % rf, "cim_example_vector_add %s %d" % (FILE, rf), FILE) for rf in (0, 1, 2)]
JOBS += [("e2e_example_no_file", "cim_example_vector_add - 1", None)]


def run(job):
    name, prog, fault = job
    cmd = [GEM5, "-d", os.path.join(OUT, name), "configs/cim/cim.py"]
    if fault:
        cmd += ["--fault-file=" + fault, "--fault-print-words=0"]
    cmd.append("--cmd=" + BIN + prog)
    p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    out = p.stdout + p.stderr
    open(os.path.join(LOGS, name + ".log"), "w").write(out)
    return name, p.returncode, out


def main():
    os.makedirs(LOGS, exist_ok=True)
    os.makedirs(OUT, exist_ok=True)
    with ThreadPoolExecutor(max_workers=4) as ex:
        res = {n: (rc, o) for n, rc, o in ex.map(run, JOBS)}

    print("== End to end: 16 trials per rf, 3 variables of 1000 int32, complete fault file ==")
    print("setting   rows reserved  trials clean (no flip in dst)  mean fault probability of dst row  mismatches")
    for key, label in [("noselect", "none"), ("rf0", "0"), ("rf1", "1"), ("rf2", "2"), ("rf3", "3"),
                       ("pudim_rf0", "0 pudim"), ("pudim_rf1", "1 pudim"), ("pudim_rf2", "2 pudim"), ("pudim_rf3", "3 pudim")]:
        rc, out = res["e2e_" + key]
        m = re.search(r"E2E rf=(\d+) select=(\d) trials=(\d+) clean=(\d+) mismatches=(\d+) failed_alloc=(\d+) mean_dst_probability=([\d.]+)", out)
        if rc or not m:
            print("%-9s FAILED (exit %d) see fault_test_logs/e2e_%s.log" % (label, rc, key))
            continue
        print("%-9s %-14s %2s of %-2s                       %-35s %s" % (
            "no select" if key == "noselect" else "rf " + label,
            3 * (int(m.group(1)) + 1), m.group(4), m.group(3), m.group(7), m.group(5)))

    print("\n== One normal program: C = A + B ==")
    for name in ["e2e_example_noselect", "e2e_example_rf0", "e2e_example_rf1", "e2e_example_rf2", "e2e_example_no_file"]:
        rc, out = res[name]
        print("--", name, "(exit %d)" % rc)
        for l in out.splitlines():
            if re.match(r"(rf = |  [CAB] at|  C\[|RESULT)", l):
                print("  ", l.strip())
        # address check: allocator's address of C against the one gem5 used
        c = re.search(r"  C at physical (0x[0-9a-f]+)", out)
        g = re.search(r"FaultModel: rowop \d+, dest (0x[0-9a-f]+)", out)
        if c and g:
            print("   address check: allocator %s, gem5 %s -> %s" % (c.group(1), g.group(1), "OK" if c.group(1) == g.group(1) else "MISMATCH"))


main()
