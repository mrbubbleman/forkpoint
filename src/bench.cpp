#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>
#include "forkpoint/multiverse.h"
#include "forkpoint/timeline.h"
using namespace fp;
using Clock = std::chrono::steady_clock;
static volatile uint64_t sink;

template <class Fn>
static double medianNs(int reps, Fn&& fn) {
    std::vector<double> v;
    for (int i = 0; i < reps; ++i) {
        auto a = Clock::now();
        fn();
        v.push_back(std::chrono::duration<double, std::nano>(Clock::now() - a).count());
    }
    std::nth_element(v.begin(), v.begin() + reps / 2, v.end());
    return v[reps / 2];
}

int main() {
    World root = makeWorld(3);
    while (!(root.carrier >= 1 && root.carrier < 6 && root.px[kPuck] > 5)) step(root);
    const int slot = (int)root.carrier;
    std::printf("world size            %zu bytes\n", sizeof(World));

    std::vector<World> pool(4096);
    double fork = medianNs(301, [&] {
        for (auto& w : pool) { w = root; w.tick += 1; }
        sink = sink + pool[sink % 4096].tick;
    }) / 4096;
    std::printf("fork one universe     %.1f ns\n", fork);

    World w = root;
    double tick = medianNs(301, [&] { for (int i = 0; i < 600; ++i) step(w); sink = sink + w.tick; }) / 600;
    std::printf("one tick, scalar      %.0f ns\n", tick);

    auto mv = std::make_unique<Multiverse>();
    auto search = [&](const char* name, auto width, Jobs& jobs, int ticks) {
        uint32_t salt = 1;
        double ns = medianNs(201, [&] { mv->run<decltype(width)>(root, slot, salt++, ticks, false, jobs); sink = sink + mv->best; });
        std::printf("256 futures x %2d      %6.2f ms  (%4.0f ns/universe-tick)  %s, %d thread%s\n", ticks, ns / 1e6,
                    ns / (256.0 * ticks), name, jobs.width(), jobs.width() > 1 ? "s" : "");
    };
    Jobs one(1), hw;
    search("scalar", Wide1{}, one, 30);
#if FP_HAS_WIDE8
    search("AVX2", Wide8{}, one, 30);
    if (hw.width() > 1) search("AVX2", Wide8{}, hw, 30);
    search("AVX2", Wide8{}, one, 60);
    if (hw.width() > 1) search("AVX2", Wide8{}, hw, 60);
#endif
    auto tl = std::make_unique<Timeline<128>>(root);
    for (int i = 0; i < 100; ++i) tl->advance({});
    double rb = medianNs(301, [&] { tl->amend(tl->live().tick - 9, 0, {}); sink = sink + tl->live().rng; });
    std::printf("roll back 9 ticks     %.1f us  (150 ms late input)\n", rb / 1000);
}
