// Times the virtual-to-physical syscall (501) per row, in simulated time.
// In gem5 SE mode clock_gettime() returns simulated time.
#include "cim_reliab.h"
#include <cstdio>
#include <ctime>
#include <unistd.h>
#include <sys/syscall.h>
using namespace cim_core;

static double now() {
    timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

int main() {
    const size_t R = BYTES_PER_SUBARRAY_ROW;
    const size_t rows = 256;                       // one subarray = 256 rows
    char* pool = (char*) cim_malloc(rows * R, 0);
    if (!pool) return 1;
    for (size_t i = 0; i < rows; i++) pool[i * R] = 1;   // touch the pages

    volatile uint64_t sink = 0;
    double t0 = now();
    for (size_t i = 0; i < rows; i++) sink += cim_vtop(pool + i * R);
    double t1 = now();
    for (size_t i = 0; i < rows; i++) sink += cim_vtop(pool + i * R);
    double t2 = now();
    for (size_t i = 0; i < rows; i++) sink += syscall(SYS_getpid);
    double t3 = now();
    double e0 = now(), e1 = now();

    printf("rows: %zu\n", rows);
    printf("vtop, first pass : total %.3f us, per row %.3f us\n", (t1 - t0) * 1e6, (t1 - t0) * 1e6 / rows);
    printf("vtop, second pass: total %.3f us, per row %.3f us\n", (t2 - t1) * 1e6, (t2 - t1) * 1e6 / rows);
    printf("getpid           : total %.3f us, per row %.3f us\n", (t3 - t2) * 1e6, (t3 - t2) * 1e6 / rows);
    printf("clock_gettime overhead: %.3f us\n", (e1 - e0) * 1e6);
    return 0;
}
