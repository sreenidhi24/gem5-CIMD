// CIM-FAULT: new file (not part of upstream gem5). See fault_model.hh.

#include "mem/fault_model.hh"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>

#include "base/logging.hh"

namespace gem5
{

namespace
{

/** The 64-bit word at byte offset `off`; bytes past `bytes` count as 0. */
uint64_t
wordAt(const uint8_t *data, size_t bytes, size_t off)
{
    uint64_t w = 0;
    if (off < bytes)
        std::memcpy(&w, data + off, std::min<size_t>(8, bytes - off));
    return w;
}

} // anonymous namespace

std::string
FaultModel::hex64(uint64_t v)
{
    static const char *digits = "0123456789abcdef";
    std::string s = "0x";
    for (int i = 15; i >= 0; --i) {
        s += digits[(v >> (4 * i)) & 0xf];
        if (i % 4 == 0 && i != 0)
            s += '_';
    }
    return s;
}

std::string
FaultModel::bin64(uint64_t v)
{
    std::string s;
    for (int i = 63; i >= 0; --i) {
        s += ((v >> i) & 1) ? '1' : '0';
        if (i % 4 == 0 && i != 0)
            s += '_';
    }
    return s;
}

void
FaultModel::load(const std::string &file)
{
    path = file;
    flips.clear();
    loaded = false;

    if (path.empty()) {
        inform("FaultModel: fault data missing, no fault file given; "
               "row operation results stay unchanged\n");
        return;
    }

    std::ifstream in(path);
    if (!in) {
        warn("FaultModel: fault data missing, cannot open '%s'; "
             "row operation results stay unchanged\n", path);
        return;
    }

    std::string line;
    size_t faults = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream fields(line);
        std::string addr_s, prob_s;
        if (!(fields >> addr_s >> prob_s))
            continue;
        std::vector<uint32_t> &pos = flips[std::stoull(addr_s, nullptr, 16)];
        unsigned long long p;
        while (fields >> p) {
            if (p >= RowBits) {
                warn("FaultModel: bit position %d is outside a row, "
                     "ignored\n", p);
                continue;
            }
            pos.push_back(p);
            ++faults;
        }
    }

    loaded = true;
    inform("FaultModel: read %d rows (%d bit flips) from '%s'\n",
           flips.size(), faults, path);
}

void
FaultModel::printValue(const char *label, const uint8_t *data,
                       size_t bytes) const
{
    const size_t words = (bytes + 7) / 8;
    const size_t shown = std::min(words, printWords);
    for (size_t i = 0; i < shown; ++i) {
        const uint64_t w = wordAt(data, bytes, i * 8);
        inform("FaultModel:   %s word %d  %s\n"
               "FaultModel:   %s          %s\n",
               label, i, hex64(w), label, bin64(w));
    }
    if (shown < words)
        inform("FaultModel:   %s ... %d more words not shown\n", label,
               words - shown);
}

void
FaultModel::applyToDest(Addr paddr, uint8_t *data, size_t bytes,
                        size_t elem_bits) const
{
    if (!loaded)
        return; // already reported once in load()

    const Addr end = paddr + bytes;
    for (Addr row = paddr & ~(Addr)(RowBytes - 1); row < end;
         row += RowBytes) {
        // part of this row that the operation wrote
        const Addr from = std::max<Addr>(row, paddr);
        const Addr to = std::min<Addr>(row + RowBytes, end);
        uint8_t *part = data + (from - paddr);
        const size_t part_bytes = to - from;

        auto it = flips.find(row);
        if (it == flips.end()) {
            inform("FaultModel: dest row %#x (%d bytes written): no data "
                   "for this row, nothing changed\n", row, part_bytes);
            continue;
        }
        if (it->second.empty()) {
            inform("FaultModel: dest row %#x (%d bytes written): no fault "
                   "(mask 0)\n", row, part_bytes);
            continue;
        }

        // mask of the bytes that were written; flips in the padding after
        // them are not applied
        std::vector<uint8_t> mask(part_bytes, 0);
        size_t applied = 0;
        size_t first_pos = RowBits;
        for (uint32_t p : it->second) {
            const size_t byte = p / 8;
            if (byte < from - row || byte >= to - row)
                continue;
            mask[byte - (from - row)] ^= 1u << (p % 8);
            ++applied;
            first_pos = std::min<size_t>(first_pos, p);
        }
        if (applied == 0) {
            inform("FaultModel: dest row %#x (%d bytes written): %d flips "
                   "listed, all outside the written part, nothing "
                   "changed\n", row, part_bytes, it->second.size());
            continue;
        }

        inform("FaultModel: dest row %#x (%d bytes written): fault applied, "
               "%d of %d listed bit flips are inside the written part\n",
               row, part_bytes, applied, it->second.size());
        if (elem_bits)
            inform("FaultModel:   first flipped bit: position %d = byte %d "
                   "bit %d = element %d bit %d (width %d)\n", first_pos,
                   first_pos / 8, first_pos % 8, first_pos / elem_bits,
                   first_pos % elem_bits, elem_bits);

        if (printWords) {
            printValue("result before", part, part_bytes);
            printValue("mask         ", mask.data(), part_bytes);
        }
        for (size_t i = 0; i < part_bytes; ++i)
            part[i] ^= mask[i];
        if (printWords)
            printValue("result after ", part, part_bytes);
    }
}

} // namespace gem5
