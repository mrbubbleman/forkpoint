// The same engine headers, compiled for the browser. JS only draws and listens.
#include "forkpoint/multiverse.h"
#include "forkpoint/simnet.h"
using namespace fp;

static constexpr int kHistory = 900;  // 15 s of whole worlds is only 335 KB
static World hist[kHistory];
static int cur = 0, top = 0;
static Jobs jobs(1);
static Multiverse mv;
static SearchBrain brain;
static World root;
static uint32_t rootSalt = 1;
static int rootSlot = 3;
static Plan entered;
static int enteredAge = -1, enteredEnd = 0;

static void push(const World& w) {
    if (cur == kHistory - 1) {
        std::memmove(hist, hist + 1, sizeof(World) * (kHistory - 1));
        --cur;
    }
    hist[++cur] = w;
    top = cur;
}
extern "C" {
__attribute__((export_name("init"))) void init(uint32_t seed) { hist[0] = makeWorld(seed); cur = top = 0; enteredAge = brain.age = -1; }
__attribute__((export_name("world"))) World* world() { return &hist[cur]; }
__attribute__((export_name("position"))) int position() { return cur; }
__attribute__((export_name("length"))) int length() { return top; }
__attribute__((export_name("scrub"))) void scrub(int i) { cur = i < 0 ? 0 : i > top ? top : i; enteredAge = brain.age = -1; }
__attribute__((export_name("tick"))) void tick(int search, float on, float slot, float ax, float ay, float rel, float aimx, float aimy, float speed) {
    World w = hist[cur];
    IntentT<Wide1> in;
    const bool replaying = enteredAge >= 0 && on < 0.5f;
    if (!replaying) enteredAge = -1;
    if (search && !replaying) brain.think(w, jobs);
    policy(w, in);
    if (replaying) {
        applyPlan(w, entered, enteredAge, in);
        if (++enteredAge >= enteredEnd) enteredAge = -1;
        brain.age = -1;
    } else if (search) brain.apply(w, in);
    applyCommand(w, {on, slot, ax, ay, rel, aimx, aimy, speed}, in);
    physics(w, in);
    push(w);
}
__attribute__((export_name("fork"))) int fork_(int ticks) {
    root = hist[cur];
    rootSlot = root.carrier >= 0 ? (int)root.carrier : 4;
    rootSalt = mixSeed(root.tick, root.rng);
    mv.run<Widest>(root, rootSlot, rootSalt, ticks, true, jobs);
    enteredEnd = ticks;
    return mv.best;
}
__attribute__((export_name("futures"))) Future* futures() { return mv.futures; }
__attribute__((export_name("futureSize"))) int futureSize() { return sizeof(Future); }
__attribute__((export_name("planValues"))) float* planValues() { return mv.planValue; }
__attribute__((export_name("planKind"))) int planKind(int p) { return makePlan(p, rootSlot).kind; }
__attribute__((export_name("planMate"))) int planMate(int p) { return makePlan(p, rootSlot).mate; }
__attribute__((export_name("planDelay"))) int planDelay(int p) { return makePlan(p, rootSlot).delay; }
// Make a simulated future the real one: same start, same plan, same luck.
__attribute__((export_name("enter"))) void enter(int f) {
    entered = makePlan(f / kLuck, rootSlot);
    enteredAge = 0;
    hist[cur] = root;
    hist[cur].rng = futureSeed(rootSalt, f / kLuck, f % kLuck);
    top = cur;
}
__attribute__((export_name("replaying"))) int replaying() { return enteredAge; }
__attribute__((export_name("move"))) void move(int i, float x, float y) {
    World& w = hist[cur];
    float vx = 0, vy = 0;
    if (!(x > -40 && x < 40 && y > -40 && y < 40) || i < 0 || i >= kBodies) return;
    boards<Wide1>(x, y, vx, vy, 0.5f, 0);
    w.px[i] = x;
    w.py[i] = y;
    if ((float)i == w.carrier) {
        w.px[kPuck] = x + w.fx[i] * 0.8f;
        w.py[kPuck] = y + w.fy[i] * 0.8f;
    }
    top = cur;
}
__attribute__((export_name("selfTest"))) uint64_t selfTest() {
    World w = makeWorld(7);
    for (int i = 0; i < 3600; ++i) step(w);
    return hashWorld(w);
}
}

// Lag lab: two complete peers, running the real protocol over a simulated bad network.
struct Lab {
    SimNet net;
    SimNet::Port pa{&net, 1}, pb{&net, 2};
    Peer a, b;
    double now = 1;
    explicit Lab(uint32_t s) : net(s), a(Peer::host({s, 11}, SimNet::send, &pa)), b(Peer::join(1, {s + 7ull, 13}, SimNet::send, &pb)) {}
};
static std::optional<Lab> lab;
extern "C" {
__attribute__((export_name("labStart"))) void labStart(uint32_t seed) { lab.emplace(seed); }
__attribute__((export_name("labRun"))) void labRun(float seconds, float ax, float ay, int buttons, float oneWayMs, float lossPercent) {
    lab->net.cond = {oneWayMs * 0.0009, oneWayMs * 0.0002, lossPercent * 0.01f, 0.01f};
    for (float t = 0; t < seconds; t += 0.004f) {
        lab->now += 0.004;
        lab->net.deliver(lab->now, [](uint64_t from, uint64_t to, const std::vector<uint8_t>& d) {
            (to == 1 ? lab->a : lab->b).receive(from, d.data(), (int)d.size(), lab->now);
        });
        lab->a.update(lab->now, makeInput(ax, ay, (uint8_t)(buttons & 7)));
        lab->b.update(lab->now, botInput(1, lab->b.game() ? lab->b.game()->tick() : 0));
    }
}
__attribute__((export_name("labWorld"))) const World* labWorld(int side) {
    const Rollback* g = (side ? lab->b : lab->a).game();
    return g ? &g->world() : hist;
}
__attribute__((export_name("labStat"))) float labStat(int i) {
    const Rollback* g = lab->a.game();
    if (!g) return 0;
    switch (i) {
        case 0: return (float)g->stats().rollbacks;
        case 1: return (float)g->stats().lastDepth;
        case 2: return lab->a.rttMs();
        case 3: return (float)lab->a.hashesMatched();
        case 4: return (float)lab->a.stalls();
        case 5: return (float)(int)lab->a.state();
        case 6: return (float)controlledSkater(g->world(), 0);
        default: return 0;
    }
}
}
