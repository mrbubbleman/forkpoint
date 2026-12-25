// What a player sends: three bytes per tick. Which skater that moves is worked
// out from the world inside the simulation, so both machines always agree on it.
#pragma once
#include "sim.h"

namespace fp {
struct PlayerInput {
    enum : uint8_t { Shoot = 1, Pass = 2, Manual = 4, AllButtons = 7 };
    int8_t ax = 0, ay = 0;  // stick, -127..127
    uint8_t buttons = 0;    // without Manual, the AI skates for you
    bool operator==(const PlayerInput&) const = default;
};
inline PlayerInput makeInput(float ax, float ay, uint8_t buttons) {
    auto q = [](float v) { return (int8_t)(vmin(vmax(v, -1.0f), 1.0f) * 127.0f); };
    return {q(ax), q(ay), buttons};
}

inline int controlledSkater(const World& w, int player) {
    const int base = player * 6, c = (int)w.carrier;
    if (c > base && c < base + 6) return c;
    int best = base + 1;
    float bestD = 1e9f;
    for (int i = base + 1; i < base + 6; ++i) {
        float dx = w.px[i] - w.px[kPuck], dy = w.py[i] - w.py[kPuck], d = dx * dx + dy * dy;
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

inline Command commandFrom(const World& w, int player, PlayerInput in) {
    Command c;
    if (!(in.buttons & PlayerInput::Manual)) return c;
    const int me = controlledSkater(w, player), base = player * 6;
    const float s = player ? -1.0f : 1.0f;
    c.active = 1;
    c.slot = (float)me;
    c.ax = (float)in.ax / 127.0f;
    c.ay = (float)in.ay / 127.0f;
    if (in.buttons & PlayerInput::Shoot) {
        // Stick picks the corner; centred, aim away from the goalie.
        float up = in.ay ? (float)in.ay : -w.py[player ? 0 : 6];
        c.release = 1;
        c.aimx = s * kGoalX;
        c.aimy = up < 0 ? -0.72f : 0.72f;
        c.speed = 34;
    } else if (in.buttons & PlayerInput::Pass) {
        float best = -1e9f;
        for (int i = base + 1; i < base + 6; ++i) {
            if (i == me) continue;
            float open = 81;  // squared distance to the nearest opponent, capped
            for (int j = 6 - base; j < 12 - base; ++j) {
                float dx = w.px[i] - w.px[j], dy = w.py[i] - w.py[j];
                open = vmin(open, dx * dx + dy * dy);
            }
            float score = s * w.px[i] * 0.3f + std::sqrt(open);
            if (score > best) {
                best = score;
                c.aimx = w.px[i] + w.vx[i] * 0.4f;
                c.aimy = w.py[i] + w.vy[i] * 0.4f;
            }
        }
        c.release = 1;
        c.speed = 18;
    }
    return c;
}
inline void stepPlayers(World& w, PlayerInput a, PlayerInput b) { step(w, {{commandFrom(w, 0, a), commandFrom(w, 1, b)}}); }
}  // namespace fp
