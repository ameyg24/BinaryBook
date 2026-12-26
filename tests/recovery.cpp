#include "Recovery.hpp"
#include <cassert>
#include <initializer_list>

using namespace feed;
using Requests = std::vector<std::pair<Word, Word>>;

void verify(Policy policy, std::initializer_list<Word> arrivals,
            const Requests& expected, Word ignored = 0) {
    Recovery receiver(100, 105, policy);
    Requests requests;
    Word next = 100, stale = 0;
    auto apply = [&](const Packet& frame) {
        assert(frame.at(0) == next);
        ++next;
    };
    auto replay = [&](Word first, Word count) {
        assert(first == next);
        requests.emplace_back(first, count);
        next += count;
    };
    for (Word seq : arrivals)
        if (!receiver.receive(seq, {seq}, apply, replay)) ++stale;
    receiver.finish(apply, replay); // idle timeout, including a completely missing batch
    assert(receiver.done() && next == 106 && requests == expected && ignored == stale);
}

// For every possible loss pattern, the minimum number of range requests
// equals the number of runs of set bits in the loss mask.
void exhaustiveLoss() {
    for (Word mask = 0; mask < (1u << Batch); ++mask) {
        Recovery receiver(1, Batch, Policy::Ranges);
        Word next = 1, requests = 0, runs = 0;
        auto apply = [&](const Packet& frame) {
            assert(frame.at(0) == next);
            ++next;
        };
        auto replay = [&](Word first, Word count) {
            assert(first == next && count > 0 && first + count <= Batch + 1);
            for (Word i = 0; i < count; ++i) {
                assert(mask & (1u << (next - 1)));
                ++next;
            }
            ++requests;
        };
        for (Word i = 0; i < Batch; ++i) {
            if (mask & (1u << i)) {
                if (!i || !(mask & (1u << (i - 1)))) ++runs;
            } else {
                bool fresh = receiver.receive(i+1, {i+1}, apply, replay);
                assert(fresh);
            }
        }
        receiver.finish(apply, replay);
        assert(next == Batch + 1 && receiver.held() == 0 && requests == runs);
    }
}

int main() {
    exhaustiveLoss();
    verify(Policy::Eager, {101,100,102,103,104,105}, {{100,1}}, 1);
    verify(Policy::Buffered, {101,100,102,103,104,105}, {});
    verify(Policy::Ranges, {102,102,101,100,103,104,105}, {}, 1);
    verify(Policy::Buffered, {102,105}, {{100,1},{101,1},{103,1},{104,1}});
    verify(Policy::Ranges, {102,105}, {{100,2},{103,2}});
    verify(Policy::Ranges, {100,103}, {{101,2},{104,2}});
    verify(Policy::Ranges, {100,101,102,103,105,104}, {{104,1}}, 1);
    verify(Policy::Ranges, {}, {{100,6}});
}
