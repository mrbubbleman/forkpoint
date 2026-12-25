// The whole match is one flat block of 32-bit words: no pointers, no padding.
// Forking a universe is a struct copy. Widening it to eight universes is a
// transpose: word i of universe L becomes lane L of wide word i.
#pragma once
#include <type_traits>
#include "simd.h"

namespace fp {
constexpr int kPerTeam = 6, kSkaters = 12, kPuck = 12, kBodies = 13;
constexpr int kTickRate = 60;
constexpr float kDt = 1.0f / 60.0f;
constexpr float kHalfLen = 30.0f, kHalfWid = 13.0f, kCorner = 8.5f;
constexpr float kGoalX = 26.0f, kGoalHalf = 0.915f;

template <class B>
struct WorldT {
    using F = typename B::F;
    using U = typename B::U;
    U tick, rng;
    F score[2];
    F carrier;  // skater holding the puck, or -1
    F px[kBodies], py[kBodies], vx[kBodies], vy[kBodies];
    F fx[kSkaters], fy[kSkaters];  // facing
    F cool[kSkaters];              // ticks until a skater may touch the puck
};
using World = WorldT<Wide1>;
constexpr int kWords = sizeof(World) / 4;
static_assert(std::is_trivially_copyable_v<World>);
static_assert(std::has_unique_object_representations_v<World> || sizeof(World) == 4 * (5 + 4 * kBodies + 3 * kSkaters),
              "World must have no padding: we hash its bytes");

template <class B>
inline void broadcast(const World& w, WorldT<B>& out) {
    if constexpr (B::lanes == 1) out = w;
#if FP_HAS_WIDE8
    else {
        const int* s = reinterpret_cast<const int*>(&w);
        auto* d = reinterpret_cast<__m256i*>(&out);
        for (int i = 0; i < kWords; ++i) _mm256_store_si256(d + i, _mm256_set1_epi32(s[i]));
    }
#endif
}
template <class B>
inline World extract(const WorldT<B>& w, int lane) {
    World o;
    const char* s = reinterpret_cast<const char*>(&w);
    char* d = reinterpret_cast<char*>(&o);
    for (int i = 0; i < kWords; ++i) std::memcpy(d + 4 * i, s + 4 * (i * B::lanes + lane), 4);
    return o;
}

inline uint64_t hashWorld(const World& w) {
    uint64_t h = 0xcbf29ce484222325ull;
    const char* p = reinterpret_cast<const char*>(&w);
    for (int i = 0; i < kWords; ++i) {
        uint32_t x;
        std::memcpy(&x, p + 4 * i, 4);
        h = (h ^ x) * 0x100000001b3ull;
        h ^= h >> 29;
    }
    return h;
}
inline uint32_t mixSeed(uint32_t a, uint32_t b) {
    uint32_t x = a ^ (b * 0x9e3779b9u + 0x7f4a7c15u);
    x = (x ^ (x >> 16)) * 0x85ebca6bu;
    x = (x ^ (x >> 13)) * 0xc2b2ae35u;
    x ^= x >> 16;
    return x ? x : 1u;
}
// Faceoff spots for team 0, attacking +x. Team 1 is mirrored. Index 0 is the goalie.
constexpr float kFaceX[6] = {-25.2f, -11.0f, -11.0f, -3.0f, -1.6f, -3.0f};
constexpr float kFaceY[6] = {0.0f, -5.0f, 5.0f, -7.0f, 0.0f, 7.0f};

inline World makeWorld(uint32_t seed) {
    World w;
    std::memset(&w, 0, sizeof w);
    w.rng = mixSeed(seed, 1);
    w.carrier = -1;
    for (int i = 0; i < kSkaters; ++i) {
        float s = i < 6 ? 1.0f : -1.0f;
        w.px[i] = s * kFaceX[i % 6];
        w.py[i] = s * kFaceY[i % 6];
        w.fx[i] = s;
    }
    w.vy[kPuck] = (rnd(w.rng) - 0.5f) * 8.0f;
    return w;
}
}  // namespace fp
