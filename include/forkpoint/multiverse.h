// Fork the live world into 32 plans x 8 kinds of luck = 256 futures, run them
// all, and pick the plan that turns out best on average.
#pragma once
#include "jobs.h"
#include "sim.h"

namespace fp {
constexpr int kPlans = 32, kLuck = 8, kFutures = kPlans * kLuck;
constexpr int kTraceEvery = 3, kMaxTrace = 41;

struct Future {
    float value;     // for the searching team
    float goal;      // +1 scored, -1 conceded, 0 neither
    uint64_t hash;   // final state, for determinism checks
    int traceLen;
    float x[kMaxTrace], y[kMaxTrace];  // puck path
};

inline Plan makePlan(int p, int slot) {
    static constexpr float h = 0.70710678f;
    static constexpr float dx[8] = {1, h, 0, -h, -1, -h, 0, h}, dy[8] = {0, h, 1, h, 0, -h, -1, -h};
    const float s = slot < 6 ? 1.0f : -1.0f;
    const int d = p % 8;
    Plan q;
    q.slot = slot;
    q.dirx = dx[d] * s;
    q.diry = dy[d] * s;
    switch (p / 8) {
        case 0: q.kind = Plan::Shoot; q.delay = d == 0 ? 0 : 14; q.aimy = -0.72f; break;
        case 1: q.kind = Plan::Shoot; q.delay = d == 0 ? 0 : 14; q.aimy = 0.72f; break;
        case 2: {  // four teammates, now or after a short skate
            int k = 1 + d % 4;
            if (k >= slot % 6 && slot % 6 != 0) ++k;
            q.kind = Plan::Pass;
            q.mate = slot / 6 * 6 + k;
            q.delay = d < 4 ? 0 : 14;
            break;
        }
        default: q.kind = Plan::Carry; q.delay = 24; break;
    }
    return q;
}
// Futures get fresh luck. Reusing the live world's RNG would let the AI read
// tomorrow's dice, which is cheating.
inline uint32_t futureSeed(uint32_t salt, int plan, int luck) { return mixSeed(salt, 1000u + (uint32_t)(plan * kLuck + luck)); }

// Runs B::lanes futures of one plan, starting at `luck`.
template <class B>
void runFutures(const World& root, const Plan& plan, uint32_t salt, int p, int luck, int ticks, bool trace, Future* out) {
    using F = typename B::F;
    alignas(32) WorldT<B> w;
    broadcast(root, w);
    alignas(32) uint32_t seeds[B::lanes];
    for (int l = 0; l < B::lanes; ++l) seeds[l] = futureSeed(salt, p, luck + l);
    std::memcpy(&w.rng, seeds, sizeof seeds);

    const int us = plan.slot / 6;
    F goal = 0.0f;
    IntentT<B> in;
    int n = 0;
    alignas(32) float tmp[B::lanes];
    auto spill = [&](const F& v) { std::memcpy(tmp, &v, sizeof tmp); };
    for (int t = 0; t < ticks; ++t) {
        if (trace && t % kTraceEvery == 0 && n < kMaxTrace) {
            spill(w.px[kPuck]);
            for (int l = 0; l < B::lanes; ++l) out[l].x[n] = tmp[l];
            spill(w.py[kPuck]);
            for (int l = 0; l < B::lanes; ++l) out[l].y[n] = tmp[l];
            spill(goal);
            for (int l = 0; l < B::lanes; ++l) if (tmp[l] == 0.0f) out[l].traceLen = n + 1;
            ++n;
        }
        policy(w, in);
        applyPlan(w, plan, t, in);
        physics(w, in);
        auto open = goal == F(0.0f);  // the first goal settles a future
        F delta = (w.score[us] - F(root.score[us])) - (w.score[1 - us] - F(root.score[1 - us]));
        goal = sel(open, delta, goal);
    }
    auto ours = us ? (w.carrier >= F(6.0f)) : ((w.carrier >= F(0.0f)) & (w.carrier < F(6.0f)));
    auto loose = w.carrier < F(0.0f);
    F keep = sel(ours, F(0.06f), sel(loose, F(0.0f), F(-0.06f)));
    F ground = w.px[kPuck] * F((us ? -1.0f : 1.0f) * 0.12f / kGoalX);
    F value = sel(goal == F(0.0f), keep + ground, goal);
    spill(value);
    for (int l = 0; l < B::lanes; ++l) out[l].value = tmp[l];
    spill(goal);
    for (int l = 0; l < B::lanes; ++l) {
        out[l].goal = tmp[l];
        out[l].hash = hashWorld(extract(w, l));
        if (!trace) out[l].traceLen = 0;
    }
}

struct Multiverse {
    Future futures[kFutures];
    float planValue[kPlans];
    int best = 0;

    // The result does not depend on thread count: each job writes its own slots.
    template <class B>
    void run(const World& root, int slot, uint32_t salt, int ticks, bool trace, Jobs& jobs) {
        jobs.parallelFor(kPlans, [&](int p) {
            const Plan plan = makePlan(p, slot);
            Future* f = futures + p * kLuck;
            for (int l = 0; l < kLuck; l += B::lanes) runFutures<B>(root, plan, salt, p, l, ticks, trace, f + l);
            float sum = 0;
            for (int l = 0; l < kLuck; ++l) sum += f[l].value;
            planValue[p] = sum / kLuck;
        });
        best = 0;
        for (int p = 1; p < kPlans; ++p)
            if (planValue[p] > planValue[best]) best = p;
    }
};
#if FP_HAS_WIDE8
using Widest = Wide8;
#else
using Widest = Wide1;
#endif

// An AI that replans its puck carrier from simulated futures.
struct SearchBrain {
    int team = 0, horizon = 60, every = 10;
    Plan plan;
    int age = -1;
    uint32_t salt = 0x51ed27u;
    Multiverse mv;

    void think(const World& w, Jobs& jobs) {
        const int c = (int)w.carrier;
        const bool mine = c >= 0 && c / 6 == team;
        if (!mine) { age = -1; return; }
        if (age < 0 || plan.slot != c || age >= every) {
            salt = mixSeed(salt, w.tick);
            mv.run<Widest>(w, c, salt, horizon, false, jobs);
            plan = makePlan(mv.best, c);
            age = 0;
        }
    }
    void apply(const World& w, IntentT<Wide1>& in) {
        if (age >= 0) applyPlan(w, plan, age++, in);
    }
};
}  // namespace fp
