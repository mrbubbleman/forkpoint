// History as snapshots. Rewind is a copy; a late input is a copy plus a replay.
#pragma once
#include "sim.h"

namespace fp {
template <int N>
class Timeline {
public:
    explicit Timeline(const World& start) : live_(start), oldest_(start.tick) {}

    const World& live() const { return live_; }
    uint32_t oldest() const { return oldest_; }

    void advance(const Commands& c) {
        const uint32_t t = live_.tick;
        past_[t % N] = live_;
        cmds_[t % N] = c;
        step(live_, c);
        if (live_.tick - oldest_ > (uint32_t)N) oldest_ = live_.tick - N;
    }
    bool canReach(uint32_t t) const { return t >= oldest_ && t < live_.tick; }

    // Rollback netcode: an input for tick t arrived late. Rewrite history.
    bool amend(uint32_t t, int player, const Command& c) {
        if (!canReach(t) || player < 0 || player > 1) return false;
        cmds_[t % N].c[player] = c;
        const uint32_t now = live_.tick;
        live_ = past_[t % N];
        while (live_.tick != now) {
            past_[live_.tick % N] = live_;
            step(live_, cmds_[live_.tick % N]);
        }
        return true;
    }
    bool rewind(uint32_t t) {
        if (!canReach(t)) return false;
        live_ = past_[t % N];
        return true;
    }

private:
    World live_;
    World past_[N];
    Commands cmds_[N];
    uint32_t oldest_;
};
}  // namespace fp
