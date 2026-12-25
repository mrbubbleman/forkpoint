// A bad network in a box: latency, jitter, loss, duplicates, reordering.
// Deterministic, so a failing test fails the same way every time.
#pragma once
#include <vector>
#include "protocol.h"

namespace fp {
struct NetConditions { double latency = 0, jitter = 0; float loss = 0, duplicate = 0; };  // one way, seconds

class SimNet {
public:
    explicit SimNet(uint32_t seed) : rng_(mixSeed(seed, 3)) {}
    NetConditions cond;
    uint32_t sent = 0, dropped = 0;
    struct Port { SimNet* net; uint64_t address; };

    static void send(void* ctx, uint64_t to, const uint8_t* data, int size) {
        Port* p = static_cast<Port*>(ctx);
        p->net->post(p->address, to, data, size);
    }
    void post(uint64_t from, uint64_t to, const uint8_t* data, int size) {
        ++sent;
        const int copies = rnd(rng_) < cond.duplicate ? 2 : 1;
        for (int i = 0; i < copies; ++i) {
            if (rnd(rng_) < cond.loss) { ++dropped; continue; }
            mail_.push_back({now_ + cond.latency + cond.jitter * (double)rnd(rng_), from, to, {data, data + size}});
        }
    }
    template <class Fn>
    void deliver(double now, Fn&& fn) {
        now_ = now;
        for (size_t i = 0; i < mail_.size();) {
            if (mail_[i].due > now) { ++i; continue; }
            Mail m = std::move(mail_[i]);
            mail_[i] = std::move(mail_.back());
            mail_.pop_back();
            fn(m.from, m.to, m.data);
        }
    }

private:
    struct Mail { double due; uint64_t from, to; std::vector<uint8_t> data; };
    std::vector<Mail> mail_;
    uint32_t rng_;
    double now_ = 0;
};

// Synthetic player: changes its mind several times a second, as people do.
inline PlayerInput botInput(int player, uint32_t t) {
    uint32_t s = mixSeed(t / 11, 500u + (uint32_t)player);
    float x = rnd(s) * 2 - 1, y = rnd(s) * 2 - 1, b = rnd(s);
    x = x * 0.7f + (player ? -0.3f : 0.3f);
    return makeInput(x, y, (uint8_t)(PlayerInput::Manual | (b < 0.12f ? PlayerInput::Shoot : b < 0.3f ? PlayerInput::Pass : 0)));
}
}  // namespace fp
