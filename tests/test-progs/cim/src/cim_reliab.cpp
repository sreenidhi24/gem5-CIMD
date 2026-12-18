#include "cim_reliab.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <unistd.h>
#include <unordered_map>
#include <vector>

// custom syscall, see src/sim/cim_vtop.hh
#define __NR_cimVtoP 501

namespace cim_core {

uint64_t cim_vtop(const void* ptr)
{
    // syscall() returns -1 on error, which is UINT64_MAX here
    return static_cast<uint64_t>(syscall(__NR_cimVtoP, ptr));
}

namespace {

std::string fault_file;
// contents of `fault_file`, read at the first allocation that needs it
std::unordered_map<uint64_t, double> probability;
bool fault_file_loaded = false;

size_t rows_in(const size_t size)
{
    return (size + BYTES_PER_SUBARRAY_ROW - 1) / BYTES_PER_SUBARRAY_ROW;
}

/** Reserves the whole pool as one block, so that it is in one subarray */
char* reserve_pool(const size_t* sizes, const size_t nb, const size_t label, const size_t copies)
{
    size_t rows_per_set = 0;
    for (size_t i = 0; i < nb; ++i) {
        if (sizes[i] == 0 || sizes[i] > SUBARRAY_SIZE_BYTES)
            return nullptr;
        rows_per_set += rows_in(sizes[i]);
    }
    if (rows_per_set == 0 || copies > NR_ROWS_IN_SUBARRAY / rows_per_set)
        return nullptr;
    return static_cast<char*>(cim_malloc(rows_per_set * copies * BYTES_PER_SUBARRAY_ROW, label));
}

/** Reads `physical_row_address fault_probability` lines, lines starting with # are skipped */
bool load_fault_file()
{
    if (fault_file_loaded)
        return true;
    FILE* f = std::fopen(fault_file.c_str(), "r");
    if (!f) {
        std::perror(fault_file.c_str());
        return false;
    }
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        unsigned long long paddr;
        double p;
        if (std::sscanf(line, "%llx %lf", &paddr, &p) == 2)
            probability[paddr] = p;
    }
    std::fclose(f);
    fault_file_loaded = true;
    return true;
}

/**
 * Moves each variable to the free rows of the pool with the lowest summed fault
 * probability. Larger variables are placed first, since they need consecutive rows.
 * Keeps the default placement if that is not possible.
 */
void pick_by_fault_rate(char* pool, void** ptrs, const size_t* sizes,
                        const size_t nb, const size_t copies)
{
    if (fault_file.empty())
        return;
    if (!load_fault_file())
        return;

    size_t rows_per_set = 0;
    std::vector<size_t> order(nb);
    for (size_t i = 0; i < nb; ++i) {
        rows_per_set += rows_in(sizes[i]);
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return rows_in(sizes[a]) > rows_in(sizes[b]);
    });

    const size_t pool_rows = rows_per_set * copies;
    // translate every row of the pool once
    std::vector<uint64_t> paddr(pool_rows);
    for (size_t r = 0; r < pool_rows; ++r) {
        paddr[r] = cim_vtop(pool + r * BYTES_PER_SUBARRAY_ROW);
        if (paddr[r] == UINT64_MAX)
            return;
    }
    std::vector<bool> used(pool_rows, false);
    std::vector<size_t> first_row(nb);

    for (const size_t v : order) {
        const size_t need = rows_in(sizes[v]);
        double best = -1;
        for (size_t start = 0; start + need <= pool_rows; ++start) {
            double sum = 0;
            bool free = true;
            for (size_t r = start; r < start + need && free; ++r) {
                free = !used[r];
                const auto it = probability.find(paddr[r]);
                if (it != probability.end())
                    sum += it->second;
            }
            if (free && (best < 0 || sum < best)) {
                best = sum;
                first_row[v] = start;
            }
        }
        if (best < 0)
            return; // no consecutive rows left
        for (size_t r = first_row[v]; r < first_row[v] + need; ++r)
            used[r] = true;
    }

    for (size_t i = 0; i < nb; ++i)
        ptrs[i] = pool + first_row[i] * BYTES_PER_SUBARRAY_ROW;
}

} // namespace

void set_fault_file(const char* path)
{
    fault_file = path ? path : "";
    // forget the old contents; the next allocation reads the file again
    probability.clear();
    fault_file_loaded = false;
}

void* cim_malloc_reliab(void** ptrs, const size_t* sizes, const size_t nb,
                        const size_t subarray_label, int rf)
{
    // CIM-FAULT: modified. Was: `if (rf < 1) rf = 1;`. rf = 0 now reserves exactly
    // `nb` slots (no spare rows, so nothing to choose from); a negative rf counts as 0.
    if (rf < 0)
        rf = 0;
    const size_t copies = static_cast<size_t>(rf) + 1;

    char* pool = reserve_pool(sizes, nb, subarray_label, copies);
    if (!pool)
        return nullptr;

    // default placement: the first `nb` slots of the pool
    char* next = pool;
    for (size_t i = 0; i < nb; ++i) {
        ptrs[i] = next;
        next += rows_in(sizes[i]) * BYTES_PER_SUBARRAY_ROW;
    }

    pick_by_fault_rate(pool, ptrs, sizes, nb, copies);
    return pool;
}

// CIM-FAULT: added. PUDIM-style reservation: every slot is its own cim_malloc().
size_t cim_reliab_slot_count(const size_t nb, int rf)
{
    if (rf < 0)
        rf = 0;
    return nb * (static_cast<size_t>(rf) + 1);
}

// CIM-FAULT: added
bool cim_malloc_reliab_pudim(void** ptrs, const size_t* sizes, const size_t nb,
                             const size_t subarray_label, int rf, void** slots)
{
    if (nb == 0)
        return false;
    const size_t total = cim_reliab_slot_count(nb, rf);

    // 1. reserve: slot i has the size of variable i % nb. All use the same label,
    //    so all slots are in the same subarray.
    for (size_t i = 0; i < total; ++i) {
        slots[i] = cim_malloc(sizes[i % nb], subarray_label);
        if (!slots[i]) {
            for (size_t k = 0; k < i; ++k)
                cim_free(slots[k]);
            return false;
        }
    }

    // 2. default placement as in PUDIM: the first nb*rf slots are spares,
    //    the last nb slots are the variables
    std::vector<size_t> chosen(nb);
    for (size_t j = 0; j < nb; ++j)
        chosen[j] = total - nb + j;

    // 3. choose by fault probability (with rf = 0 this only reorders the variables)
    if (!fault_file.empty() && load_fault_file()) {
        std::vector<double> cost(total, 0.0);
        bool known = true;
        for (size_t i = 0; i < total && known; ++i) {
            const size_t need = rows_in(sizes[i % nb]);
            for (size_t r = 0; r < need; ++r) {
                const uint64_t pa = cim_vtop(static_cast<char*>(slots[i]) + r * BYTES_PER_SUBARRAY_ROW);
                if (pa == UINT64_MAX) {
                    known = false;
                    break;
                }
                const auto it = probability.find(pa);
                if (it != probability.end())
                    cost[i] += it->second;
            }
        }
        if (known) {
            std::vector<size_t> order(nb);
            for (size_t j = 0; j < nb; ++j)
                order[j] = j;
            std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
                return rows_in(sizes[a]) > rows_in(sizes[b]);
            });
            std::vector<bool> used(total, false);
            std::vector<size_t> pick(nb);
            bool ok = true;
            for (const size_t j : order) {
                bool found = false;
                double best = 0;
                // candidates: the default slots first, then the spares, so ties keep the default
                for (size_t k = 0; k < total; ++k) {
                    const size_t i = k < nb ? total - nb + k : k - nb;
                    if (used[i] || rows_in(sizes[i % nb]) != rows_in(sizes[j]))
                        continue;
                    if (!found || cost[i] < best) {
                        found = true;
                        best = cost[i];
                        pick[j] = i;
                    }
                }
                if (!found) {
                    ok = false;
                    break;
                }
                used[pick[j]] = true;
            }
            if (ok)
                chosen = pick;
        }
    }

    for (size_t j = 0; j < nb; ++j)
        ptrs[j] = slots[chosen[j]];
    return true;
}

// CIM-FAULT: added
void cim_free_reliab_pudim(void** slots, const size_t count)
{
    for (size_t i = 0; i < count; ++i)
        cim_free(slots[i]);
}

} // namespace cim_core
