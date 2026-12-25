// Rollback for two players. Never wait for the network: guess the other
// player's input, keep playing, and when the truth arrives and differs,
// return to that tick and replay.
#pragma once
#include "player.h"

namespace fp {
class Rollback {
public:
    static constexpr uint32_t kRing = 128;       // ticks of history
    static constexpr uint32_t kMaxPredict = 15;  // 250 ms of guessing, then stall
    static constexpr uint32_t kDelay = 2;        // local input delay: hides 33 ms of lag
    static constexpr uint32_t kHashEvery = 30;
    struct Stats { uint32_t rollbacks = 0, replayed = 0, deepest = 0, lastDepth = 0; };

    Rollback(uint32_t seed, int me) : live_(makeWorld(seed)), me_(me) {}

    const World& world() const { return live_; }
    World& corruptForTest() { return live_; }
    uint32_t tick() const { return live_.tick; }
    uint32_t localHave() const { return localHave_; }    // our inputs exist for ticks [0, this)
    uint32_t remoteHave() const { return remoteHave_; }  // theirs, received without gaps
    const Stats& stats() const { return stats_; }
    PlayerInput localInput(uint32_t t) const { return in_[me_][t % kRing]; }

    bool canAdvance() const { return live_.tick < remoteHave_ + kMaxPredict; }

    void advance(PlayerInput mine) {
        if (!canAdvance()) return;
        repair();
        in_[me_][(live_.tick + kDelay) % kRing] = mine;
        localHave_ = live_.tick + kDelay + 1;
        simulate();
        recordHashes();
    }
    // Packets repeat inputs, so duplicates are normal. Only the next one in order counts.
    void addRemote(uint32_t t, PlayerInput in) {
        if (t != remoteHave_ || t >= live_.tick + kRing / 2) return;
        in_[1 - me_][t % kRing] = in;
        ++remoteHave_;
        if (t < live_.tick && !(used_[t % kRing] == in) && t < dirty_) dirty_ = t;
    }
    void repair() {
        if (dirty_ < live_.tick) {
            const uint32_t now = live_.tick, depth = now - dirty_;
            live_ = saved_[dirty_ % kRing];
            while (live_.tick != now) simulate();
            ++stats_.rollbacks;
            stats_.replayed += depth;
            stats_.lastDepth = depth;
            if (depth > stats_.deepest) stats_.deepest = depth;
        }
        dirty_ = UINT32_MAX;
        recordHashes();
    }
    // Hash of a tick that no future input can change. False if not known (yet, or any more).
    bool confirmedHash(uint32_t t, uint64_t& out) const {
        const Mark& m = marks_[t / kHashEvery % kMarks];
        if (t == 0 || t % kHashEvery || m.tick != t) return false;
        out = m.hash;
        return true;
    }
    uint32_t latestHashTick() const { return nextHash_ - kHashEvery; }

private:
    void simulate() {
        const uint32_t t = live_.tick;
        PlayerInput theirs;
        if (t < remoteHave_) theirs = in_[1 - me_][t % kRing];
        else if (remoteHave_) {  // guess: stick stays put, buttons are not mashed
            theirs = in_[1 - me_][(remoteHave_ - 1) % kRing];
            theirs.buttons &= PlayerInput::Manual;
        }
        used_[t % kRing] = theirs;
        saved_[t % kRing] = live_;
        const PlayerInput mine = in_[me_][t % kRing];
        stepPlayers(live_, me_ ? theirs : mine, me_ ? mine : theirs);
    }
    void recordHashes() {
        if (dirty_ != UINT32_MAX) return;
        while (nextHash_ <= remoteHave_ && nextHash_ <= live_.tick) {
            const World& w = nextHash_ == live_.tick ? live_ : saved_[nextHash_ % kRing];
            marks_[nextHash_ / kHashEvery % kMarks] = {nextHash_, hashWorld(w)};
            nextHash_ += kHashEvery;
        }
    }
    static constexpr int kMarks = 16;
    struct Mark { uint32_t tick = 0; uint64_t hash = 0; };
    World live_;
    World saved_[kRing];
    PlayerInput in_[2][kRing] = {}, used_[kRing] = {};
    Mark marks_[kMarks];
    int me_;
    uint32_t localHave_ = kDelay, remoteHave_ = 0, dirty_ = UINT32_MAX, nextHash_ = kHashEvery;
    Stats stats_;
};
}  // namespace fp
