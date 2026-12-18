#!/usr/bin/env python3
"""Writes MOCK fault files with a full-row mask given as bit positions.
(CIM-FAULT: new file; gen_fault_file.py is left unchanged.)

One line per row:  physical_row_address  fault_probability  [bit_position ...]
  fault_probability  only used by the allocator (cim_reliab.cpp) to choose rows
  bit_position       decimal, 0 .. 65535 = bit inside the 8 KiB row
                     (byte = position // 8, bit in byte = position % 8)
                     the fault model flips exactly these bits (XOR)
  no positions       row is listed but has no fault (mask 0)
  row not listed     no data for this row

Files written (all MOCK DATA):
  masks_random.txt     every CIM row, random probability, 3 random bit positions
  masks_targeted.txt   rows 0-2 always fail: first bit, last bit of 1000 int32, last bit of the row
  masks_no_fault.txt   rows 0-2 listed with no positions (the "no fault" case)
  masks_full_row.txt   row 0 has every bit flipped, row 1 every second bit
  masks_len.txt        row 0: bits 0, 8007 (last bit of 1001 bytes) and 8008 (just outside)
  masks_multirow.txt   rows 0 and 1, for an array of 3000 int32 (2 rows)
  masks_complete.txt   ALL 5120 CIM rows; the number of flipped bits grows with the row's
                       probability (flips = int(probability * 50), random positions in the
                       row), so rows the allocator rates as safe really have few or no flips
  masks_elements.txt   element 5 of an int8 array (row 0, bit 0), an int16 array
                       (row 1, bit 3) and an int32 array (row 2, bit 7)
"""
import os
import random

CIM_BASE = 0x10000000
HUGE_PAGES = 20
ROW_BYTES = 8192
ROW_BITS = ROW_BYTES * 8
ROWS_PER_PAGE = 256
SEED = 1

HEADER = ("# MOCK DATA\n"
          "# physical_row_address fault_probability [bit_position ...]\n")


def row_addr(i):
    return CIM_BASE + i * ROW_BYTES


def write(name, rows):
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), name)
    with open(path, "w") as f:
        f.write(HEADER)
        for paddr, prob, positions in rows:
            f.write(f"0x{paddr:08x} {prob:.4f}")
            for p in sorted(positions):
                assert 0 <= p < ROW_BITS
                f.write(f" {p}")
            f.write("\n")


rng = random.Random(SEED)
write("masks_random.txt",
      [(row_addr(i), rng.uniform(0.0, 0.1), rng.sample(range(ROW_BITS), 3))
       for i in range(HUGE_PAGES * ROWS_PER_PAGE)])
write("masks_targeted.txt",
      [(row_addr(0), 1.0, [0]),
       (row_addr(1), 1.0, [1000 * 32 - 1]),
       (row_addr(2), 1.0, [ROW_BITS - 1])])
write("masks_no_fault.txt",
      [(row_addr(i), 0.0, []) for i in range(3)])
write("masks_full_row.txt",
      [(row_addr(0), 1.0, range(ROW_BITS)),
       (row_addr(1), 1.0, range(0, ROW_BITS, 2))])
# position = element * width + bit inside the element
write("masks_elements.txt",
      [(row_addr(0), 1.0, [5 * 8 + 0]),     # int8  element 5, bit 0 -> 40
       (row_addr(1), 1.0, [5 * 16 + 3]),    # int16 element 5, bit 3 -> 83
       (row_addr(2), 1.0, [5 * 32 + 7])])   # int32 element 5, bit 7 -> 167

# 1001 int8 elements: bit 8007 is the last written bit, 8008 is in the padding
write("masks_len.txt", [(row_addr(0), 1.0, [0, 8007, 8008])])
# 3000 int32 = 12000 bytes: row 0 is full, row 1 has 3808 bytes = 30464 bits;
# position 31999 of row 1 is therefore outside the written part
write("masks_multirow.txt",
      [(row_addr(0), 1.0, [5, 65535]),
       (row_addr(1), 1.0, [7, 100, 31999])])

# complete file for the end-to-end tests: probability and flips agree
rng2 = random.Random(SEED + 1)
rows = []
for i in range(HUGE_PAGES * ROWS_PER_PAGE):
    prob = rng2.uniform(0.0, 0.1)
    rows.append((row_addr(i), prob, rng2.sample(range(ROW_BITS), int(prob * 50))))
write("masks_complete.txt", rows)
