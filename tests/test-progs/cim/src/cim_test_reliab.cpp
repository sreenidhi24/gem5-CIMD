#include "cim_reliab.h"
#include <cstdio>
#include <cstring>
using namespace cim_core;

int main(int argc, char** argv) {
    if (argc > 1) set_fault_file(argv[1]);   // no argument: no fault file

    const size_t R = BYTES_PER_SUBARRAY_ROW;   // one DRAM row = 8192 bytes
    const int rf = 1;                          // reliability factor
    size_t sizes[3] = {R, R, R};
    char* base = (char*) CIM_BASE_ADDR;        // row 0

    void* p[3];
    void* pool = cim_malloc_reliab(p, sizes, 3, 0, rf);
    if (!pool) return 1;
    for (int i = 0; i < 3; i++)
        printf("variable %d got row %zu: virtual %p -> physical 0x%llx\n",
               i, (size_t) (((char*) p[i] - base) / R), p[i], (unsigned long long) cim_vtop(p[i]));

    // the next normal allocation shows how many rows are reserved
    void* next = cim_malloc(R, 0);
    printf("reserved rows: %zu\n", (size_t) (((char*) next - (char*) pool) / R));

    // virtual and physical address of every reserved row
    for (int i = 0; i < 3 * (rf + 1); i++) {
        const char* row = (const char*) pool + i * R;
        printf("reserved row %d: virtual %p -> physical 0x%llx\n",
               i, (const void*) row, (unsigned long long) cim_vtop(row));
    }

    // check that the rows work for a row operation
    uint8_t *a = (uint8_t*) p[0], *b = (uint8_t*) p[1], *d = (uint8_t*) p[2];
    memset(a, 0x0F, R);
    memset(b, 0x30, R);
    rowor(d, a, b, R, 8);
    int wrong = 0;
    for (size_t i = 0; i < R; i++) wrong += d[i] != 0x3F;
    printf("rowor wrong bytes: %d\n", wrong);

    cim_free(next);
    cim_free(pool);
    return wrong != 0;
}
