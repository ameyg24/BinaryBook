// Single-host integration exercise. Precompute a journal from one writer, then
// stream level updates to a subscriber that has no order-matching logic.
#include "Replay.hpp"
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
using Word = std::uint32_t;
using Packet = std::vector<Word>;
using Levels = std::map<Word, Word>;
constexpr Word SellBit = 1u << 31;
constexpr Word Batch = 16;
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

void publish(int tcp, int udp, const Journal& journal) {
    auto emit = [&](Word seq) {
        if (seq % 100 == 0 || seq == End) return; // scheduled loss, including tail
        const auto& frame = journal.frames.at(seq);
        const auto bytes = frame.size() * sizeof(Word);
        auto transmit = [&]() {
            check(checked(int(send(udp, frame.data(), bytes, 0))) == int(bytes), "short datagram");
        };
        transmit();
        if (seq % 37 == 0) transmit();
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
                if (i % 53 == 0 && i < last) {
                    emit(i+1);
                    emit(i);
                    ++i;
                } else emit(i);
            }
        } else {
            check(request >= Snapshot && request <= End, "bad replay request");
            auto frame = journal.frames[request];
            frame.insert(frame.begin(), htonl(Word(frame.size())));
            transfer(tcp, frame.data(), frame.size()*sizeof(Word), true);
        }
    }
}

void subscribe(int tcp, int udp, const std::vector<Levels>& expected) {
    Levels book;
    Word last = Snapshot - 1, recovered = 0, stale = 0, received = 0;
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
        check(book == expected.at(last), "subscriber diverged");
    };
    auto replay = [&]() {
        request(last+1);
        Word size{};
        transfer(tcp, &size, sizeof size, false);
        size = ntohl(size);
        check(size > 0 && size <= 257, "invalid frame size");
        Packet frame(size);
        transfer(tcp, frame.data(), size*sizeof(Word), false);
        apply(frame);
        if (last > Snapshot) ++recovered;
    };
    replay();
    // One batch in flight. The known end of each batch also exposes a lost tail.
    while (last < End) {
        const Word target = std::min(End, last + Batch);
        request(Push | (last+1));
        while (last < target) {
            Packet frame(258);
            auto bytes = recv(udp, frame.data(), frame.size()*sizeof(Word), 0);
            if (bytes < 0 && errno == EINTR) continue;
            if (bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                while (last < target) replay();
                break;
            }
            checked(int(bytes));
            check(bytes > 0 && bytes % sizeof(Word) == 0 && bytes <= 257*4, "invalid UDP size");
            frame.resize(bytes / sizeof(Word));
            Word seq = ntohl(frame.front());
            if (seq <= last) { ++stale; continue; }
            check(seq <= target, "unexpected sequence");
            while (last+1 < seq) replay();
            apply(frame);
            ++received;
        }
    }
    request(0);
    check(received && recovered >= 101 && stale && received + recovered == End-Snapshot,
          "fault injection coverage");
    std::cout << "snapshot=" << Snapshot << " updates=" << End-Snapshot << " udp_applied=" << received
              << " tcp_recovered=" << recovered << " stale_ignored=" << stale
              << " verified_images=" << End-Snapshot+1 << " mismatches=0\n";
}
}

int main() try {
    std::signal(SIGPIPE, SIG_IGN);
    const Journal journal;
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
    auto publisher = std::async(std::launch::async, [&] { publish(server.fd, sender.fd, journal); });
    subscribe(client.fd, receiver.fd, journal.expected);
    publisher.get();
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
