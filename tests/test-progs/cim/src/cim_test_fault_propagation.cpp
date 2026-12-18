// CIM-FAULT: new file.
// Does a fault in a result reach the next operation that uses that result?
//
//   usage: cim_test_fault_propagation <fault_file|->
//
//   T  = A + B          (T lives on pool row 0)
//   D  = T + Z          (row 1: reads the possibly faulty T)
//   D2 = T AND Z2       (row 5: Z2 has bit 0 cleared in every element)
//
// Rows 0..6 hold T, D, Z, A, B, D2, Z2 in this order. The fault file is the one
// given to gem5 (--fault-file); the test reads it to know which bits flip in the
// destination rows of T, D and D2. For every variable it checks the memory against
//     (operation applied to the values actually in memory)  XOR  (flips of that row)
// i.e. the second operation must use the faulty T. It then lists where D and D2
// differ from the fault-free ideal, and why (inherited from T, or an own fault).
#include "cim_core.h"
#include "cim_reliab.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <vector>
using namespace cim_core;

static const size_t R = BYTES_PER_SUBARRAY_ROW;
static const size_t N = 1000;
static int failures = 0;

static std::map<uint64_t, std::vector<uint32_t>> read_faults(const char* path)
{
    std::map<uint64_t, std::vector<uint32_t>> out;
    if (!path || !strcmp(path, "-")) return out;
    FILE* f = fopen(path, "r");
    if (!f) { printf("test: cannot open %s\n", path); return out; }
    static char line[1 << 20];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        char* end;
        const uint64_t addr = strtoull(line, &end, 16);
        strtod(end, &end);
        std::vector<uint32_t>& v = out[addr];
        for (;;) {
            char* e2;
            unsigned long p = strtoul(end, &e2, 10);
            if (e2 == end) break;
            v.push_back(p);
            end = e2;
        }
    }
    fclose(f);
    return out;
}

/** elements (and bits) of an int32 array of N elements that the file flips */
static std::set<size_t> flipped_elements(const std::map<uint64_t, std::vector<uint32_t>>& f,
                                         const void* row, uint32_t* xor_mask)
{
    std::set<size_t> el;
    memset(xor_mask, 0, N * sizeof(uint32_t));
    auto it = f.find(cim_vtop(row));
    if (it == f.end()) return el;
    for (uint32_t p : it->second)
        if (p < N * 32) { xor_mask[p / 32] ^= 1u << (p % 32); el.insert(p / 32); }
    return el;
}

static void check(const char* name, bool ok)
{
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    failures += !ok;
}

static std::set<size_t> differing(const uint32_t* a, const uint32_t* b)
{
    std::set<size_t> s;
    for (size_t i = 0; i < N; i++) if (a[i] != b[i]) s.insert(i);
    return s;
}

static void list(const char* what, const std::set<size_t>& diff, const std::set<size_t>& from_t,
                 const std::set<size_t>& own, const uint32_t* ideal, const uint32_t* actual)
{
    printf("%s: %zu element(s) differ from the fault-free value\n", what, diff.size());
    for (size_t i : diff)
        printf("   element %zu: ideal %u, actual %u  (%s)\n", i, ideal[i], actual[i],
               own.count(i) && from_t.count(i) ? "own fault and inherited from T"
               : own.count(i) ? "own fault in this row" : "inherited from T");
}

int main(int argc, char** argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s <fault_file|->\n", argv[0]); return 2; }
    auto faults = read_faults(argv[1]);

    uint32_t *T = (uint32_t*) cim_malloc(N * 4, 0), *D = (uint32_t*) cim_malloc(N * 4, 0),
             *Z = (uint32_t*) cim_malloc(N * 4, 0), *A = (uint32_t*) cim_malloc(N * 4, 0),
             *B = (uint32_t*) cim_malloc(N * 4, 0), *D2 = (uint32_t*) cim_malloc(N * 4, 0),
             *Z2 = (uint32_t*) cim_malloc(N * 4, 0);
    if (!T || !D || !Z || !A || !B || !D2 || !Z2) { printf("allocation failed\n"); return 1; }
    const char* names[] = {"T", "D", "Z", "A", "B", "D2", "Z2"};
    uint32_t* vars[] = {T, D, Z, A, B, D2, Z2};
    for (int i = 0; i < 7; i++)
        printf("ALLOC %-2s physical 0x%llx\n", names[i], (unsigned long long) cim_vtop(vars[i]));

    for (size_t i = 0; i < N; i++) {
        A[i] = i * 3 + 1;
        B[i] = i * 5 + 7;
        Z[i] = i * 11 + 2;
        Z2[i] = 0xFFFFFFFEu;
    }
    rowadd<uint32_t>(T, A, B, N, 32);      // T  = A + B
    rowadd<uint32_t>(D, T, Z, N, 32);      // D  = T + Z   (uses the T in memory)
    rowand<uint32_t>(D2, T, Z2, N, 32);    // D2 = T & Z2

    // fault-free values and flips listed for each destination row
    std::vector<uint32_t> Tid(N), Did(N), D2id(N), Tmask(N), Dmask(N), D2mask(N);
    for (size_t i = 0; i < N; i++) {
        Tid[i] = A[i] + B[i];
        Did[i] = Tid[i] + Z[i];
        D2id[i] = Tid[i] & Z2[i];
    }
    auto t_flips = flipped_elements(faults, T, Tmask.data());
    auto d_flips = flipped_elements(faults, D, Dmask.data());
    auto d2_flips = flipped_elements(faults, D2, D2mask.data());
    printf("file lists flips for: T %zu element(s), D %zu element(s), D2 %zu element(s)\n",
           t_flips.size(), d_flips.size(), d2_flips.size());

    // 1. T = ideal XOR its own flips
    bool t_ok = true;
    for (size_t i = 0; i < N; i++) t_ok &= (T[i] == (Tid[i] ^ Tmask[i]));
    check("T equals A + B with the flips listed for its row", t_ok);

    // 2. D was computed from the T that is in memory (faults included), then got its own flips
    bool d_ok = true;
    for (size_t i = 0; i < N; i++) d_ok &= (D[i] == ((T[i] + Z[i]) ^ Dmask[i]));
    check("D equals (T in memory + Z) with the flips of its own row: the fault in T was used", d_ok);

    // 3. D2 likewise
    bool d2_ok = true;
    for (size_t i = 0; i < N; i++) d2_ok &= (D2[i] == ((T[i] & Z2[i]) ^ D2mask[i]));
    check("D2 equals (T in memory AND Z2) with the flips of its own row", d2_ok);

    // where do the results differ from the fault-free ideal, and why
    auto t_diff = differing(T, Tid.data());
    auto d_diff = differing(D, Did.data());
    auto d2_diff = differing(D2, D2id.data());
    list("T", t_diff, {}, t_flips, Tid.data(), T);
    list("D = T + Z", d_diff, t_diff, d_flips, Did.data(), D);
    list("D2 = T AND Z2 (Z2 has bit 0 cleared)", d2_diff, t_diff, d2_flips, D2id.data(), D2);

    // what the file implies: every faulty T element reaches D (addition), unless D's own flip
    // cancels it; D2 loses a fault in bit 0 of T
    size_t reach = 0;
    for (size_t i : t_diff) reach += d_diff.count(i);
    printf("SUMMARY faulty_T_elements=%zu reached_D=%zu faulty_D=%zu faulty_D2=%zu\n",
           t_diff.size(), reach, d_diff.size(), d2_diff.size());
    if (!failures) printf("CHECK PASS\n");
    return failures != 0;
}
