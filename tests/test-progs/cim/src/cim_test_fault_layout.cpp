// CIM-FAULT: new file.
// Self-checking test of the fault model (src/mem/fault_model.cc).
//
//   usage: cim_test_fault_layout <fault_file|-> <xor|and|or|not|add> <width 8|16|32>
//                                <n_elems> <skip_rows> [inplace|reliab]
//
// - <fault_file> is the same file that is given to gem5 (--fault-file); the test
//   reads it to work out which bits of dst must flip. "-" = nobody injects.
// - skip_rows dummy rows are allocated first, so dst starts on that row of the pool.
// - inplace: dst is src1.  reliab: variables come from cim_malloc_reliab (rf=1),
//   with the same fault file given to the allocator.
//
// It prints the layout, the physical address of every dst row (to compare with the
// address gem5 prints for the operation), runs the operation, and compares dst
// with  (value computed on the CPU) XOR (flips listed in the file for the bytes
// written). Prints "CHECK PASS" or "CHECK FAIL ...".
#include "cim_core.h"
#include "cim_reliab.h"     // cim_vtop, cim_malloc_reliab
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
using namespace cim_core;

static const size_t R = BYTES_PER_SUBARRAY_ROW;
static int failures = 0;

static void fail(const char* what, size_t a = 0, size_t b = 0)
{
    printf("CHECK FAIL: %s (%zu, %zu)\n", what, a, b);
    failures++;
}

/** physical row address -> bit positions listed for it (only rows in `wanted`) */
static std::map<uint64_t, std::vector<uint32_t>>
read_faults(const char* path, const std::vector<uint64_t>& wanted)
{
    std::map<uint64_t, std::vector<uint32_t>> out;
    if (!path || !strcmp(path, "-")) return out;
    FILE* f = fopen(path, "r");
    if (!f) { printf("test: cannot open %s\n", path); return out; }
    static char line[1 << 20];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        char* end;
        uint64_t addr = strtoull(line, &end, 16);
        bool hit = false;
        for (uint64_t w : wanted) hit |= (w == addr);
        if (!hit) continue;
        strtod(end, &end);                               // probability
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

template <typename T>
static void apply_op(const std::string& op, T* dst, const T* a, const T* b, size_t n)
{
    const size_t w = sizeof(T) * 8;
    if (op == "xor") rowxor<T>(dst, a, b, n, w);
    else if (op == "and") rowand<T>(dst, a, b, n, w);
    else if (op == "or") rowor<T>(dst, a, b, n, w);
    else if (op == "not") rownot<T>(dst, a, n, w);
    else if (op == "add") rowadd<T>(dst, a, b, n, w);
}

template <typename T>
static T cpu_op(const std::string& op, T a, T b)
{
    if (op == "xor") return a ^ b;
    if (op == "and") return a & b;
    if (op == "or") return a | b;
    if (op == "not") return (T) ~a;
    return (T) (a + b);
}

template <typename T>
static int run(const char* fault_file, const std::string& op, size_t n, size_t skip,
               const std::string& mode)
{
    const size_t w = sizeof(T) * 8;
    const size_t bytes = n * sizeof(T);
    const size_t rows = (bytes + R - 1) / R;
    const bool inplace = mode == "inplace";
    printf("TEST op=%s width=%zu n=%zu bytes=%zu rows=%zu skip=%zu mode=%s file=%s\n",
           op.c_str(), w, n, bytes, rows, skip, mode.c_str(), fault_file);

    T *dst, *src1, *src2;
    if (mode == "reliab") {
        set_fault_file(fault_file);
        void* p[3];
        size_t sizes[3] = {bytes, bytes, bytes};
        if (!cim_malloc_reliab(p, sizes, 3, 0, 1)) { fail("cim_malloc_reliab"); return 1; }
        dst = (T*) p[0]; src1 = (T*) p[1]; src2 = (T*) p[2];
    } else {
        for (size_t i = 0; i < skip; i++)
            if (!cim_malloc(R, 0)) { fail("dummy row"); return 1; }
        if (inplace) {
            src1 = dst = (T*) cim_malloc(bytes, 0);
            src2 = (T*) cim_malloc(bytes, 0);
        } else {
            dst = (T*) cim_malloc(bytes, 0);
            src1 = (T*) cim_malloc(bytes, 0);
            src2 = (T*) cim_malloc(bytes, 0);
        }
    }
    if (!dst || !src1 || !src2) { fail("allocation"); return 1; }

    // ---- layout and addresses
    std::vector<uint64_t> dst_rows;
    for (size_t k = 0; k < rows; k++) {
        const uint64_t ph = cim_vtop((char*) dst + k * R);
        dst_rows.push_back(ph);
        printf("ALLOC dst row %zu virtual %p physical 0x%llx (pool row %llu)\n", k,
               (void*) ((char*) dst + k * R), (unsigned long long) ph,
               (unsigned long long) ((ph - (uint64_t) CIM_BASE_ADDR) / R));
    }
    printf("ALLOC src1 physical 0x%llx  src2 physical 0x%llx\n",
           (unsigned long long) cim_vtop(src1), (unsigned long long) cim_vtop(src2));
    for (size_t i = 0; i < n; i++)
        if (cim_vtop(dst + i) != cim_vtop((char*) dst + (i * sizeof(T) / R) * R) +
                                     (i * sizeof(T)) % R) {
            fail("elements are not side by side", i);
            return 1;
        }
    {
        const size_t show[] = {0, 1, 2, 5, n - 1};
        for (size_t i : show)
            printf("LAYOUT element %zu: physical 0x%llx\n", i,
                   (unsigned long long) cim_vtop(dst + i));
    }

    // ---- data (padding of dst marked with 0xA5)
    std::vector<T> a(n), b(n);
    for (size_t i = 0; i < n; i++) {
        a[i] = (T) (i * 7 + 1);
        b[i] = (T) (i * 13 + 5);
    }
    memset(dst, 0, rows * R);
    memset((char*) dst + bytes, 0xA5, rows * R - bytes);
    if (!inplace) { memset(src1, 0, rows * R); }
    memset(src2, 0, rows * R);
    for (size_t i = 0; i < n; i++) { src1[i] = a[i]; src2[i] = b[i]; }

    apply_op<T>(op, dst, src1, src2, n);

    // ---- expected result: CPU value, plus the flips listed for the written bits
    std::vector<uint8_t> expect(bytes);
    for (size_t i = 0; i < n; i++) {
        T v = cpu_op<T>(op, a[i], b[i]);
        memcpy(&expect[i * sizeof(T)], &v, sizeof(T));
    }
    auto faults = read_faults(fault_file, dst_rows);
    size_t expected_flips = 0;
    for (size_t k = 0; k < rows; k++) {
        auto it = faults.find(dst_rows[k]);
        if (it == faults.end()) continue;
        for (uint32_t p : it->second) {
            const size_t g = k * R * 8 + p;                // bit in the array
            if (g >= bytes * 8) continue;                    // padding: not written
            expect[g / 8] ^= 1u << (g % 8);
            expected_flips++;
        }
    }

    // ---- compare
    size_t wrong_bytes = 0, observed_flips = 0;
    const uint8_t* d = (const uint8_t*) dst;
    for (size_t i = 0; i < bytes; i++) {
        T cpu_v = cpu_op<T>(op, a[i / sizeof(T)], b[i / sizeof(T)]);
        const uint8_t cpu_byte = ((uint8_t*) &cpu_v)[i % sizeof(T)];
        if (d[i] != expect[i]) wrong_bytes++;
        const uint8_t x = d[i] ^ cpu_byte;
        for (int bit = 0; bit < 8; bit++)
            if ((x >> bit) & 1) {
                observed_flips++;
                const size_t pos = i * 8 + bit;
                printf("FAULT element %zu bit %zu = bit position %zu of the array\n",
                       pos / w, pos % w, pos);
            }
    }
    // padding: gem5's AND/OR/NOT/XOR loops write whole 64-bit words, so up to
    // 7 bytes after the last written byte may change; everything after is checked
    const bool word_loop = op == "xor" || op == "and" || op == "or" || op == "not";
    const size_t pad_from = word_loop ? ((bytes + 7) / 8) * 8 : bytes;
    size_t pad_changed = 0, tail_changed = 0;
    for (size_t i = pad_from; i < rows * R; i++) pad_changed += (d[i] != 0xA5);
    for (size_t i = bytes; i < pad_from; i++) tail_changed += (d[i] != 0xA5);

    // sources must be intact
    size_t src_bad = 0;
    for (size_t i = 0; i < n; i++) {
        if (!inplace && src1[i] != a[i]) src_bad++;
        if (src2[i] != b[i]) src_bad++;
    }

    printf("SUMMARY expected_flips=%zu observed_flips=%zu wrong_bytes=%zu padding_changed=%zu "
           "word_tail_bytes_changed=%zu sources_changed=%zu\n",
           expected_flips, observed_flips, wrong_bytes, pad_changed, tail_changed, src_bad);
    if (wrong_bytes) fail("dst differs from the expected value", wrong_bytes);
    if (observed_flips != expected_flips) fail("number of flipped bits", observed_flips, expected_flips);
    if (pad_changed) fail("padding changed", pad_changed);
    if (src_bad) fail("a source changed", src_bad);
    if (!failures) printf("CHECK PASS\n");
    return failures != 0;
}

int main(int argc, char** argv)
{
    if (argc < 6) {
        fprintf(stderr, "usage: %s <fault_file|-> <xor|and|or|not|add> <8|16|32> <n> <skip> [inplace|reliab]\n", argv[0]);
        return 2;
    }
    const char* file = argv[1];
    const std::string op = argv[2];
    const int width = atoi(argv[3]);
    const size_t n = strtoul(argv[4], nullptr, 0);
    const size_t skip = strtoul(argv[5], nullptr, 0);
    const std::string mode = argc > 6 ? argv[6] : "";
    if (width == 8) return run<uint8_t>(file, op, n, skip, mode);
    if (width == 16) return run<uint16_t>(file, op, n, skip, mode);
    if (width == 32) return run<uint32_t>(file, op, n, skip, mode);
    fprintf(stderr, "width must be 8, 16 or 32\n");
    return 2;
}
