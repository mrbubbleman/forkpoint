// A headless player over real UDP. Two of these are an end-to-end test.
#include <thread>
#include "cli.h"
#include "forkpoint/simnet.h"
using namespace fp;

int main(int argc, char** argv) {
    const auto o = parse(argc, argv);
    if (!o) return 2;
    Link link(o->host ? o->port : 0);
    if (!link.socket.ok()) { std::printf("cannot open UDP port %d\n", o->port); return 1; }
    link.lag = o->lag;
    link.loss = o->loss;
    Peer peer = o->host ? Peer::host(osEntropy(), Link::send, &link) : Peer::join(o->address, osEntropy(), Link::send, &link);
    const double limit = o->seconds > 0 ? o->seconds : 30;
    double playing = 0, last = seconds();
    const double begun = last;
    while (playing < limit && last - begun < limit + 20) {
        const double now = seconds();
        if (peer.state() == Peer::State::Playing) playing += now - last;
        else if (peer.state() > Peer::State::Playing) break;
        last = now;
        link.pump(peer, now);
        peer.update(now, botInput(peer.player(), (peer.game() ? peer.game()->tick() : 0) + Rollback::kDelay));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::printf("%s: %s", o->host ? "host" : "join", describe(peer.state()));
    if (const Rollback* g = peer.game())
        std::printf(", %u ticks, rtt %.0f ms, %u rollbacks (deepest %u), %u stalls, %u hashes matched", g->tick(), peer.rttMs(),
                    g->stats().rollbacks, g->stats().deepest, peer.stalls(), peer.hashesMatched());
    std::printf("\n");
    return peer.state() == Peer::State::Playing && peer.hashesMatched() > 0 ? 0 : 1;
}
