#include <cstdio>
#include <memory>
#include "forkpoint/multiverse.h"
#include "forkpoint/timeline.h"
using namespace fp;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

// Hash of a 60 s match from seed 7. Every compiler, flag set and CPU must agree.
static constexpr uint64_t kGolden = 0x9a235e2994ef6363ull;

static Command input(uint32_t t, int player) {
    uint32_t s = mixSeed(t / 12, 77u + player);
    Command c;
    c.active = 1;
    c.slot = player ? 9.0f : 3.0f;
    c.ax = rnd(s) * 2 - 1;
    c.ay = rnd(s) * 2 - 1;
    c.release = rnd(s) < 0.2f;
    c.aimx = player ? -26.0f : 26.0f;
    c.speed = 30;
    return c;
}

int main() {
    {  // 1. same start, same end, on every platform
        World a = makeWorld(7), b = a;
        for (int i = 0; i < 3600; ++i) step(a);
        for (int i = 0; i < 3600; ++i) step(b);
        CHECK(hashWorld(a) == hashWorld(b));
        CHECK(hashWorld(a) == kGolden);
        std::printf("60 s match hash: %016llx  score %d-%d\n", (unsigned long long)hashWorld(a), (int)a.score[0], (int)a.score[1]);
    }
    {  // 2. nobody leaves the rink, nothing becomes NaN, over 40 matches
        bool ok = true;
        for (uint32_t s = 1; s <= 40; ++s) {
            World w = makeWorld(s);
            for (int i = 0; i < 3600; ++i) {
                step(w);
                for (int b = 0; b < kBodies; ++b)
                    ok &= std::fabs(w.px[b]) <= kHalfLen && std::fabs(w.py[b]) <= kHalfWid && std::fabs(w.vx[b]) < 60 && std::fabs(w.vy[b]) < 60;
                ok &= w.carrier >= -1 && w.carrier < kSkaters;
            }
        }
        CHECK(ok);
    }
    Jobs one(1), many(4);
    auto A = std::make_unique<Multiverse>(), B = std::make_unique<Multiverse>();
#if FP_HAS_WIDE8
    {  // 3. eight-at-once is bit-identical to one-at-a-time
        int bad = 0;
        World w = makeWorld(3);
        for (int r = 0; r < 40; ++r) {
            for (int i = 0; i < 97; ++i) step(w);
            int slot = w.carrier >= 0 ? (int)w.carrier : r % 12;
            A->run<Wide1>(w, slot, r, 120, true, one);
            B->run<Wide8>(w, slot, r, 120, true, one);
            for (int f = 0; f < kFutures; ++f) {
                const Future &x = A->futures[f], &y = B->futures[f];
                bad += x.hash != y.hash || x.value != y.value || x.goal != y.goal || x.traceLen != y.traceLen ||
                       std::memcmp(x.x, y.x, 4 * x.traceLen) || std::memcmp(x.y, y.y, 4 * x.traceLen);
            }
        }
        CHECK(bad == 0);
        std::printf("scalar vs AVX2: %d futures compared, %d differ\n", 40 * kFutures, bad);
    }
#endif
    {  // 4. thread count never changes the answer
        World w = makeWorld(5);
        for (int i = 0; i < 200; ++i) step(w);
        bool same = true;
        for (int r = 0; r < 200; ++r) {
            A->run<Widest>(w, r % 12, r, 20, false, one);
            B->run<Widest>(w, r % 12, r, 20, false, many);
            for (int f = 0; f < kFutures; ++f) same &= A->futures[f].hash == B->futures[f].hash;
            same &= A->best == B->best;
        }
        CHECK(same);
    }
    {  // 5. rollback: late inputs converge on the world where they were on time
        const int delay = 9;  // 150 ms
        auto truth = std::make_unique<Timeline<128>>(makeWorld(11));
        auto peer = std::make_unique<Timeline<128>>(makeWorld(11));
        bool diverged = false;
        for (uint32_t t = 0; t < 1800; ++t) {
            truth->advance({{input(t, 0), input(t, 1)}});
            Command guess = t >= (uint32_t)delay ? input(t - delay, 1) : Command{};  // predict: "still doing that"
            peer->advance({{input(t, 0), guess}});
            diverged |= hashWorld(truth->live()) != hashWorld(peer->live());
            if (t >= (uint32_t)delay) CHECK(peer->amend(t - delay, 1, input(t - delay, 1)));
        }
        for (uint32_t t = 1800 - delay; t < 1800; ++t) peer->amend(t, 1, input(t, 1));
        CHECK(diverged);  // otherwise this test proves nothing
        CHECK(hashWorld(truth->live()) == hashWorld(peer->live()));
        CHECK(!peer->amend(10, 1, {}));    // too old
        CHECK(!peer->amend(9999, 1, {}));  // the future
    }
    {  // 6. rewind, change nothing, replay: same future
        auto tl = std::make_unique<Timeline<300>>(makeWorld(21));
        for (int i = 0; i < 500; ++i) tl->advance({});
        uint64_t h = hashWorld(tl->live());
        CHECK(tl->rewind(250));
        CHECK(tl->live().tick == 250);
        while (tl->live().tick < 500) tl->advance({});
        CHECK(hashWorld(tl->live()) == h);
        CHECK(!tl->rewind(100));
    }
    {  // 7. hostile input cannot corrupt the world
        World w = makeWorld(9);
        const float bad[] = {NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 0, 1};
        uint32_t s = 99;
        auto pick = [&] { return bad[(int)(rnd(s) * 7)]; };
        bool ok = true;
        for (int i = 0; i < 20000; ++i) {
            Command c{1, rnd(s) < 0.5f ? 3.0f : pick(), pick(), pick(), pick(), pick(), pick(), pick()};
            if (rnd(s) < 0.5f && w.carrier >= 0) c.slot = w.carrier;
            step(w, {{c, c}});
            for (int b = 0; b < kBodies; ++b) ok &= std::fabs(w.px[b]) <= kHalfLen && std::fabs(w.vx[b]) < 60 && std::fabs(w.vy[b]) < 60;
        }
        CHECK(ok);
    }
    {  // 8. a flipped bit is caught by the state hash
        World w = makeWorld(1), t = w;
        for (int i = 0; i < kWords * 32; ++i) {
            t = w;
            reinterpret_cast<unsigned char*>(&t)[i / 8] ^= (unsigned char)(1u << (i % 8));
            if (hashWorld(t) == hashWorld(w)) CHECK(false);
        }
        CHECK(true);
    }
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
