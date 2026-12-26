#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace feed {
using Word = std::uint32_t;
using Packet = std::vector<Word>;
constexpr Word Batch = 16;
enum class Policy { Eager, Buffered, Ranges };

// One window per publisher batch. Apply contiguous data immediately. Never
// retain a gap past the final sequence or the receiver's idle timeout.
class Recovery {
    const Word first_, target_;
    Word next_, held_{};
    Policy policy_;
    std::array<Packet, Batch> slots_{};

    template<class Apply>
    void drain(Apply& apply) {
        while (!done() && !slots_[next_ - first_].empty()) {
            apply(slots_[next_ - first_]);
            --held_;
            ++next_;
        }
    }

public:
    Recovery(Word first, Word target, Policy policy)
        : first_(first), target_(target), next_(first), policy_(policy) {
        if (target < first || target - first >= Batch || target == UINT32_MAX)
            throw std::invalid_argument("invalid recovery window");
    }

    Word held() const { return held_; }
    bool done() const { return next_ > target_; }

    template<class Apply, class Replay>
    void finish(Apply& apply, Replay& replay) {
        while (!done()) {
            // drain() consumed any contiguous prefix, so next_ is missing.
            Word count = 1;
            if (policy_ == Policy::Ranges) {
                while (next_ + count <= target_ && slots_[next_ + count - first_].empty())
                    ++count;
            }
            replay(next_, count);
            next_ += count;
            drain(apply);
        }
    }

    // False indicates an already applied or already buffered sequence.
    template<class Apply, class Replay>
    bool receive(Word seq, Packet packet, Apply& apply, Replay& replay) {
        if (seq > target_ || packet.empty()) throw std::invalid_argument("bad update");
        if (seq < next_ || !slots_[seq - first_].empty()) return false;
        if (policy_ == Policy::Eager) {
            while (next_ < seq) {
                replay(next_, 1);
                ++next_;
            }
        }
        slots_[seq - first_] = std::move(packet);
        ++held_;
        drain(apply);
        if (seq == target_) finish(apply, replay);
        return true;
    }
};
}
