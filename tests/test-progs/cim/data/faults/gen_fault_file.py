#!/usr/bin/env python3
"""Writes MOCK fault data for the CIM rows. The values are made up for testing only.

One line per row: physical_row_address  fault_probability  flip_mask
  fault_probability  chance that a result written to this row gets a fault
  flip_mask          bits to flip in every 64-bit word of the row

random_faults.txt    every CIM row, random values (fixed seed)
targeted_faults.txt  the first three CIM rows always fail; unlisted rows never fail
"""
import os
import random

CIM_BASE = 0x10000000      # huge_page_pool_base in configs/cim/cim.py
HUGE_PAGES = 20            # huge_pages_nr in configs/cim/cim.py
ROW_BYTES = 8192
ROWS_PER_PAGE = 256
SEED = 1

HEADER = "# MOCK DATA\n# physical_row_address fault_probability flip_mask\n"


def write(name, rows):
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), name)
    with open(path, "w") as f:
        f.write(HEADER)
        for paddr, prob, mask in rows:
            f.write(f"0x{paddr:08x} {prob:.4f} 0x{mask:016x}\n")


rng = random.Random(SEED)
write("random_faults.txt",
      [(CIM_BASE + i * ROW_BYTES, rng.uniform(0.0, 0.1), 1 << rng.randrange(64))
       for i in range(HUGE_PAGES * ROWS_PER_PAGE)])
write("targeted_faults.txt",
      [(CIM_BASE + i * ROW_BYTES, 1.0, 0x1) for i in range(3)])
