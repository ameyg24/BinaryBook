// Single-host integration exercise. Precompute a journal from one writer, then
// stream level updates to a subscriber that has no order-matching logic.
#include "Replay.hpp"
#include "Recovery.hpp"
#include <string_view>
#include <string>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/tcp.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <future>
#include <iostream>
#include <map>
#include <stdexcept>
#include <system_error>

namespace {
using namespace feed;
using Levels = std::map<Word, Word>;
constexpr Word SellBit = 1u << 31;
constexpr Word Snapshot = 128;
constexpr Word End = 10128;
constexpr Word Push = 1u << 31;

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}
int checked(int value) {
    if (value < 0) throw std::system_error(errno, std::generic_category());
    return value;
}
struct Socket {
    int fd;
    explicit Socket(int descriptor) : fd(checked(descriptor)) {
        timeval timeout{3, 0};
        checked(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout));
        checked(setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout));
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    ~Socket() { close(fd); }
    sockaddr_in bindLocal() const {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        checked(bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr));
        socklen_t size = sizeof addr;
        checked(getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &size));
        return addr;
    }
    void connectTo(sockaddr_in addr) const {
        checked(connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr));
    }
};

// TCP reads and writes may stop anywhere, including partway through a word.
void transfer(int fd, void* data, std::size_t bytes, bool write) {
    auto* ptr = static_cast<char*>(data);
    while (bytes) {
        auto n = write ? send(fd, ptr, bytes, 0) : recv(fd, ptr, bytes, 0);
        if (n < 0 && errno == EINTR) continue;
        checked(int(n));
        check(n != 0, "peer closed");
        bytes -= n;
        ptr += n;
    }
}

struct Journal {
    std::vector<Packet> frames;
    std::vector<Levels> expected;
    Journal() : frames(End+1), expected(End+1) {
        MatchingEngine engine;
        for (auto& e : generateEvents(End, 42, 128)) {
            auto result = engine.processEvent(e);
            check(result.accepted, "rejected generated command");
            auto seq = result.sequenceNumber;
            if (seq < Snapshot) continue;
            auto& now = expected[seq];
            for (auto& o : engine.book().snapshot()) {
                Word key = Word(o.price) | (o.side == Side::Sell ? SellBit : 0);
                now[key] += o.remaining;
            }
            // A zero quantity deletes a level. Snapshot starts from an empty image.
            const auto& prev = expected[seq-1];
            auto& frame = frames[seq];
            frame.push_back(htonl(Word(seq)));
            for (auto [key, q] : now) {
                if (!prev.contains(key) || prev.at(key) != q)
                    frame.insert(frame.end(), {htonl(key), htonl(q)});
            }
            for (auto& entry : prev)
                if (!now.contains(entry.first)) frame.insert(frame.end(), {htonl(entry.first), 0});
            check(frame.size() <= 257, "oversized datagram");
        }
    }
};

// Requests use the lower 24 bits for the first sequence and bits 24..30
// for count minus one. Push is reserved for the next UDP batch.
constexpr Word SeqMask = (1u << 24) - 1;
static_assert(End <= SeqMask && Batch <= 128);
enum class Scenario { Clean, Reorder, Mixed, Burst };
struct Profile {
    Scenario scenario;
    const char* name;
    bool lost(Word seq) const {
        if (scenario == Scenario::Mixed) return seq % 100 == 0 || seq == End;
        if (scenario == Scenario::Burst) return (seq - Snapshot - 1) % 160 < 8;
        return false;
    }
};
struct Counts {
    Word udp{}, recovered{}, requests{}, stale{}, timeouts{}, dropped{}, peakHeld{};
};

void publish(int tcp, int udp, const Journal& journal, Profile profile) {
    auto emit = [&](Word seq) {
        if (profile.lost(seq)) return;
        const auto& frame = journal.frames.at(seq);
        const auto bytes = frame.size() * sizeof(Word);
        auto transmit = [&]() {
            check(checked(int(send(udp, frame.data(), bytes, 0))) == int(bytes), "short datagram");
        };
        transmit();
        if (profile.scenario == Scenario::Mixed && seq % 37 == 0) transmit();
    };
    for (;;) {
        Word request{};
        transfer(tcp, &request, sizeof request, false);
        request = ntohl(request);
        if (request == 0) return;
        if (request & Push) {
            const Word first = request & ~Push;
            check(first > Snapshot && first <= End, "bad batch request");
            const Word last = std::min(End, first + Batch - 1);
            for (Word i = first; i <= last; ++i) {
                if ((profile.scenario == Scenario::Mixed || profile.scenario == Scenario::Reorder)
                    && i % 53 == 0 && i < last) {
                    emit(i+1);
                    emit(i);
                    ++i;
                } else emit(i);
            }
        } else {
            Word first = request & SeqMask, count = (request >> 24) + 1;
            check(first >= Snapshot && count <= Batch && first + count - 1 <= End,
                  "bad replay request");
            Packet response;
            for (Word seq = first; seq < first + count; ++seq) {
                const auto& frame = journal.frames[seq];
                response.push_back(htonl(Word(frame.size())));
                response.insert(response.end(), frame.begin(), frame.end());
            }
            transfer(tcp, response.data(), response.size()*sizeof(Word), true);
        }
    }
}

Counts subscribe(int tcp, int udp, const std::vector<Levels>& expected, Policy policy) {
    Counts counts;
    Levels book;
    Word last = Snapshot - 1;
    auto request = [&](Word seq) {
        Word wire = htonl(seq);
        transfer(tcp, &wire, sizeof wire, true);
    };
    auto apply = [&](const Packet& frame) {
        check(frame.size() % 2 == 1 && ntohl(frame[0]) == last+1, "invalid frame");
        for (std::size_t j=1; j<frame.size(); j+=2) {
            Word key = ntohl(frame[j]), quantity = ntohl(frame[j+1]);
            if (quantity) book[key] = quantity;
            else book.erase(key);
        }
        ++last;
        const auto& truth = expected.at(last);
        if (book != truth) {
            auto [a, b] = std::mismatch(book.begin(), book.end(), truth.begin(), truth.end());
            Word key = b == truth.end() ? a->first :
                (a == book.end() ? b->first : std::min(a->first, b->first));
            throw std::runtime_error("diverged at sequence " + std::to_string(last)
                + (key & SellBit ? " ask " : " bid ") + std::to_string(key & ~SellBit)
                + " expected " + std::to_string(truth.contains(key) ? truth.at(key) : 0)
                + " received " + std::to_string(book.contains(key) ? book.at(key) : 0));
        }
    };
    auto replay = [&](Word first, Word count) {
        check(first == last + 1 && count && count <= Batch, "invalid replay range");
        request(first | ((count - 1) << 24));
        if (first > Snapshot) {
            ++counts.requests;
            counts.recovered += count;
        }
        for (Word i = 0; i < count; ++i) {
            Word size{};
            transfer(tcp, &size, sizeof size, false);
            size = ntohl(size);
            check(size > 0 && size <= 257, "invalid frame size");
            Packet frame(size);
            transfer(tcp, frame.data(), size*sizeof(Word), false);
            apply(frame);
        }
    };
    replay(Snapshot, 1);
    auto applyUDP = [&](const Packet& frame) { apply(frame); ++counts.udp; };
    // One batch in flight. The known end of each batch also exposes a lost tail.
    while (last < End) {
        const Word target = std::min(End, last + Batch);
        request(Push | (last+1));
        Recovery window(last + 1, target, policy);
        while (!window.done()) {
            Packet frame(258);
            auto bytes = recv(udp, frame.data(), frame.size()*sizeof(Word), 0);
            if (bytes < 0 && errno == EINTR) continue;
            if (bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                ++counts.timeouts;
                window.finish(applyUDP, replay);
                break;
            }
            checked(int(bytes));
            check(bytes > 0 && bytes % sizeof(Word) == 0 && bytes <= 257*4, "invalid UDP size");
            frame.resize(bytes / sizeof(Word));
            Word seq = ntohl(frame.front());
            if (!window.receive(seq, std::move(frame), applyUDP, replay)) ++counts.stale;
            counts.peakHeld = std::max(counts.peakHeld, window.held());
        }
        check(last == target, "incomplete batch");
    }
    request(0);
    check(counts.udp + counts.recovered == End - Snapshot, "missing updates");
    return counts;
}

Counts run(const Journal& journal, Profile profile, Policy policy) {
    Socket listener(socket(AF_INET, SOCK_STREAM, 0)), client(socket(AF_INET, SOCK_STREAM, 0));
    auto address = listener.bindLocal();
    checked(listen(listener.fd, 1));
    client.connectTo(address);
    Socket server(accept(listener.fd, nullptr, nullptr));
    // Each small control message can gate a full batch. Avoid waiting on delayed ACKs.
    const int enabled = 1;
    for (int fd : {client.fd, server.fd})
        checked(setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof enabled));
    Socket sender(socket(AF_INET, SOCK_DGRAM, 0)), receiver(socket(AF_INET, SOCK_DGRAM, 0));
    auto dest = receiver.bindLocal();
    auto src = sender.bindLocal();
    sender.connectTo(dest);
    receiver.connectTo(src);
    timeval timeout{0, 10000};
    checked(setsockopt(receiver.fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout));
    auto publisher = std::async(std::launch::async, [&] {
        publish(server.fd, sender.fd, journal, profile);
    });
    auto result = subscribe(client.fd, receiver.fd, journal.expected, policy);
    publisher.get();
    for (Word seq = Snapshot + 1; seq <= End; ++seq)
        result.dropped += profile.lost(seq);
    check(result.recovered >= result.dropped && result.udp, "fault injection coverage");
    if (profile.scenario == Scenario::Mixed) check(result.stale > 0, "no stale packets");
    return result;
}
}

int main(int argc, char** argv) try {
    std::signal(SIGPIPE, SIG_IGN);
    const Journal journal;
    if (argc == 1) {
        auto r = run(journal, {Scenario::Mixed, "mixed"}, Policy::Ranges);
        std::cout << "snapshot=" << Snapshot << " updates=" << End-Snapshot << " udp_applied=" << r.udp
                  << " tcp_recovered=" << r.recovered << " tcp_requests=" << r.requests
                  << " stale_ignored=" << r.stale << " verified_images=" << End-Snapshot+1
                  << " mismatches=0\n";
        return 0;
    }
    check(argc == 2 && std::string_view(argv[1]) == "--compare", "usage: feed_demo [--compare]");
    constexpr Profile profiles[] = {{Scenario::Clean, "clean"}, {Scenario::Reorder, "reorder"},
                                    {Scenario::Mixed, "mixed"}, {Scenario::Burst, "burst"}};
    std::cout << "scenario,policy,dropped,udp_applied,tcp_recovered,tcp_requests,stale_ignored,"
                 "timeouts,peak_held,verified_images,mismatches\n";
    for (auto profile : profiles) {
        for (auto policy : {Policy::Eager, Policy::Buffered, Policy::Ranges}) {
            auto r = run(journal, profile, policy);
            const char* name = policy == Policy::Eager ? "eager" :
                               policy == Policy::Buffered ? "buffered" : "ranges";
            std::cout << profile.name << ',' << name << ',' << r.dropped << ',' << r.udp << ','
                      << r.recovered << ',' << r.requests << ',' << r.stale << ',' << r.timeouts
                      << ',' << r.peakHeld << ',' << End-Snapshot+1 << ",0\n";
        }
    }
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
