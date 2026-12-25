#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include "forkpoint/udp.h"

// Shared by the window client and the headless bot.
struct Options {
    bool host = true;
    uint64_t address = 0;
    uint16_t port = 7777;
    double lag = 0, seconds = 0;
    float loss = 0;
};
inline std::optional<Options> parse(int argc, char** argv) {
    Options o;
    bool ok = argc >= 2;
    if (ok && !std::strcmp(argv[1], "join")) {
        o.host = false;
        ok = argc >= 3 && (o.address = fp::resolve(argv[2], 7777)) != 0;
        if (!ok && argc >= 3) std::printf("cannot resolve %s\n", argv[2]);
    } else ok = ok && !std::strcmp(argv[1], "host");
    for (int i = o.host ? 2 : 3; ok && i < argc; i += 2) {
        if (i + 1 >= argc) { ok = false; break; }
        const double v = std::atof(argv[i + 1]);
        if (!std::strcmp(argv[i], "--port") && v > 0 && v < 65536) o.port = (uint16_t)v;
        else if (!std::strcmp(argv[i], "--lag")) o.lag = v / 1000;
        else if (!std::strcmp(argv[i], "--loss")) o.loss = (float)v / 100;
        else if (!std::strcmp(argv[i], "--seconds")) o.seconds = v;
        else ok = false;
    }
    if (ok) return o;
    std::printf("usage: %s host [--port 7777]\n       %s join ADDRESS[:PORT]\n"
                "options: --lag MS and --loss PERCENT worsen this side's outgoing packets, --seconds N quits after N\n", argv[0], argv[0]);
    return std::nullopt;
}
inline double seconds() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return 1.0 + duration<double>(steady_clock::now() - start).count();
}
inline const char* describe(fp::Peer::State s) {
    using S = fp::Peer::State;
    switch (s) {
        case S::Listening: return "waiting for a player";
        case S::Joining: return "connecting";
        case S::Playing: return "playing";
        case S::Desynced: return "DESYNC: the two worlds differ";
        case S::Lost: return "connection lost";
        default: return "the other build simulates differently";
    }
}
