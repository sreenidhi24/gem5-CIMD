#pragma once
#include "cim_core.h"

// NOTE: the allocator's "subarray" is smaller than the simulator's, by design.
//   cim_core.h : one region = one 2 MiB huge page = 256 rows of 8 KiB, which lies
//                entirely inside one DRAM subarray (NR_ROWS_IN_SUBARRAY)
//   simulator  : one subarray = rows_per_subarray = 1024 rows = 4 huge pages
// So a pool is limited to 256 rows, and row numbers differ: row 3 of the second huge
// page is row 259 of the simulator's subarray.

namespace cim_core {

/**
 * Reliability-aware `cim_malloc()`: reserves `nb * (rf + 1)` slots in one
 * subarray and gives each of the `nb` variables one of them.
 *
 * @param ptrs out: `nb` pointers, one per variable
 * @param sizes `nb` sizes in BYTES
 * @param rf reliability factor; rf = 0 reserves exactly `nb` slots (no spare rows, so no
 *        choice), negative values are treated as 0   // CIM-FAULT: modified (was: below 1 treated as 1)
 * @return the reserved pool, or nullptr if it does not fit. Release it (and with
 *         it all of `ptrs`) using `cim_free(pool)`; do not free `ptrs` one by one.
 */
void* cim_malloc_reliab(void** ptrs, const size_t* sizes, size_t nb, size_t subarray_label, int rf);

// CIM-FAULT: added. PUDIM-style variant of cim_malloc_reliab(): nb*(rf+1) separate
// cim_malloc() slots (slot i has the size of variable i % nb). The first nb*rf are spares,
// the last nb are the default placement. Variables go to the slots with the lowest summed
// fault probability; the other slots stay reserved until cim_free_reliab_pudim().
// `slots` must have room for cim_reliab_slot_count(nb, rf) entries. Returns false (and frees
// everything) if a slot cannot be allocated. rf < 0 counts as 0.
size_t cim_reliab_slot_count(size_t nb, int rf);
bool cim_malloc_reliab_pudim(void** ptrs, const size_t* sizes, size_t nb, size_t subarray_label,
                             int rf, void** slots);
void cim_free_reliab_pudim(void** slots, size_t count);

/**
 * Sets the fault file used by `cim_malloc_reliab()`. Each line holds a physical row
 * address and its fault probability; rows that are not listed never fail.
 * Without a file, the variables get the first slots of the pool.
 * The file is read once; call this again if its contents have changed.
 */
void set_fault_file(const char* path);

/** @return the physical address behind `ptr`, or UINT64_MAX if it is not mapped */
uint64_t cim_vtop(const void* ptr);

} // namespace cim_core
