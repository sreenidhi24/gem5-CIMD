// CIM-FAULT: new file.
// A normal program, as it would be written every day: C = A + B on 1000 numbers,
// with reliable allocation. The faults come only from the fault file given to gem5.
//
//   usage: cim_example_vector_add <fault_file|-> <rf> [noselect]
//   noselect: the allocator does not get the fault file (default placement); the
//   probabilities are still printed from the file
//
//   1. cim_malloc_reliab reserves n * (rf + 1) rows and puts C, A, B on the rows with
//      the lowest fault probability of the fault file ("-" = no fault file)
//   2. fill A and B, then C = A + B inside the memory (rowadd)
//   3. check C against the CPU result and report which elements are wrong
#include "cim_core.h"
#include "cim_reliab.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
using namespace cim_core;

static const size_t N = 1000;

/** probability of the row at physical address `row` (0 if the file does not list it) */
static double row_probability(const char* path, uint64_t row)
{
    FILE* f = fopen(path, "r");
    if (!f) return -1;
    static char line[1 << 16];
    double p = -1;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        char* end;
        if (strtoull(line, &end, 16) == row) { p = strtod(end, nullptr); break; }
    }
    fclose(f);
    return p;
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s <fault_file|-> <rf>\n", argv[0]); return 2; }
    const bool have_file = strcmp(argv[1], "-") != 0;
    int rf = atoi(argv[2]);
    const bool noselect = argc > 3 && !strcmp(argv[3], "noselect");
    if (have_file && !noselect) set_fault_file(argv[1]);

    // 1. allocate C, A and B
    void* ptr[3];
    size_t sizes[3] = {N * sizeof(int32_t), N * sizeof(int32_t), N * sizeof(int32_t)};
    if (!cim_malloc_reliab(ptr, sizes, 3, 0, rf)) { fprintf(stderr, "allocation failed\n"); return 1; }
    int32_t *C = (int32_t*) ptr[0], *A = (int32_t*) ptr[1], *B = (int32_t*) ptr[2];

    if (rf < 0) rf = 0;   // same as cim_malloc_reliab
    printf("rf = %d%s: %d rows reserved for 3 variables\n", rf, noselect ? " (no row selection)" : "", 3 * (rf + 1));
    const char* names[3] = {"C", "A", "B"};
    for (int i = 0; i < 3; i++) {
        const uint64_t phys = cim_vtop(ptr[i]);
        printf("  %s at physical 0x%llx (pool row %llu)", names[i], (unsigned long long) phys,
               (unsigned long long) ((phys - (uint64_t) CIM_BASE_ADDR) / BYTES_PER_SUBARRAY_ROW));
        if (have_file) printf(", fault probability %.4f", row_probability(argv[1], phys));
        printf("\n");
    }

    // 2. compute
    for (size_t i = 0; i < N; i++) { A[i] = (int32_t) i; B[i] = (int32_t) (2 * i + 1); }
    rowadd<int32_t>(C, A, B, N, 32);

    // 3. check
    size_t wrong = 0;
    for (size_t i = 0; i < N; i++) {
        const int32_t expected = A[i] + B[i];
        if (C[i] != expected) {
            if (wrong < 10)
                printf("  C[%zu] = %d, expected %d (differs in bits 0x%x)\n", i, C[i], expected,
                       (unsigned) (C[i] ^ expected));
            wrong++;
        }
    }
    printf("RESULT: %zu of %zu elements are wrong\n", wrong, N);
    return 0;
}
