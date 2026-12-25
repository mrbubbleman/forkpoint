// One tick of hockey: policy() decides, physics() moves. Both are branch-free
// in the data, so eight universes in different situations share instructions.
#pragma once
#include "world.h"

namespace fp {
template <class B>
struct IntentT {
    using F = typename B::F;
    F ax[kSkaters], ay[kSkaters];  // desired velocity, as a fraction of top speed
    F release;                     // >0.5: the carrier lets the puck go this tick
    F aimx, aimy, speed;
};

// A player's input for one tick. Trivially copyable, so it can go on the wire.
struct Command {
    float active = 0, slot = 0, ax = 0, ay = 0, release = 0, aimx = 0, aimy = 0, speed = 0;
};

// What the AI considers: skate one way for `delay` ticks, then shoot or pass.
struct Plan {
    enum Kind { Shoot, Pass, Carry } kind = Carry;
    int slot = 0, delay = 0, mate = 0;
    float dirx = 0, diry = 0, aimy = 0;
};

template <class B>
void policy(WorldT<B>& w, IntentT<B>& in) {
    using F = typename B::F;
    using M = typename B::M;
    static constexpr float homeX[6] = {0, -10, -10, 4, 5, 4};
    static constexpr float homeY[6] = {0, -5, 5, -7.5f, 0, 7.5f};
    const F puckx = w.px[kPuck], pucky = w.py[kPuck];
    const F leadx = puckx + w.vx[kPuck] * F(0.25f), leady = pucky + w.vy[kPuck] * F(0.25f);
    const M has0 = (w.carrier >= F(0.0f)) & (w.carrier < F(6.0f)), has1 = w.carrier >= F(6.0f);
    const M hasTeam[2] = {has0, has1};

    // Pressure on the puck from whichever team is not carrying it.
    F pushx = 0.0f, pushy = 0.0f, nearest2 = 1e6f;
    for (int i = 0; i < kSkaters; ++i) {
        M opp = hasTeam[i < 6 ? 1 : 0];
        F dx = puckx - w.px[i], dy = pucky - w.py[i];
        F d2 = dx * dx + dy * dy + F(0.05f);
        pushx = sel(opp, pushx + dx / d2, pushx);
        pushy = sel(opp, pushy + dy / d2, pushy);
        nearest2 = sel(opp, vmin(nearest2, d2), nearest2);
    }

    F goalDist = 0.0f, carrierIsGoalie = 0.0f;
    for (int t = 0; t < 2; ++t) {
        const float s = t ? -1.0f : 1.0f;
        const int g = t * 6;
        {  // goalie: slide along the crease, square to the puck
            F ty = vmin(vmax(pucky * F(0.16f), F(-0.55f)), F(0.55f));
            in.ax[g] = vmin(vmax((F(-25.2f * s) - w.px[g]) * F(1.5f), F(-1.0f)), F(1.0f));
            in.ay[g] = vmin(vmax((ty - w.py[g]) * F(1.5f), F(-1.0f)), F(1.0f));
            carrierIsGoalie = sel(w.carrier == F((float)g), F(1.0f), carrierIsGoalie);
        }
        F best = 1e6f, dist[6];
        for (int k = 1; k < 6; ++k) {
            F dx = leadx - w.px[g + k], dy = leady - w.py[g + k];
            dist[k] = dx * dx + dy * dy;
            best = vmin(best, dist[k]);
        }
        F shift = sel(hasTeam[t], F(5.0f * s), F(-3.0f * s));
        for (int k = 1; k < 6; ++k) {
            const int i = g + k;
            M chase = (dist[k] == best) & !hasTeam[t];
            F tx = F(homeX[k] * s) + puckx * F(0.6f) + shift;
            F ty = F(homeY[k] * s) + pucky * F(0.25f);
            tx = vmin(vmax(tx, F(-24.0f)), F(24.0f));
            tx = sel(chase, leadx, tx);
            ty = sel(chase, leady, ty);
            F dx = tx - w.px[i], dy = ty - w.py[i];
            F len = vsqrt(dx * dx + dy * dy + F(1e-4f));
            F gain = vmin(len * F(0.5f), F(1.0f)) / len;
            F jitter = (rnd(w.rng) - F(0.5f)) * F(0.6f);
            F ax = dx * gain - dy * gain * jitter, ay = dy * gain + dx * gain * jitter;

            M me = w.carrier == F((float)i);
            F gx = F((kGoalX - 1.0f) * s) - w.px[i], gy = -w.py[i];
            F gl = vsqrt(gx * gx + gy * gy + F(1e-4f));
            goalDist = sel(me, gl, goalDist);
            F cx = gx / gl + pushx * F(1.3f), cy = gy / gl + pushy * F(1.3f);
            F cl = vsqrt(cx * cx + cy * cy + F(1e-4f));
            in.ax[i] = sel(me, cx / cl, ax);
            in.ay[i] = sel(me, cy / cl, ay);
        }
    }

    // Carrier: shoot when close, pass when pressured. Goalies pass right away.
    F rShoot = rnd(w.rng), rAim = rnd(w.rng), rPass = rnd(w.rng), rMate = rnd(w.rng) * F(5.0f);
    M goalie = carrierIsGoalie > F(0.5f);
    M shoot = (goalDist < F(13.0f)) & (rShoot < F(0.05f)) & !goalie;
    M pass = ((nearest2 < F(5.0f)) & (rPass < F(0.05f))) | (goalie & (rPass < F(0.1f)));
    F attack = sel(hasTeam[0], F(1.0f), F(-1.0f));
    F matex = puckx + attack * F(8.0f), matey = pucky;
    M self = goalDist < F(-1.0f);
    for (int i = 0; i < kSkaters; ++i) {
        if (i % 6 == 0) continue;
        float k = (float)(i % 6 - 1);
        M pick = hasTeam[i / 6] & (rMate >= F(k)) & (rMate < F(k + 1.0f));
        matex = sel(pick, w.px[i] + w.vx[i] * F(0.4f), matex);
        matey = sel(pick, w.py[i] + w.vy[i] * F(0.4f), matey);
        self = self | (pick & (w.carrier == F((float)i)));
    }
    pass = pass & !self;
    M go = (shoot | pass) & (w.carrier >= F(0.0f));
    in.release = sel(go, F(1.0f), F(0.0f));
    in.aimx = sel(shoot, attack * F(kGoalX), matex);
    in.aimy = sel(shoot, sel(rAim < F(0.5f), F(-0.72f), F(0.72f)), matey);
    in.speed = sel(shoot, F(34.0f), F(18.0f));
}

template <class B>
void applyPlan(const WorldT<B>& w, const Plan& p, int t, IntentT<B>& in) {
    using F = typename B::F;
    if (t > p.delay) return;
    auto me = w.carrier == F((float)p.slot);
    in.ax[p.slot] = sel(me, F(p.dirx), in.ax[p.slot]);
    in.ay[p.slot] = sel(me, F(p.diry), in.ay[p.slot]);
    const bool fire = t == p.delay && p.kind != Plan::Carry;
    in.release = sel(me, F(fire ? 1.0f : 0.0f), in.release);
    if (!fire) return;
    if (p.kind == Plan::Shoot) {
        in.aimx = sel(me, F(p.slot < 6 ? kGoalX : -kGoalX), in.aimx);
        in.aimy = sel(me, F(p.aimy), in.aimy);
        in.speed = sel(me, F(34.0f), in.speed);
    } else {
        in.aimx = sel(me, w.px[p.mate] + w.vx[p.mate] * F(0.4f), in.aimx);
        in.aimy = sel(me, w.py[p.mate] + w.vy[p.mate] * F(0.4f), in.aimy);
        in.speed = sel(me, F(18.0f), in.speed);
    }
}

inline void applyCommand(const World& w, const Command& c, IntentT<Wide1>& in) {
    if (c.active < 0.5f || !(c.slot >= 0.0f && c.slot < (float)kSkaters)) return;
    const int s = (int)c.slot;
    // The server never trusts the client: over-long sticks and hard shots are clamped,
    // and NaN fails every comparison below, so it becomes "no input".
    auto lim = [](float v, float m) { return v > -m && v < m ? v : (v >= m ? m : (v <= -m ? -m : 0.0f)); };
    float ax = lim(c.ax, 1), ay = lim(c.ay, 1), l = std::sqrt(ax * ax + ay * ay);
    if (l > 1) { ax /= l; ay /= l; }
    in.ax[s] = ax;
    in.ay[s] = ay;
    if (w.carrier == c.slot) {
        in.release = c.release > 0.5f ? 1.0f : 0.0f;
        in.aimx = lim(c.aimx, 40);
        in.aimy = lim(c.aimy, 40);
        in.speed = vmax(lim(c.speed, 34), 5.0f);
    }
}

template <class B>
inline void boards(typename B::F& x, typename B::F& y, typename B::F& vx, typename B::F& vy, float radius,
                   float bounce) {
    using F = typename B::F;
    F ox = vmax(vabs(x) - F(kHalfLen - kCorner), F(0.0f)), oy = vmax(vabs(y) - F(kHalfWid - kCorner), F(0.0f));
    F d = vsqrt(ox * ox + oy * oy);
    auto hit = d > F(kCorner - radius);
    if (!any(hit)) return;
    F dd = vmax(d, F(1e-3f));
    F nx = sel(x < F(0.0f), F(-1.0f), F(1.0f)) * ox / dd, ny = sel(y < F(0.0f), F(-1.0f), F(1.0f)) * oy / dd;
    F pen = d - F(kCorner - radius);
    F vn = vmax(vx * nx + vy * ny, F(0.0f)) * F(1.0f + bounce);
    x = sel(hit, x - nx * pen, x);
    y = sel(hit, y - ny * pen, y);
    vx = sel(hit, vx - nx * vn, vx);
    vy = sel(hit, vy - ny * vn, vy);
}

template <class B>
void physics(WorldT<B>& w, const IntentT<B>& in) {
    using F = typename B::F;
    using M = typename B::M;
    const F zero = 0.0f, one = 1.0f;

    for (int i = 0; i < kSkaters; ++i) {
        M me = w.carrier == F((float)i);
        F top = sel(me, F(7.8f), F(i % 6 == 0 ? 4.0f : 8.5f));
        w.vx[i] = w.vx[i] + (in.ax[i] * top - w.vx[i]) * F(0.06f);
        w.vy[i] = w.vy[i] + (in.ay[i] * top - w.vy[i]) * F(0.06f);
        w.px[i] = w.px[i] + w.vx[i] * F(kDt);
        w.py[i] = w.py[i] + w.vy[i] * F(kDt);
        F fx = w.fx[i] + in.ax[i] * F(0.2f), fy = w.fy[i] + in.ay[i] * F(0.2f);
        F fl = vsqrt(fx * fx + fy * fy);
        M ok = fl > F(1e-3f);
        F inv = one / vmax(fl, F(1e-3f));
        w.fx[i] = sel(ok, fx * inv, w.fx[i]);
        w.fy[i] = sel(ok, fy * inv, w.fy[i]);
        w.cool[i] = vmax(w.cool[i] - one, zero);
    }
    for (int i = 0; i < kSkaters; ++i)
        for (int j = i + 1; j < kSkaters; ++j) {
            F dx = w.px[j] - w.px[i], dy = w.py[j] - w.py[i];
            F d2 = dx * dx + dy * dy;
            M hit = d2 < one;  // two 0.5 m bodies
            if (!any(hit)) continue;
            F d = vsqrt(vmax(d2, F(1e-6f)));
            F nx = dx / d, ny = dy / d, pen = (one - d) * F(0.5f);
            F vn = vmin((w.vx[j] - w.vx[i]) * nx + (w.vy[j] - w.vy[i]) * ny, zero) * F(0.6f);
            w.px[i] = sel(hit, w.px[i] - nx * pen, w.px[i]);
            w.py[i] = sel(hit, w.py[i] - ny * pen, w.py[i]);
            w.px[j] = sel(hit, w.px[j] + nx * pen, w.px[j]);
            w.py[j] = sel(hit, w.py[j] + ny * pen, w.py[j]);
            w.vx[i] = sel(hit, w.vx[i] + nx * vn, w.vx[i]);
            w.vy[i] = sel(hit, w.vy[i] + ny * vn, w.vy[i]);
            w.vx[j] = sel(hit, w.vx[j] - nx * vn, w.vx[j]);
            w.vy[j] = sel(hit, w.vy[j] - ny * vn, w.vy[j]);
        }
    for (int i = 0; i < kSkaters; ++i) boards<B>(w.px[i], w.py[i], w.vx[i], w.vy[i], 0.5f, 0.1f);

    // --- Puck. Carried: glued to the stick. Loose: swept, so fast shots cannot tunnel.
    const M held = w.carrier >= zero;
    const F x0 = w.px[kPuck], y0 = w.py[kPuck];
    F cx = x0, cy = y0, cvx = zero, cvy = zero;
    for (int i = 0; i < kSkaters; ++i) {
        M me = w.carrier == F((float)i);
        cx = sel(me, w.px[i] + w.fx[i] * F(0.8f), cx);
        cy = sel(me, w.py[i] + w.fy[i] * F(0.8f), cy);
        cvx = sel(me, w.vx[i], cvx);
        cvy = sel(me, w.vy[i], cvy);
    }
    F pvx = sel(held, cvx, w.vx[kPuck]), pvy = sel(held, cvy, w.vy[kPuck]);

    const M rel = held & (in.release > F(0.5f));
    F err = (rnd(w.rng) - F(0.5f)) * F(0.12f);  // no shot is perfect
    F ax = in.aimx - cx, ay = in.aimy - cy;
    F al = vsqrt(ax * ax + ay * ay + F(1e-6f));
    F ux = ax / al, uy = ay / al;
    pvx = sel(rel, (ux - uy * err) * in.speed, pvx);
    pvy = sel(rel, (uy + ux * err) * in.speed, pvy);
    F carrier = sel(rel, F(-1.0f), w.carrier);

    const F oldCarrier = w.carrier;
    const M team0 = held & (oldCarrier < F(6.0f)), team1 = oldCarrier >= F(6.0f);
    const M loose = !held;
    F x1 = sel(held, cx, x0 + pvx * F(kDt)), y1 = sel(held, cy, y0 + pvy * F(kDt));
    const F mx = x1 - x0, my = y1 - y0, m2 = vmax(mx * mx + my * my, F(1e-8f));
    const F speed2 = pvx * pvx + pvy * pvy;
    F first = 2.0f;  // time of first contact along this tick's sweep
    M blocked = first < zero;
    for (int i = 0; i < kSkaters; ++i) {
        const bool goalie = i % 6 == 0;
        F r = rnd(w.rng);
        M ready = w.cool[i] <= zero;
        // steal
        F sx = w.px[i] - cx, sy = w.py[i] - cy;
        M thief = held & !rel & (i < 6 ? team1 : team0) & ready & (sx * sx + sy * sy < F(1.2f)) & (r < F(0.05f));
        carrier = sel(thief, F((float)i), carrier);
        // catch or block a loose puck
        F qx = w.px[i] - x0, qy = w.py[i] - y0;
        F t = vmin(vmax((qx * mx + qy * my) / m2, zero), one);
        F ex = qx - mx * t, ey = qy - my * t, e2 = ex * ex + ey * ey;
        M slow = speed2 < F(22.0f * 22.0f);
        M touch = loose & ready & (t < first) & (e2 < sel(slow, F(0.81f), F(goalie ? 0.40f : 0.12f)));
        M grab = touch & (goalie ? (r < F(0.93f)) : slow);
        M stop = goalie ? (touch & !touch) : (touch & !slow);
        first = sel(grab | stop, t, first);
        carrier = sel(grab, F((float)i), sel(stop, F(-1.0f), carrier));
        blocked = (blocked & !grab) | stop;
    }
    pvx = sel(blocked, pvx * F(-0.2f), pvx);
    pvy = sel(blocked, pvy * F(-0.2f), pvy);
    x1 = sel(blocked, x0 + mx * first, x1);
    y1 = sel(blocked, y0 + my * first, y1);

    // goal line, checked against the same sweep
    M goal[2];
    for (int s = 0; s < 2; ++s) {
        const float dir = s ? -1.0f : 1.0f;
        M cross = loose & (x0 * F(dir) <= F(kGoalX)) & (x1 * F(dir) > F(kGoalX));
        F tg = (F(kGoalX * dir) - x0) / sel(cross, mx, one);
        goal[s] = cross & (vabs(y0 + my * tg) < F(kGoalHalf)) & (tg < first);
        w.score[s] = sel(goal[s], w.score[s] + one, w.score[s]);
    }
    boards<B>(x1, y1, pvx, pvy, 0.1f, 0.6f);
    F drag = sel(held, one, F(0.995f));
    w.px[kPuck] = x1;
    w.py[kPuck] = y1;
    w.vx[kPuck] = pvx * drag;
    w.vy[kPuck] = pvy * drag;
    w.carrier = carrier;
    M lost = held & !(carrier == oldCarrier);
    for (int i = 0; i < kSkaters; ++i)
        w.cool[i] = sel(lost & (oldCarrier == F((float)i)), F(20.0f), w.cool[i]);

    F drop = (rnd(w.rng) - F(0.5f)) * F(8.0f);
    M reset = goal[0] | goal[1];
    if (any(reset)) {
        w.carrier = sel(reset, F(-1.0f), w.carrier);
        for (int i = 0; i < kBodies; ++i) {
            const float s = i < 6 ? 1.0f : -1.0f;
            const bool pk = i == kPuck;
            w.px[i] = sel(reset, F(pk ? 0.0f : s * kFaceX[i % 6]), w.px[i]);
            w.py[i] = sel(reset, F(pk ? 0.0f : s * kFaceY[i % 6]), w.py[i]);
            w.vx[i] = sel(reset, zero, w.vx[i]);
            w.vy[i] = sel(reset, pk ? drop : zero, w.vy[i]);
            if (pk) continue;
            w.fx[i] = sel(reset, F(s), w.fx[i]);
            w.fy[i] = sel(reset, zero, w.fy[i]);
            w.cool[i] = sel(reset, zero, w.cool[i]);
        }
    }
    w.tick = w.tick + typename B::U(1u);
}

struct Commands {
    Command c[2];
};
inline void step(World& w, const Commands& cmds = {}) {
    IntentT<Wide1> in;
    policy(w, in);
    for (const Command& c : cmds.c) applyCommand(w, c, in);
    physics(w, in);
}
}  // namespace fp
