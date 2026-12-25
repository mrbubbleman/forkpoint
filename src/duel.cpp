// Does looking at the future actually win? Search AI vs the scripted AI it
// simulates with, sides swapped each game, plus a script-vs-script control.
#include <cstdio>
#include <cstdlib>
#include <memory>
#include "forkpoint/multiverse.h"
using namespace fp;

int main(int argc, char** argv) {
    const int games = argc > 1 ? std::atoi(argv[1]) : 100;
    Jobs jobs;
    auto brain = std::make_unique<SearchBrain>();
    for (int useSearch = 0; useSearch < 2; ++useSearch) {
        int gf = 0, ga = 0, win = 0, tie = 0;
        for (int g = 0; g < games; ++g) {
            World w = makeWorld(1000 + g);
            const int us = g % 2;
            brain->team = us;
            brain->age = -1;
            for (int i = 0; i < 120 * kTickRate; ++i) {
                IntentT<Wide1> in;
                if (useSearch) brain->think(w, jobs);
                policy(w, in);
                if (useSearch) brain->apply(w, in);
                physics(w, in);
            }
            const int a = (int)w.score[us], b = (int)w.score[1 - us];
            gf += a; ga += b; win += a > b; tie += a == b;
        }
        std::printf("%s vs script: %d games of 2 min, W-T-L %d-%d-%d, goals per game %.2f to %.2f\n",
                    useSearch ? "search" : "script", games, win, tie, games - win - tie, (double)gf / games, (double)ga / games);
    }
}
