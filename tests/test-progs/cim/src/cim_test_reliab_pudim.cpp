// Self-checking tests of cim_malloc_reliab_pudim() (PUDIM-style reservation).
// Each case: allocate once without a fault file (to learn where the slots are), write a fault
// file for those rows, free, allocate again with the file, and compare the chosen rows.
#include "cim_reliab.h"
#include <cstdio>
#include <cstring>
#include <vector>
using namespace cim_core;

static const size_t R = BYTES_PER_SUBARRAY_ROW;
static const char* FAULTS = "fault_case_pudim.txt";
static int failed = 0;
static int total = 0;

static void report(const char* name, bool ok)
{
    total++;
    failed += !ok;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
}

/** probability[i] belongs to row i counted from `base` */
static void write_faults(const void* base, const std::vector<double>& probability)
{
    FILE* f = fopen(FAULTS, "w");
    for (size_t i = 0; i < probability.size(); i++)
        fprintf(f, "0x%llx %f\n",
                (unsigned long long) cim_vtop((const char*) base + i * R), probability[i]);
    fclose(f);
}

static bool rowor_works(void* const* p)
{
    uint8_t *a = (uint8_t*) p[0], *b = (uint8_t*) p[1], *d = (uint8_t*) p[2];
    memset(a, 0x0F, R);
    memset(b, 0x30, R);
    memset(d, 0, R);
    rowor(d, a, b, R, 8);
    for (size_t i = 0; i < R; i++)
        if (d[i] != 0x3F || a[i] != 0x0F || b[i] != 0x30)
            return false;
    return true;
}

/**
 * @param rows     sizes of the variables, in rows
 * @param prob     fault probability of each row of the reserved block (slot order)
 * @param expected first row of each variable, counted from the start of the block
 */
static void check(const char* name, const std::vector<size_t>& rows, int rf,
                  const std::vector<double>& prob, const std::vector<size_t>& expected)
{
    const size_t nb = rows.size();
    std::vector<size_t> sizes(nb);
    for (size_t i = 0; i < nb; i++)
        sizes[i] = rows[i] * R;
    std::vector<void*> ptrs(nb), slots(cim_reliab_slot_count(nb, rf));

    set_fault_file("");
    if (!cim_malloc_reliab_pudim(ptrs.data(), sizes.data(), nb, 0, rf, slots.data())) {
        report(name, false);
        return;
    }
    char* base = (char*) slots[0];
    bool contiguous = true;
    size_t at = 0;
    for (size_t i = 0; i < slots.size(); i++) {
        contiguous &= (char*) slots[i] == base + at * R;
        at += rows[i % nb];
    }
    write_faults(base, prob);
    cim_free_reliab_pudim(slots.data(), slots.size());

    set_fault_file(FAULTS);
    bool ok = contiguous &&
        cim_malloc_reliab_pudim(ptrs.data(), sizes.data(), nb, 0, rf, slots.data());
    std::vector<size_t> got;
    for (size_t j = 0; ok && j < nb; j++)
        got.push_back(((char*) ptrs[j] - base) / R);
    ok = ok && got == expected;
    if (ok && nb >= 3 && rows[0] == 1 && rows[1] == 1 && rows[2] == 1)
        ok = rowor_works(ptrs.data());
    if (!ok) {
        printf("   got:");
        for (size_t v : got)
            printf(" %zu", v);
        printf("  contiguous=%d\n", (int) contiguous);
    }
    if (contiguous)
        cim_free_reliab_pudim(slots.data(), slots.size());
    report(name, ok);
}

int main()
{
    const std::vector<size_t> three = {1, 1, 1};
    check("no row listed -> default (last nb slots)", three, 1, {}, {3, 4, 5});
    check("first three bad -> default", three, 1, {1, 1, 1, 0, 0, 0}, {3, 4, 5});
    check("last three bad -> spares", three, 1, {0, 0, 0, 1, 1, 1}, {0, 1, 2});
    check("best row first", three, 1, {.6, .5, .4, .3, .2, .1}, {5, 4, 3});
    check("every second row bad", three, 1, {1, 0, 1, 0, 1, 0}, {3, 5, 1});
    check("rf=2, good rows only 0-2", three, 2, {0, 0, 0, 1, 1, 1, 1, 1, 1}, {0, 1, 2});
    check("rf=0 reorders the three rows", three, 0, {.3, .2, .1}, {2, 1, 0});
    check("rf<0 counts as 0", three, -1, {.3, .2, .1}, {2, 1, 0});
    check("sizes {2,1} rows, rf=1", {2, 1}, 1, {0, 0, 1, 1, 1, 1}, {0, 5});
    check("ties keep the default", three, 1, {.5, .5, .5, .5, .5, .5}, {3, 4, 5});

    // missing fault file -> defaults
    {
        size_t sz[3] = {R, R, R};
        void *p[3], *s[6];
        set_fault_file("/nonexistent/faults.txt");
        bool ok = cim_malloc_reliab_pudim(p, sz, 3, 0, 1, s) &&
                  p[0] == s[3] && p[1] == s[4] && p[2] == s[5];
        if (ok)
            cim_free_reliab_pudim(s, 6);
        report("missing fault file -> default", ok);
    }
    // allocation failure: 6 x 100 rows do not fit in 256 rows; nothing may stay reserved
    {
        size_t sz[3] = {100 * R, 100 * R, 100 * R};
        void *p[3], *s[6];
        set_fault_file("");
        bool failed_alloc = !cim_malloc_reliab_pudim(p, sz, 3, 0, 1, s);
        void* all = cim_malloc(256 * R, 0);
        bool ok = failed_alloc && all != nullptr;
        if (all)
            cim_free(all);
        report("failed allocation frees everything", ok);
    }
    // free gives the rows back
    {
        size_t sz[3] = {R, R, R};
        void *p[3], *s[6];
        set_fault_file("");
        bool ok = cim_malloc_reliab_pudim(p, sz, 3, 0, 1, s);
        if (ok)
            cim_free_reliab_pudim(s, 6);
        void* all = cim_malloc(256 * R, 0);
        ok = ok && all != nullptr;
        if (all)
            cim_free(all);
        report("free returns all slots", ok);
    }
    printf("%d/%d passed\n", total - failed, total);
    return failed ? 1 : 0;
}
