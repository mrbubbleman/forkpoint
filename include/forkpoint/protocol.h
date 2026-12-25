// Wire format and connection logic. Knows nothing about sockets: bytes in,
// bytes out, with the clock passed in. So tests can run it on a fake network.
#pragma once
#include <optional>
#include "rollback.h"

namespace fp {
constexpr uint32_t kMagic = 0x324b5046;  // "FPK2" on the wire
constexpr int kMaxPacket = 320;

// Explicit little-endian, never a struct memcpy: padding and byte order are not portable.
class Writer {
public:
    uint8_t buf[kMaxPacket];
    int size = 0;
    template <class T>
    void put(T v) {
        for (size_t i = 0; i < sizeof(T); ++i) buf[size++] = (uint8_t)((uint64_t)v >> (8 * i));
    }
};
class Reader {
public:
    Reader(const uint8_t* p, int n) : p_(p), left_(n) {}
    template <class T>
    T get() {
        if (left_ < (int)sizeof(T)) { bad_ = true; left_ = 0; return T{}; }
        uint64_t v = 0;
        for (size_t i = 0; i < sizeof(T); ++i) v |= (uint64_t)p_[i] << (8 * i);
        p_ += sizeof(T);
        left_ -= (int)sizeof(T);
        return (T)v;
    }
    bool finished() const { return !bad_ && left_ == 0; }  // reject trailing junk too
private:
    const uint8_t* p_;
    int left_;
    bool bad_ = false;
};

// SipHash-2-4 of two words: a keyed hash that outsiders cannot forge.
inline uint64_t sip(uint64_t k0, uint64_t k1, uint64_t a, uint64_t b) {
    uint64_t v0 = k0 ^ 0x736f6d6570736575ull, v1 = k1 ^ 0x646f72616e646f6dull;
    uint64_t v2 = k0 ^ 0x6c7967656e657261ull, v3 = k1 ^ 0x7465646279746573ull;
    auto rot = [](uint64_t x, int n) { return x << n | x >> (64 - n); };
    auto round = [&] {
        v0 += v1; v1 = rot(v1, 13) ^ v0; v0 = rot(v0, 32);
        v2 += v3; v3 = rot(v3, 16) ^ v2;
        v0 += v3; v3 = rot(v3, 21) ^ v0;
        v2 += v1; v1 = rot(v1, 17) ^ v2; v2 = rot(v2, 32);
    };
    for (uint64_t m : {a, b, (uint64_t)16 << 56}) { v3 ^= m; round(); round(); v0 ^= m; }
    v2 ^= 0xff;
    for (int i = 0; i < 4; ++i) round();
    return v0 ^ v1 ^ v2 ^ v3;
}

// Do both builds compute the same hockey? Costs well under a millisecond.
inline uint64_t buildFingerprint() {
    World w = makeWorld(7);
    for (int i = 0; i < 600; ++i) step(w);
    return hashWorld(w);
}

class Peer {
public:
    enum class State { Listening, Joining, Playing, Desynced, Lost, Incompatible };
    struct Entropy { uint64_t k0, k1; };  // from the OS; never a constant outside tests
    using Send = void (*)(void* ctx, uint64_t to, const uint8_t* data, int size);

    static Peer host(Entropy e, Send s, void* ctx) { return Peer(true, 0, e, s, ctx); }
    static Peer join(uint64_t address, Entropy e, Send s, void* ctx) { return Peer(false, address, e, s, ctx); }

    State state() const { return state_; }
    int player() const { return host_ ? 0 : 1; }
    const Rollback* game() const { return game_ ? &*game_ : nullptr; }
    Rollback* gameForTest() { return game_ ? &*game_ : nullptr; }
    float rttMs() const { return rtt_; }
    uint32_t stalls() const { return stalls_; }
    uint32_t hashesMatched() const { return matched_; }
    int lead() const { return (advantage() - remoteAdvantage_) / 2; }

    // Call often. `now` is seconds on any monotonic clock.
    void update(double now, PlayerInput input) {
        if (state_ == State::Joining && now >= next_) {
            sendHello();
            next_ = now + 0.25;
        }
        if (state_ != State::Playing) return;
        if (now - heard_ > 5.0) { state_ = State::Lost; return; }
        for (int burst = 0; now >= next_ && burst < 5; ++burst) {
            if (game_->canAdvance()) game_->advance(input);
            else ++stalls_;
            sendInputs(now);
            // Whoever is ahead runs up to 10% slow until the two clocks agree.
            const int ahead = lead();
            next_ += (1.0 / kTickRate) * (1.0 + (ahead > 0 ? vmin(0.02f * (float)ahead, 0.1f) : 0.0f));
        }
        if (now - next_ > 0.25) next_ = now;  // came back from a debugger or sleep: do not fast-forward
    }

    void receive(uint64_t from, const uint8_t* data, int size, double now) {
        if (size < 5 || size > kMaxPacket) return;
        Reader r(data, size);
        if (r.get<uint32_t>() != kMagic) return;
        switch (r.get<uint8_t>()) {
            case Hello: return onHello(from, r);
            case Welcome: return onWelcome(from, r, now);
            case Inputs: return onInputs(from, r, now);
            default: return;
        }
    }

private:
    enum Type : uint8_t { Hello = 1, Welcome = 2, Inputs = 3 };
    Peer(bool host, uint64_t address, Entropy e, Send s, void* ctx)
        : host_(host), state_(host ? State::Listening : State::Joining), remote_(address), key_(e),
          fingerprint_(buildFingerprint()), send_(s), ctx_(ctx) {}

    Writer begin(Type t) const {
        Writer w;
        w.put(kMagic);
        w.put((uint8_t)t);
        return w;
    }
    void emit(uint64_t to, const Writer& w) const { send_(ctx_, to, w.buf, w.size); }

    // Hello carries padding so that the reply is never larger than the request:
    // the host cannot be used to amplify traffic at a forged address.
    void sendHello() const {
        Writer w = begin(Hello);
        w.put(key_.k0);
        w.put(fingerprint_);
        w.put((uint64_t)0);
        emit(remote_, w);
    }
    // The host remembers nothing about a stranger. The token is a keyed hash of their
    // address, so only someone who really receives mail there can send a valid one back.
    uint64_t tokenFor(uint64_t from, uint64_t nonce) const { return sip(key_.k0, key_.k1, from, nonce); }

    void onHello(uint64_t from, Reader& r) {
        const uint64_t nonce = r.get<uint64_t>();
        r.get<uint64_t>();  // the joiner compares fingerprints
        r.get<uint64_t>();
        if (!host_ || !r.finished() || (state_ != State::Listening && from != remote_)) return;
        Writer w = begin(Welcome);
        w.put(nonce);
        w.put(fingerprint_);
        w.put(tokenFor(from, nonce));
        emit(from, w);
    }
    void onWelcome(uint64_t from, Reader& r, double now) {
        const uint64_t nonce = r.get<uint64_t>(), print = r.get<uint64_t>(), token = r.get<uint64_t>();
        if (state_ != State::Joining || from != remote_ || !r.finished() || nonce != key_.k0) return;
        if (print != fingerprint_) { state_ = State::Incompatible; return; }
        token_ = token;
        start((uint32_t)token, now);  // the token also seeds the match
    }
    void start(uint32_t seed, double now) {
        game_.emplace(seed, player());
        state_ = State::Playing;
        next_ = heard_ = now;
    }

    void sendInputs(double now) {
        const Rollback& g = *game_;
        Writer w = begin(Inputs);
        w.put(token_);
        w.put(host_ ? (uint64_t)0 : key_.k0);
        w.put(g.tick());
        w.put((int16_t)advantage());
        w.put(g.remoteHave());
        w.put(ms(now));
        w.put(echo_);
        w.put((uint16_t)(echo_ ? vmin((float)(now - heard_) * 1000.0f, 60000.0f) : 0.0f));
        const uint32_t ht = g.latestHashTick();
        uint64_t h = 0;
        g.confirmedHash(ht, h);
        w.put(ht);
        w.put(h);
        // Every packet repeats all inputs the other side has not acknowledged.
        // A lost packet costs nothing if the next one arrives.
        const uint32_t n = g.localHave() - acked_;
        const uint8_t count = (uint8_t)(n > kMaxInputs ? kMaxInputs : n);
        w.put(acked_);
        w.put(count);
        for (uint32_t t = acked_; t < acked_ + count; ++t) {
            const PlayerInput in = g.localInput(t);
            w.put((uint8_t)in.ax);
            w.put((uint8_t)in.ay);
            w.put(in.buttons);
        }
        emit(remote_, w);
    }

    void onInputs(uint64_t from, Reader& r, double now) {
        const uint64_t token = r.get<uint64_t>(), nonce = r.get<uint64_t>();
        const uint32_t tick = r.get<uint32_t>();
        const int16_t adv = r.get<int16_t>();
        const uint32_t ack = r.get<uint32_t>(), sent = r.get<uint32_t>(), echo = r.get<uint32_t>();
        const uint16_t held = r.get<uint16_t>();
        const uint32_t hashTick = r.get<uint32_t>();
        const uint64_t hash = r.get<uint64_t>();
        const uint32_t first = r.get<uint32_t>();
        const uint8_t count = r.get<uint8_t>();
        if (count > kMaxInputs) return;
        PlayerInput in[kMaxInputs];
        for (int i = 0; i < count; ++i) {
            in[i].ax = (int8_t)r.get<uint8_t>();
            in[i].ay = (int8_t)r.get<uint8_t>();
            in[i].buttons = r.get<uint8_t>();
            if (in[i].buttons & ~PlayerInput::AllButtons || in[i].ax == -128 || in[i].ay == -128) return;
        }
        if (!r.finished()) return;  // nothing above has touched our state

        if (state_ == State::Listening) {  // first proof that the joiner can hear us
            if (token != tokenFor(from, nonce)) return;
            remote_ = from;
            token_ = token;
            start((uint32_t)token, now);
        }
        if (state_ != State::Playing || from != remote_ || token != token_) return;

        heard_ = now;
        echo_ = sent;
        if (echo) {
            const float rtt = (float)(int32_t)(ms(now) - echo) - (float)held;
            if (rtt >= 0 && rtt < 10000) rtt_ = rtt_ < 0 ? rtt : rtt_ * 0.9f + rtt * 0.1f;
        }
        if (tick > remoteTick_ && tick < game_->tick() + Rollback::kRing) {
            remoteTick_ = tick;
            remoteAdvantage_ = adv;
        }
        if (ack > acked_ && ack <= game_->localHave()) acked_ = ack;
        for (uint32_t i = 0; i < count; ++i) game_->addRemote(first + i, in[i]);
        game_->repair();

        // Compare the past. Ours may lag behind theirs, so keep one until we catch up.
        if (hashTick > pendingTick_ && hash) {
            if (!pendingHash_ || hashTick <= game_->latestHashTick()) { pendingTick_ = hashTick; pendingHash_ = hash; }
        }
        uint64_t ours;
        if (pendingHash_ && game_->confirmedHash(pendingTick_, ours)) {
            if (ours != pendingHash_) state_ = State::Desynced;
            else ++matched_;
            pendingHash_ = 0;
        }
    }
    int advantage() const { return game_ ? (int)(game_->tick() - remoteTick_) : 0; }
    static uint32_t ms(double now) { return (uint32_t)(uint64_t)(now * 1000.0) | 1u; }

    static constexpr uint32_t kMaxInputs = 64;
    bool host_;
    State state_;
    uint64_t remote_;
    Entropy key_;
    uint64_t fingerprint_, token_ = 0;
    Send send_;
    void* ctx_;
    std::optional<Rollback> game_;
    double next_ = 0, heard_ = 0;
    float rtt_ = -1;
    uint32_t echo_ = 0, acked_ = 0, remoteTick_ = 0, stalls_ = 0, matched_ = 0, pendingTick_ = 0;
    uint64_t pendingHash_ = 0;
    int remoteAdvantage_ = 0;
};
}  // namespace fp
