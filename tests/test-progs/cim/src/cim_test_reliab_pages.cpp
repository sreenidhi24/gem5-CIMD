// Places pools in several huge pages and prints how each chosen row's address converts.
// In every pool the first three rows are marked bad.
#include "cim_reliab.h"
#include <cstdio>
using namespace cim_core;

static const size_t R = BYTES_PER_SUBARRAY_ROW;
static const char* FAULTS = "fault_pages.txt";

// same split as gem5's decodePacket() with this configuration
static const unsigned long long ROWS_PER_SUBARRAY = 1024, SUBARRAYS_PER_BANK = 64,
                                BANKS = 16, RANKS = 2;

static void print_row(size_t page, int var, const void* ptr)
{
    const unsigned long long paddr = cim_vtop(ptr);
    unsigned long long n = paddr / R;
    const unsigned long long row = n % ROWS_PER_SUBARRAY;   n /= ROWS_PER_SUBARRAY;
    const unsigned long long sub = n % SUBARRAYS_PER_BANK;  n /= SUBARRAYS_PER_BANK;
    const unsigned long long bank = n % BANKS;              n /= BANKS;
    printf("page %2zu var %d: virtual %p physical 0x%llx -> rank %llu bank %llu subarray %llu row %llu\n",
           page, var, ptr, paddr, n % RANKS, bank, sub, row);
}

int main()
{
    const size_t sizes[3] = {R, R, R};
    void* p[3];

    for (size_t page = 0; page < NR_HUGEPAGES; page++) {
        const bool show = page == 0 || page == 1 || page == 3 || page == 4 || page == 19;
        if (!show) {                                   // fill the page, to reach the next one
            if (!cim_malloc(SUBARRAY_SIZE_BYTES, page)) return 1;
            continue;
        }
        set_fault_file(nullptr);
        char* probe = (char*) cim_malloc_reliab(p, sizes, 3, page, 1);
        if (!probe) return 1;
        FILE* f = fopen(FAULTS, "w");
        for (int i = 0; i < 3; i++)
            fprintf(f, "0x%llx 1.0\n", (unsigned long long) cim_vtop(probe + i * R));
        fclose(f);
        cim_free(probe);

        set_fault_file(FAULTS);
        if (!cim_malloc_reliab(p, sizes, 3, page, 1)) return 1;
        for (int i = 0; i < 3; i++)
            print_row(page, i, p[i]);
        rowor((uint8_t*) p[2], (uint8_t*) p[0], (uint8_t*) p[1], R, 8);
        cim_malloc((NR_ROWS_IN_SUBARRAY - 6) * R, page);   // fill the rest of the page
    }
    remove(FAULTS);
    return 0;
}
