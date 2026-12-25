// A non-blocking IPv4 UDP socket. Platform headers stay in udp.cpp, because
// windows.h and raylib both define things like Rectangle and CloseWindow.
#pragma once
#include <cstdint>
#include <random>
#include <string>
#include <vector>
#include "protocol.h"

namespace fp {
class UdpSocket {
public:
    explicit UdpSocket(uint16_t port);  // 0 lets the OS choose
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;
    bool ok() const { return ok_; }
    void sendTo(uint64_t address, const uint8_t* data, int size);
    int receive(uint64_t& from, uint8_t* data, int capacity);  // -1 when there is nothing
private:
    uintptr_t fd_ = 0;
    bool ok_ = false;
};
// "host", "host:port" -> packed address, 0 if it cannot be resolved.
uint64_t resolve(const std::string& text, uint16_t defaultPort);

inline Peer::Entropy osEntropy() {
    std::random_device rd;
    auto word = [&] { return (uint64_t)rd() << 32 | rd(); };
    return {word(), word()};
}

// Socket plus optional fake lag and loss on outgoing packets, for demos.
class Link {
public:
    explicit Link(uint16_t port) : socket(port), rng_((uint32_t)std::random_device{}() | 1u) {}
    UdpSocket socket;
    double lag = 0;
    float loss = 0;

    static void send(void* ctx, uint64_t to, const uint8_t* data, int size) {
        Link& l = *static_cast<Link*>(ctx);
        if (l.loss > 0 && rnd(l.rng_) < l.loss) return;
        if (l.lag <= 0) l.socket.sendTo(to, data, size);
        else l.queue_.push_back({l.now_ + l.lag, to, {data, data + size}});
    }
    void pump(Peer& peer, double now) {
        now_ = now;
        size_t kept = 0;
        for (auto& q : queue_) {
            if (q.due <= now) socket.sendTo(q.to, q.data.data(), (int)q.data.size());
            else if (&queue_[kept++] != &q) queue_[kept - 1] = std::move(q);
        }
        queue_.resize(kept);
        uint8_t buf[kMaxPacket + 1];  // one spare byte so oversized datagrams are seen and refused
        uint64_t from;
        for (int i = 0; i < 256; ++i) {  // bounded: a flood must not freeze the frame
            int n = socket.receive(from, buf, (int)sizeof buf);
            if (n < 0) break;
            peer.receive(from, buf, n, now);
        }
    }

private:
    struct Queued { double due; uint64_t to; std::vector<uint8_t> data; };
    std::vector<Queued> queue_;
    uint32_t rng_;
    double now_ = 0;
};
}  // namespace fp
