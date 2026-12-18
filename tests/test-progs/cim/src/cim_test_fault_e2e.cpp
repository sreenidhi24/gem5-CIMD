// CIM-FAULT: new file.
// End-to-end test: reliable allocation (cim_malloc_reliab with reliability factor rf)
// followed by a row operation with the fault model switched on in gem5.
//
//   usage: cim_test_fault_e2e <fault_file> <rf> [trials=16] [noselect|pudim]
//   pudim: use cim_malloc_reliab_pudim() (nb*(rf+1) separate allocations) instead of the pool.
//   (rf = 0 reserves only 3 rows.)  noselect: the allocator is NOT given the
//   fault file, so it uses its default placement (the baseline without row selection);
//   gem5 still injects the faults of the file.
//
// Each trial uses its own subarray label (so its own rows), allocates dst/src1/src2
// of 1000 int32 with cim_malloc_reliab(rf), runs dst = src1 + src2 and compares dst
// with the CPU value. The faults expected in dst are worked out from the same fault
// file. Prints one line per trial and a summary line:
//   E2E rf=<rf> trials=<n> clean=<trials without a flip in dst> mismatches=<n>
// "mismatches" must be 0: it counts trials where the flips seen in dst differ from
// the flips the file lists for the bytes written.
#include "cim_core.h"
#include "cim_reliab.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>
using namespace cim_core;

static const size_t R = BYTES_PER_SUBARRAY_ROW;
static const size_t N = 1000;

struct Row { double p = 0; std::vector<uint32_t> pos; };

static std::unordered_map<uint64_t, Row> read_file(const char* path)
{
    std::unordered_map<uint64_t, Row> rows;
    FILE* f = fopen(path, "r");
    if (!f) { perror(path); exit(1); }
    static char line[1 << 16];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        char* end;
        const uint64_t addr = strtoull(line, &end, 16);
        Row& r = rows[addr];
        r.p = strtod(end, &end);
        for (;;) {
            char* e2;
            unsigned long v = strtoul(end, &e2, 10);
            if (e2 == end) break;
            r.pos.push_back(v);
            end = e2;
        }
    }
    fclose(f);
    return rows;
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s <fault_file> <rf> [trials]\n", argv[0]); return 2; }
    const char* file = argv[1];
    const int rf = atoi(argv[2]);
    const int trials = argc > 3 ? atoi(argv[3]) : 16;

    const bool noselect = argc > 4 && !strcmp(argv[4], "noselect");
    const bool pudim = argc > 4 && !strcmp(argv[4], "pudim");
    if (!noselect) set_fault_file(file);
    auto rows = read_file(file);

    int clean = 0, mismatches = 0, failed_alloc = 0;
    double sum_p = 0;
    for (int t = 0; t < trials; t++) {
        void* ptr[3];
        size_t sizes[3] = {N * 4, N * 4, N * 4};
        void* slots[64];
        void* pool = pudim ? (cim_malloc_reliab_pudim(ptr, sizes, 3, t, rf, slots) ? slots[0] : nullptr)
                           : cim_malloc_reliab(ptr, sizes, 3, t, rf);
        if (!pool) { printf("TRIAL %d allocation failed\n", t); failed_alloc++; continue; }
        uint32_t *dst = (uint32_t*) ptr[0], *a = (uint32_t*) ptr[1], *b = (uint32_t*) ptr[2];

        for (size_t i = 0; i < N; i++) { a[i] = i * 3 + 1; b[i] = i * 5 + 7; }
        memset(dst, 0, R);
        rowadd<uint32_t>(dst, a, b, N, 32);

        // flips the file lists for dst inside the written 4000 bytes
        const uint64_t phys = cim_vtop(dst);
        std::vector<uint32_t> expected;
        for (uint32_t p : rows[phys].pos)
            if (p < N * 32) expected.push_back(p);
        std::vector<uint32_t> seen;
        for (size_t i = 0; i < N; i++) {
            const uint32_t diff = dst[i] ^ (a[i] + b[i]);
            for (int bit = 0; bit < 32; bit++)
                if ((diff >> bit) & 1) seen.push_back(i * 32 + bit);
        }
        std::vector<uint32_t> exp_sorted = expected;
        std::sort(exp_sorted.begin(), exp_sorted.end());
        const bool same = (seen == exp_sorted);
        mismatches += !same;
        clean += seen.empty();
        sum_p += rows[phys].p;
        printf("TRIAL %2d label %2d  dst 0x%llx p=%.4f  src1 0x%llx  src2 0x%llx  flips expected %zu seen %zu  %s%s\n",
               t, t, (unsigned long long) phys, rows[phys].p,
               (unsigned long long) cim_vtop(a), (unsigned long long) cim_vtop(b),
               expected.size(), seen.size(), seen.empty() ? "CLEAN" : "CORRUPTED",
               same ? "" : "  MISMATCH");
    }
    const int done = trials - failed_alloc;
    printf("E2E rf=%d select=%d trials=%d clean=%d mismatches=%d failed_alloc=%d mean_dst_probability=%.4f pudim=%d\n",
           rf, !noselect, trials, clean, mismatches, failed_alloc, done ? sum_p / done : 0.0, (int) pudim);
    return mismatches || failed_alloc;
}
