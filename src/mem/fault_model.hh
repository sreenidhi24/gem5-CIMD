// CIM-FAULT: new file (not part of upstream gem5).
// Mock fault injection for row operations. Reads a fault file with lines
//     physical_row_address  fault_probability  [bit_position ...]
// (see tests/test-progs/cim/data/faults/gen_fault_masks.py) and XORs the
// listed bits of a row into the destination of a row operation.
// The probability column is only used by the allocator (cim_reliab.cpp) to
// choose rows; it is ignored here.

#ifndef __MEM_FAULT_MODEL_HH__
#define __MEM_FAULT_MODEL_HH__

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "base/types.hh"

namespace gem5
{

class FaultModel
{
  public:
    static constexpr size_t RowBytes = 8192;
    static constexpr size_t RowBits = RowBytes * 8;

    /** Reads the file once. An empty path means "no fault data". */
    void load(const std::string &path);

    bool enabled() const { return loaded; }

    /** How many 64-bit words of each value are printed (0 = none). */
    void setPrintWords(size_t n) { printWords = n; }

    /**
     * Applies the fault masks to the destination of a row operation that
     * starts at physical address `paddr`, is `bytes` long, and whose data is
     * at `data` in host memory. `elem_bits` is the element width of the
     * operation and is only used to say which element a flipped bit is in.
     * Works one 8 KiB row at a time; only the bytes the operation wrote are
     * changed. Prints what happened to each row.
     */
    void applyToDest(Addr paddr, uint8_t *data, size_t bytes,
                     size_t elem_bits) const;

    /** Prints up to `printWords` 64-bit words as hex and binary. */
    void printValue(const char *label, const uint8_t *data,
                    size_t bytes) const;

    /** 0x0000_0000_0000_0000 */
    static std::string hex64(uint64_t v);
    /** 0000_0000_..._0000 (16 groups of 4 bits) */
    static std::string bin64(uint64_t v);

  private:
    bool loaded = false;
    std::string path;
    size_t printWords = 4;
    // physical row address -> positions of the bits to flip (0 .. RowBits-1)
    std::unordered_map<Addr, std::vector<uint32_t>> flips;
};

} // namespace gem5

#endif // __MEM_FAULT_MODEL_HH__
