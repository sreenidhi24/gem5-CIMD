// Self-checking tests of the row selection in cim_malloc_reliab().
// Each case writes its own fault file and compares the chosen rows with the expected ones.
#include "cim_reliab.h"
#include <cstdio>
#include <cstring>
#include <vector>
using namespace cim_core;

static const size_t R = BYTES_PER_SUBARRAY_ROW;
static const char* FAULTS = "fault_case.txt";
static int failed = 0;
static int total = 0;

static void report(const char* name, bool ok)
{
    total++;
    failed += !ok;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
}

/** probability[i] belongs to row i of the pool */
static void write_faults(const void* pool, const std::vector<double>& probability)
{
    FILE* f = fopen(FAULTS, "w");
    for (size_t i = 0; i < probability.size(); i++)
        fprintf(f, "0x%llx %f\n",
                (unsigned long long) cim_vtop((const char*) pool + i * R), probability[i]);
    fclose(f);
}

/** The chosen rows must hold data and compute correctly */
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
 * @param rows sizes of the variables, in rows
 * @param expected first row of each variable, counted from the start of the pool
 */
static void check(const char* name, const std::vector<size_t>& rows, int rf, size_t label,
                  const std::vector<double>& probability, const std::vector<size_t>& expected)
{
    std::vector<size_t> sizes;
    for (size_t r : rows)
        sizes.push_back(r * R);
    std::vector<void*> p(rows.size());

    // first allocate without a file to learn where the pool will be
    set_fault_file(nullptr);
    void* probe = cim_malloc_reliab(p.data(), sizes.data(), rows.size(), label, rf);
    if (!probe) { report(name, false); return; }
    write_faults(probe, probability);
    cim_free(probe);

    set_fault_file(FAULTS);
    char* pool = (char*) cim_malloc_reliab(p.data(), sizes.data(), rows.size(), label, rf);
    bool ok = pool == probe;
    for (size_t i = 0; ok && i < rows.size(); i++) {
        const size_t got = ((char*) p[i] - pool) / R;
        if (got != expected[i]) {
            printf("      variable %zu: got row %zu, expected %zu\n", i, got, expected[i]);
            ok = false;
        }
    }
    if (ok && rows == std::vector<size_t>{1, 1, 1})
        ok = rowor_works(p.data());
    report(name, ok);
    cim_free(pool);
}

int main()
{
    // In the lists below: sizes in rows, rf, label, fault probability of each pool row,
    // expected row of each variable. Rows are counted from the start of the pool.

    // nothing is known to be bad, so nothing should move
    check("no row listed: default rows", {1, 1, 1}, 1, 0, {}, {0, 1, 2});
    // the default rows are exactly the bad ones: all variables must move
    check("first three rows bad", {1, 1, 1}, 1, 0, {1, 1, 1, 0, 0, 0}, {3, 4, 5});
    // good rows are not next to each other
    check("every second row bad", {1, 1, 1}, 1, 0, {1, 0, 1, 0, 1, 0}, {1, 3, 5});
    // all rows differ: variable 0 must get the lowest probability, then 1, then 2
    check("best row goes first", {1, 1, 1}, 1, 0, {.6, .5, .4, .3, .2, .1}, {5, 4, 3});
    // only 2 perfect rows for 3 variables: the third takes the least bad one (0.5)
    check("too few good rows: least bad used", {1, 1, 1}, 1, 0, {.9, 0, .8, .5, 0, .7}, {1, 4, 3});
    // 3 variables * (3 + 1) = 12 rows, and the only good ones are the last three
    check("rf = 3 reserves 12 rows", {1, 1, 1}, 3, 0,
          {1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0}, {9, 10, 11});
    // CIM-FAULT: modified (was: "rf = 0 acts as rf = 1", expected {3, 4, 5}).
    // rf = 0 reserves only 3 rows: the good rows 3 to 5 are not in the pool, so nothing moves
    check("rf = 0 reserves only 3 rows", {1, 1, 1}, 0, 0, {1, 1, 1, 0, 0, 0}, {0, 1, 2});
    // a 2-row variable needs two neighbouring rows; it is placed first, so that the
    // 1-row variable cannot split them. Both argument orders must give the same rows
    check("2-row variable, then 1-row", {2, 1}, 1, 0, {1, 1, 0, 0, 0, 1}, {2, 4});
    check("1-row variable, then 2-row", {1, 2}, 1, 0, {1, 1, 0, 0, 0, 1}, {4, 2});

    // The first pool keeps rows 0-5, so the second one starts at row 6 of the page.
    // Its faults must be looked up from there, not from the start of the page
    {
        set_fault_file(nullptr);
        const size_t sizes[3] = {R, R, R};
        void* p[3];
        void* first = cim_malloc_reliab(p, sizes, 3, 0, 1);
        check("second pool in the same page", {1, 1, 1}, 1, 0, {1, 1, 1, 0, 0, 0}, {3, 4, 5});
        cim_free(first);
    }

    // The first huge page is full, so the pool is in the second one: checks the
    // physical address lookup beyond the first page
    {
        void* full = cim_malloc(SUBARRAY_SIZE_BYTES, 0);
        check("pool in the second huge page", {1, 1, 1}, 1, 1, {1, 1, 1, 0, 0, 0}, {3, 4, 5});
        cim_free(full);
    }

    // a pool must be inside one page (256 rows): nullptr instead of a split pool
    set_fault_file(nullptr);
    void* p[3];
    const size_t too_big[3] = {50 * R, 50 * R, 50 * R};   // 300 rows, a page has 256
    report("pool larger than a page is refused",
           cim_malloc_reliab(p, too_big, 3, 0, 1) == nullptr);

    // an unreadable file must not break allocation (a 'No such file' message is expected)
    set_fault_file("does_not_exist.txt");
    const size_t sizes[3] = {R, R, R};
    char* pool = (char*) cim_malloc_reliab(p, sizes, 3, 0, 1);
    report("missing fault file: default rows",
           pool && p[0] == pool && p[1] == pool + R && p[2] == pool + 2 * R);
    cim_free(pool);

    remove(FAULTS);
    printf("%d of %d tests failed\n", failed, total);
    return failed != 0;
}
