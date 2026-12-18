#!/usr/bin/env python3
"""Compares the address conversion printed by cim_test_reliab_pages with gem5's own.
Run from the gem5-CIMD folder.

What this is about:
  * Two different conversions exist:
      1. virtual -> physical address: gem5's page table. It is correct, and row selection
         only needs this one (through cim_vtop()).
      2. physical address -> rank, bank, subarray, row: this script checks this one.
  * "ours" is a copy of gem5's conversion (print_row in cim_test_reliab_pages.cpp). It is
    used only for printing: allocation, row selection and row operations do not use it.
  * "OK" means the copy agrees with gem5, NOT that the conversion is right.
  * Open question about gem5-CIMD's original code (src/mem/dram_interface.cc):
        subarraysPerBank = capacity / (rowsPerSubarray*colsPerSubarray/8);
    This gives the subarrays of the whole memory (64), not of one bank (2), because it is
    not divided by banks and ranks. So every address decodes to rank 0, bank 0. This can
    affect timing, and fault data given by bank or subarray. Results of row operations and
    lookup by physical address are not affected.
"""
import re
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as out:
    run = subprocess.run(
        ["build/X86/gem5.opt", "--debug-flags=RowOp", f"--outdir={out}", "configs/cim/cim.py",
         "--cmd=tests/test-progs/cim/bin/cim_test_reliab_pages"],
        capture_output=True, text=True)
log = run.stdout + run.stderr

# both are stored as address -> (rank, bank, subarray, row)
ours = {a: (ra, ba, su, ro) for a, ra, ba, su, ro in re.findall(
    r"physical (0x[0-9a-f]+) -> rank (\d+) bank (\d+) subarray (\d+) row (\d+)", log)}
gem5 = {a: (ra, ba, su, ro) for a, ra, ba, ro, su in re.findall(
    r"Address: (0x[0-9a-f]+) Rank (\d+) Bank (\d+) Row (\d+) Subarray (\d+)", log)}

if run.returncode or not ours:
    sys.exit("the demo did not run:\n" + log[-2000:])

print("address      ours (rank,bank,sub,row)  gem5 (rank,bank,sub,row)  result")
bad = 0
for addr, mine in sorted(ours.items()):
    theirs = gem5.get(addr)
    same = mine == theirs
    bad += not same
    print(f"{addr}   {','.join(mine):24}  {','.join(theirs) if theirs else 'not seen':24}  "
          f"{'OK' if same else 'DIFFERENT'}")
print(f"{bad} of {len(ours)} rows differ")
sys.exit(bad != 0)
