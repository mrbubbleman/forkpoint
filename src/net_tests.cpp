#include <cstdio>
#include <memory>
#include "forkpoint/simnet.h"
using namespace fp;
static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
using S = Peer::State;

struct Pair {
    SimNet net;
    SimNet::Port pa{&net, 100}, pb{&net, 200};
    Peer a, b;
    double now = 1, drift = 1;
    explicit Pair(uint32_t seed)
        : net(seed), a(Peer::host({seed * 77ull + 1, 2}, SimNet::send, &pa)), b(Peer::join(100, {seed * 99ull + 5, 4}, SimNet::send, &pb)) {}
    static PlayerInput in(const Peer& p) { return botInput(p.player(), (p.game() ? p.game()->tick() : 0) + Rollback::kDelay); }
    double clockB() const { return 1 + (now - 1) * drift; }
    void run(double seconds) {
        for (int i = 0; i < (int)(seconds * 500); ++i) {
            now += 0.002;
            net.deliver(now, [&](uint64_t from, uint64_t to, const std::vector<uint8_t>& d) {
                if (to == 100) a.receive(from, d.data(), (int)d.size(), now);
                if (to == 200) b.receive(from, d.data(), (int)d.size(), clockB());
            });
            a.update(now, in(a));
            b.update(clockB(), in(b));
        }
    }
};
// The referee: replay both players' intended inputs with no network at all.
static uint64_t referee(uint32_t seed, uint32_t ticks) {
    World w = makeWorld(seed);
    for (uint32_t t = 0; t < ticks; ++t) {
        PlayerInput a, b;
        if (t >= Rollback::kDelay) { a = botInput(0, t); b = botInput(1, t); }
        stepPlayers(w, a, b);
    }
    return hashWorld(w);
}

int main() {
    struct Case { const char* name; NetConditions c; double drift; };
    const Case cases[] = {
        {"perfect", {}, 1},
        {"cable, 40 ms", {.020, .002, 0, 0}, 1},
        {"wifi, 100 ms, 3% loss", {.045, .010, .03f, .01f}, 1},
        {"bad, 200 ms, 10% loss", {.090, .020, .10f, .05f}, 1},
        {"awful, 300 ms, 25% loss", {.130, .040, .25f, .10f}, 1},
        {"clocks drift 1%", {.045, .010, .03f, 0}, 1.01},
    };
    std::printf("%-26s %7s %10s %8s %8s %8s %7s\n", "60 s on this network", "ticks", "rollbacks", "deepest", "replayed", "stalls", "hashes");
    uint32_t seed = 1;
    for (const Case& c : cases) {
        auto p = std::make_unique<Pair>(seed++);
        p->net.cond = c.c;
        p->drift = c.drift;
        p->run(60);
        CHECK(p->a.state() == S::Playing && p->b.state() == S::Playing);
        if (!p->a.game() || !p->b.game()) continue;
        const Rollback &ga = *p->a.game(), &gb = *p->b.game();
        const auto& st = ga.stats();
        std::printf("%-26s %7u %10u %8u %8u %8u %7u\n", c.name, ga.tick(), st.rollbacks, st.deepest, st.replayed, p->a.stalls() + p->b.stalls(), p->a.hashesMatched());
        CHECK(ga.tick() > 3000);
        CHECK(p->a.hashesMatched() > 50 && p->b.hashesMatched() > 50);
        CHECK(ga.tick() < gb.tick() + 12 && gb.tick() < ga.tick() + 12);
        const uint32_t t = ga.latestHashTick() < gb.latestHashTick() ? ga.latestHashTick() : gb.latestHashTick();
        uint64_t ha = 0, hb = 0;
        CHECK(ga.confirmedHash(t, ha) && gb.confirmedHash(t, hb) && ha == hb);
        CHECK(ha == referee((uint32_t)sip((uint64_t)(seed - 1) * 77 + 1, 2, 200, (uint64_t)(seed - 1) * 99 + 5), t));
    }
    {  // entry 16 of the reference SipHash-2-4 test table: key and message 00..0f
        CHECK(sip(0x0706050403020100ull, 0x0f0e0d0c0b0a0908ull, 0x0706050403020100ull, 0x0f0e0d0c0b0a0908ull) == 0x3f2acc7f57c29bdbull);
    }
    {  // a flipped bit in one player's world is noticed
        auto p = std::make_unique<Pair>(50);
        p->net.cond = {.04, 0, 0, 0};
        p->run(5);
        p->b.gameForTest()->corruptForTest().score[1] += 1;
        p->run(2);
        CHECK(p->a.state() == S::Desynced || p->b.state() == S::Desynced);
    }
    {  // total blackout: stall instead of guessing forever, recover if short, give up if long
        auto p = std::make_unique<Pair>(51);
        p->net.cond = {.03, 0, 0, 0};
        p->run(5);
        p->net.cond.loss = 1.1f;
        p->run(2);
        CHECK(p->a.game()->tick() - p->a.game()->remoteHave() == Rollback::kMaxPredict);
        const uint32_t frozen = p->a.game()->tick();
        p->net.cond.loss = 0;
        p->run(5);
        CHECK(p->a.state() == S::Playing && p->a.game()->tick() > frozen + 200 && p->a.hashesMatched() > 10);
        p->net.cond.loss = 1.1f;
        p->run(6);
        CHECK(p->a.state() == S::Lost && p->b.state() == S::Lost);
    }
    {  // attackers: a stranger with garbage, and a stranger replaying real packets
        auto p = std::make_unique<Pair>(52);
        p->net.cond = {.03, .005, .02f, 0};
        uint32_t s = 9;
        std::vector<std::vector<uint8_t>> seen;
        for (int i = 0; i < 20000; ++i) {
            p->now += 0.002;
            p->net.deliver(p->now, [&](uint64_t from, uint64_t to, const std::vector<uint8_t>& d) {
                if (seen.size() < 400) seen.push_back(d);
                (to == 100 ? p->a : p->b).receive(from, d.data(), (int)d.size(), p->now);
            });
            p->a.update(p->now, Pair::in(p->a));
            p->b.update(p->now, Pair::in(p->b));
            if (seen.empty()) continue;
            auto junk = seen[(size_t)(rnd(s) * (float)seen.size())];
            for (int k = 0; k < 3; ++k) junk[(size_t)(rnd(s) * (float)junk.size())] ^= (uint8_t)(1 + rnd(s) * 254);
            p->a.receive(666, junk.data(), (int)junk.size(), p->now);
            p->b.receive(666, junk.data(), (int)junk.size(), p->now);
        }
        CHECK(p->a.state() == S::Playing && p->b.state() == S::Playing && p->a.hashesMatched() > 30);
    }
    {  // a malicious opponent: valid token and address, mangled contents. We may desync, never crash.
        uint32_t s = 5;
        for (int round = 0; round < 30; ++round) {
            auto p = std::make_unique<Pair>(60 + round);
            p->net.cond = {.01, 0, 0, 0};
            for (int i = 0; i < 4000; ++i) {
                p->now += 0.002;
                p->net.deliver(p->now, [&](uint64_t from, uint64_t to, std::vector<uint8_t> d) {
                    if (to == 100 && d.size() > 21 && rnd(s) < 0.5f)
                        for (int k = 0; k < 4; ++k) d[21 + (size_t)(rnd(s) * (float)(d.size() - 21))] = (uint8_t)(rnd(s) * 256);
                    if (rnd(s) < 0.1f) d.resize((size_t)(rnd(s) * (float)d.size()));
                    (to == 100 ? p->a : p->b).receive(from, d.data(), (int)d.size(), p->now);
                });
                p->a.update(p->now, Pair::in(p->a));
                p->b.update(p->now, Pair::in(p->b));
            }
            if (p->a.game()) {
                const World& w = p->a.game()->world();
                for (int b = 0; b < kBodies; ++b) CHECK(std::fabs(w.px[b]) <= kHalfLen && std::fabs(w.py[b]) <= kHalfWid);
            }
        }
    }
    {  // hello never gets back more bytes than it sent, and strangers cost the host no memory
        struct Tap { int bytes = 0; } tap;
        Peer h = Peer::host({1, 2}, [](void* c, uint64_t, const uint8_t*, int n) { static_cast<Tap*>(c)->bytes = n; }, &tap);
        struct Hi { uint8_t d[kMaxPacket]; int n = 0; } hi;
        Peer j = Peer::join(1, {3, 4}, [](void* c, uint64_t, const uint8_t* d, int n) { auto* x = static_cast<Hi*>(c); std::memcpy(x->d, d, (size_t)n); x->n = n; }, &hi);
        j.update(1, {});
        CHECK(hi.n > 0);
        h.receive(5, hi.d, hi.n, 1);
        CHECK(tap.bytes > 0 && tap.bytes <= hi.n && h.state() == S::Listening);
    }
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
