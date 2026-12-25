// The window client. All game logic is in the engine; this reads keys and draws.
#include <cmath>
#include "cli.h"
#include "raylib.h"
using namespace fp;

struct View {
    float scale, cx, cy;
    Vector2 at(float x, float y) const { return {cx + x * scale, cy + y * scale}; }
};
static void drawRink(const View& v) {
    const Color ice{244, 248, 252, 255}, red{216, 80, 95, 255}, blue{75, 124, 203, 255};
    const Rectangle r{v.cx - kHalfLen * v.scale, v.cy - kHalfWid * v.scale, 2 * kHalfLen * v.scale, 2 * kHalfWid * v.scale};
    DrawRectangleRounded(r, kCorner / kHalfWid, 32, ice);
    auto line = [&](float x, float w, float half, Color c) { DrawRectangleV(v.at(x - w / 2, -half), {w * v.scale, 2 * half * v.scale}, c); };
    line(0, .3f, kHalfWid, red);
    line(-7.6f, .3f, kHalfWid, blue);
    line(7.6f, .3f, kHalfWid, blue);
    const float inset = kGoalX - (kHalfLen - kCorner), goalHalf = kHalfWid - kCorner + std::sqrt(kCorner * kCorner - inset * inset);
    for (float s : {-1.0f, 1.0f}) {
        line(s * kGoalX, .1f, goalHalf, red);
        DrawCircleSector(v.at(s * kGoalX, 0), 1.9f * v.scale, s > 0 ? 90.f : -90.f, s > 0 ? 270.f : 90.f, 24, {169, 205, 240, 255});
        const Vector2 p = v.at(s > 0 ? kGoalX : -kGoalX - 1, -kGoalHalf);
        DrawRectangleV(p, {v.scale, 2 * kGoalHalf * v.scale}, {207, 214, 222, 255});
        DrawRectangleLinesEx({p.x, p.y, v.scale, 2 * kGoalHalf * v.scale}, .18f * v.scale, {179, 32, 47, 255});
        for (float y : {-7.0f, 7.0f}) {
            DrawRing(v.at(s * 20, y), 4.45f * v.scale, 4.55f * v.scale, 0, 360, 48, {229, 154, 163, 255});
            DrawCircleV(v.at(s * 20, y), .3f * v.scale, red);
        }
    }
    DrawRing(v.at(0, 0), 4.45f * v.scale, 4.55f * v.scale, 0, 360, 48, blue);
}

// A rollback can move things a little. Glide to the corrected spot, not jump.
// This is only what is drawn: the simulation never sees it.
struct Smooth {
    float x[kBodies], y[kBodies];
    bool ready = false;
    void follow(const World& w, float dt) {
        for (int i = 0; i < kBodies; ++i) {
            if (ready) { x[i] += w.vx[i] * dt; y[i] += w.vy[i] * dt; }
            const float ex = w.px[i] - x[i], ey = w.py[i] - y[i];
            const bool snap = !ready || ex * ex + ey * ey > 9;
            const float k = snap ? 1.0f : 1.0f - std::pow(0.002f, dt * 4);
            x[i] += ex * k;
            y[i] += ey * k;
        }
        ready = true;
    }
};

int main(int argc, char** argv) {
    const auto o = parse(argc, argv);
    if (!o) return 2;
    Link link(o->host ? o->port : 0);
    if (!link.socket.ok()) { std::printf("cannot open UDP port %d\n", o->port); return 1; }
    link.lag = o->lag;
    link.loss = o->loss;
    Peer peer = o->host ? Peer::host(osEntropy(), Link::send, &link) : Peer::join(o->address, osEntropy(), Link::send, &link);

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(1100, 640, o->host ? "Forkpoint - host (blue)" : "Forkpoint - guest (red)");
    SetTargetFPS(120);
    Smooth shown;
    bool overlay = true;
    float idle = 1e9f;
    int depth[120] = {}, at = 0;
    uint32_t seen = 0;
    const double begun = seconds();

    while (!WindowShouldClose() && (o->seconds <= 0 || seconds() - begun < o->seconds)) {
        const float dt = GetFrameTime();
        auto held = [](int a, int b) { return IsKeyDown(a) || IsKeyDown(b) ? 1.0f : 0.0f; };
        float ax = held(KEY_D, KEY_RIGHT) - held(KEY_A, KEY_LEFT), ay = held(KEY_S, KEY_DOWN) - held(KEY_W, KEY_UP);
        const float len = std::sqrt(ax * ax + ay * ay);
        if (len > 1) { ax /= len; ay /= len; }
        const uint8_t act = (uint8_t)((IsKeyDown(KEY_J) || IsKeyDown(KEY_SPACE) ? PlayerInput::Shoot : 0) | (IsKeyDown(KEY_K) ? PlayerInput::Pass : 0));
        idle = len > 0 || act ? 0 : idle + dt;
        const PlayerInput input = makeInput(ax, ay, (uint8_t)(act | (idle < 0.5f ? PlayerInput::Manual : 0)));
        if (IsKeyPressed(KEY_F1)) overlay = !overlay;
        if (IsKeyPressed(KEY_EQUAL)) link.lag = std::fmin(link.lag + .010, .5);
        if (IsKeyPressed(KEY_MINUS)) link.lag = std::fmax(link.lag - .010, 0);
        if (IsKeyPressed(KEY_RIGHT_BRACKET)) link.loss = std::fmin(link.loss + .05f, .9f);
        if (IsKeyPressed(KEY_LEFT_BRACKET)) link.loss = std::fmax(link.loss - .05f, 0.0f);

        const double now = seconds();
        link.pump(peer, now);
        peer.update(now, input);

        BeginDrawing();
        ClearBackground({18, 60, 140, 255});
        const float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
        const View v{std::fmin(sw / 63, (sh - 110) / 27), sw / 2, 56 + (sh - 110) / 2};
        drawRink(v);
        if (const Rollback* g = peer.game()) {
            const World& w = g->world();
            shown.follow(w, dt);
            const int me = controlledSkater(w, peer.player());
            for (int i = 0; i < kSkaters; ++i) {
                const Vector2 p = v.at(shown.x[i], shown.y[i]);
                const Color c = i < 6 ? Color{20, 80, 184, 255} : Color{197, 22, 46, 255};
                DrawCircleV({p.x + .12f * v.scale, p.y + .2f * v.scale}, .7f * v.scale, {20, 40, 80, 40});
                DrawLineEx(p, {p.x + w.fx[i] * 1.05f * v.scale, p.y + w.fy[i] * 1.05f * v.scale}, .18f * v.scale, {91, 59, 31, 255});
                DrawCircleV(p, .72f * v.scale, c);
                DrawCircleV(p, .45f * v.scale, i % 6 ? WHITE : Color{255, 217, 168, 255});
                if (i == me) DrawRing(p, 1.05f * v.scale, 1.22f * v.scale, 0, 360, 32, {255, 122, 26, 255});
            }
            DrawCircleV(v.at(shown.x[kPuck], shown.y[kPuck]), .24f * v.scale, {12, 15, 20, 255});
            DrawText(TextFormat("Blue %d   Red %d", (int)w.score[0], (int)w.score[1]), 20, 14, 30, WHITE);
            const auto& st = g->stats();
            depth[at = (at + 1) % 120] = st.rollbacks != seen ? (int)st.lastDepth : 0;
            seen = st.rollbacks;
            if (overlay) {
                DrawText(TextFormat("rtt %.0f ms   rollbacks %u   deepest %u ticks   stalls %u   hashes agreed %u", peer.rttMs(), st.rollbacks, st.deepest,
                                    peer.stalls(), peer.hashesMatched()), 20, (int)sh - 46, 18, WHITE);
                for (int i = 0; i < 120; ++i) {
                    const float h = (float)depth[(at + 1 + i) % 120] * 2.4f;
                    DrawRectangleV({sw - 260 + (float)i * 2, sh - 12 - h}, {2, h}, {255, 122, 26, 255});
                }
            }
        }
        if (peer.state() != Peer::State::Playing) {
            const char* t = describe(peer.state());
            DrawText(t, (int)(sw - (float)MeasureText(t, 32)) / 2, (int)v.cy - 16, 32, {18, 60, 140, 255});
        }
        DrawText(TextFormat("WASD skate  J shoot  K pass  F1 stats   added lag %.0f ms (-/=)   loss %.0f%% ([/])", link.lag * 1000, link.loss * 100), 20,
                 (int)sh - 24, 16, {201, 216, 245, 255});
        EndDrawing();
    }
    CloseWindow();
}
