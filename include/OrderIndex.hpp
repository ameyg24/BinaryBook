#pragma once
#include "Order.hpp"
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <list>
#include <stdexcept>
#include <vector>

namespace binarybook::detail {

// Single-writer index. Insert and erase may invalidate all Entry pointers.
// Only the FIFO iterators survive relocation of entries.
class OrderIndex {
public:
    using Iterator = std::list<RestingOrder>::iterator;
    struct Entry {
        int id{};
        bool live{}; // Every signed ID, including zero, is usable.
        Iterator order{};
    };

private:
    std::vector<Entry> slots_;
    std::size_t count_{};
    unsigned shift_{};

    // Use high product bits so IDs with a power-of-two stride spread out too.
    std::size_t home(int id) const {
        const auto product = std::uint64_t(id) * 0x9e3779b97f4a7c15ULL;
        return product >> shift_;
    }

    void place(const Entry& entry) {
        const auto mask = slots_.size() - 1;
        auto i = home(entry.id);
        while (slots_[i].live) {
            assert(slots_[i].id != entry.id);
            i = (i + 1) & mask;
        }
        slots_[i] = entry;
    }

public:
    std::size_t size() const { return count_; }

    Entry* find(int id) {
        if (!count_) return nullptr;
        const auto mask = slots_.size() - 1;
        for (auto i = home(id); slots_[i].live; i = (i + 1) & mask)
            if (slots_[i].id == id) return &slots_[i];
        return nullptr;
    }

    // Grow before linking a new order. At most a quarter full, even after insertion.
    void prepareInsert() {
        if (count_ < slots_.size() / 4) return;
        if (slots_.size() > slots_.max_size() / 2)
            throw std::length_error("order index capacity exceeded");
        std::vector<Entry> larger(slots_.empty() ? 16 : slots_.size() * 2);
        slots_.swap(larger);
        shift_ = 64 - std::bit_width(slots_.size() - 1);
        for (const auto& slot : larger)
            if (slot.live) place(slot);
    }

    // The matching path has already rejected duplicate active IDs.
    void insertUnique(int id, Iterator order) {
        assert(count_ < slots_.size() / 4);
        place({id, true, order});
        ++count_;
    }

    void erase(Entry* entry) {
        assert(entry && entry->live);
        const auto mask = slots_.size() - 1;
        auto hole = static_cast<std::size_t>(entry - slots_.data());
        for (auto i = (hole + 1) & mask; slots_[i].live; i = (i + 1) & mask) {
            const auto start = home(slots_[i].id);
            // Move only when the probe from start to i crosses the hole.
            // Masked distances also cover a cluster wrapping through slot zero.
            if (((hole - start) & mask) < ((i - start) & mask)) {
                slots_[hole] = slots_[i];
                hole = i;
            }
        }
        slots_[hole] = {};
        --count_;
    }
};
}
