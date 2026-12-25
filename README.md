# Forkpoint

A C++20 game engine core built around one idea: **make copying the universe cheap, and
hard features become easy.**

A whole 6-on-6 hockey match is 372 bytes of flat memory. Copying it takes about 6.5 ns.
That one operation gives the engine:

- **An AI that looks ahead.** It simulates 256 futures in under a millisecond and picks the best plan.
- **Online play that hides lag.** Two players over UDP, with rollback netcode.
- **Time travel.** Rewind, change something, and play on from there.

![256 simulated futures of one moment](docs/demo.png)

## Contents

[Try it](#try-it) ·
[Play online](#play-online) ·
[Results](#results) ·
[Architecture](#architecture) ·
[The simulation](#1-the-simulation) ·
[Eight universes at once](#2-eight-universes-at-once) ·
[Future search](#3-future-search) ·
[Rollback netcode](#4-rollback-netcode) ·
[Wire protocol](#5-wire-protocol) ·
[Security](#6-security) ·
[Testing](#testing) ·
[Exercises](#exercises) ·
[Limits](#limits) ·
[Roadmap](#roadmap)

## Try it

**In a browser, nothing to install:** open `web/demo.html`. It is this engine compiled to
WebAssembly. Pause to see the futures, click a ghost puck to enter one, or scroll to the
lag lab.

**From source:** you need CMake 3.20+, a C++20 compiler, and an AVX2 CPU (most x86 PCs
since about 2015).

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build --output-on-failure

| Program | What it does |
|---|---|
| `build/bench` | Prints the timings below for your machine |
| `build/duel 100` | Plays 100 games of search AI against scripted AI |
| `build/netbot` | Headless online player, for testing connections |
| `build/play` | The game window (see next section) |

With Visual Studio, programs land in `build/Release`, and ctest needs `-C Release`.

| CMake option | Default | Purpose |
|---|---|---|
| `FORKPOINT_PLAY` | OFF | Build the window client. Downloads raylib 5.5 |
| `FORKPOINT_AVX2` | ON | Turn off for CPUs without AVX2 |
| `FORKPOINT_SANITIZE` | OFF | Address and undefined-behaviour sanitizers |
| `FORKPOINT_TSAN` | OFF | Thread sanitizer |

## Play online

Build the window client. On Debian or Ubuntu, raylib needs some headers first:

    sudo apt install libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DFORKPOINT_PLAY=ON
    cmake --build build

**Same computer, two terminals:**

    build/play host
    build/play join 127.0.0.1

**Same network:** the host runs `build/play host`, and the guest joins the host's local
address, such as `build/play join 192.168.1.20`.

**Over the internet:** the host must forward UDP port 7777 on their router and allow it
through their firewall. There is no NAT traversal or relay.

| Key | Action |
|---|---|
| WASD or arrows | Skate. Let go for half a second and the AI takes over |
| J or Space | Shoot. Hold up or down to choose the corner |
| K | Pass to the best-placed teammate |
| F1 | Show or hide network statistics |
| `-` and `=` | Less or more artificial lag, 10 ms a press |
| `[` and `]` | Less or more artificial packet loss, 5% a press |

You control the ringed skater, which is always your puck carrier or your skater closest
to the puck. The orange bars show how deep each rollback went.

![Host and guest windows over real UDP](docs/online.png)

Added lag and loss affect only that window's *outgoing* packets, so set both sides for a
symmetric bad connection. The options `--lag 60 --loss 5` set them at launch.

## Results

Measured on 2 virtual cores of a 2.3 GHz Intel Xeon with GCC 13.3 at -O3. Run `bench`
for your own.

| | |
|---|---|
| Fork a universe | 6.5 ns |
| One tick, scalar | 256 ns |
| 256 futures x 30 ticks, scalar | 2.0 ms |
| 256 futures x 30 ticks, AVX2, same single thread | 0.48 ms (4.2x faster) |
| 256 futures x 60 ticks, AVX2, one thread | 0.92 ms |
| Rewind 9 ticks and replay them | 2.2 us |

A tick lasts 16,667 us, so rollback is almost free here. That is why the netcode can afford
to be simple and always replay the whole world.

**Search AI against scripted AI, 300 two-minute games, swapping sides:**

| | Win | Tie | Loss | Goals per game |
|---|---|---|---|---|
| Search vs script | 289 | 11 | 0 | 5.02 to 0.75 |
| Script vs script (control) | 122 | 65 | 113 | 1.84 to 1.78 |

Read that with care. The search simulates its opponent using the exact script it is
facing, so its opponent model is perfect. A human is less predictable.

**Rollback on simulated networks, 60 seconds each** (figures from the host, stalls from both):

| Round trip | Lost packets | Rollbacks | Deepest | Stalled ticks |
|---|---|---|---|---|
| about 40 ms | 0% | 0 | 0 | 0 |
| about 100 ms | 3% | 1,230 | 4 ticks | 0 |
| about 200 ms | 10% | 1,167 | 7 ticks | 0 |
| about 300 ms | 25% | 928 | 12 ticks | 1 |

Those bots change direction 5 times a second, which is harsher than most people. Every run
ended with both machines bit-identical.

## Architecture

    keys ──► PlayerInput (3 bytes) ──► Peer ◄──── UDP packets ────► other machine
                                        │  connection, clocks, acks
                                        ▼
                                     Rollback
                                        │  guess, rewind, replay
                                        ▼
             Multiverse ─────────►  policy() + physics()  ◄───────── Timeline
             256 futures                World, 372 bytes              rewind

Each layer knows only the one below it. The simulation has never heard of networks. The
protocol has never heard of sockets: it takes bytes and a clock, which is why the tests can
run a minute of awful internet in milliseconds.

| File | Responsibility |
|---|---|
| `simd.h` | One float type in two widths: plain scalar and AVX2 |
| `world.h` | The flat world. Fork it, widen it, hash it |
| `sim.h` | One tick: AI policy, commands, physics |
| `multiverse.h` | 32 plans x 8 rolls of luck, and choosing between them |
| `timeline.h` | Local rewind |
| `jobs.h` | Fork-join thread pool |
| `player.h` | Turns a player's 3 bytes into an action |
| `rollback.h` | Prediction, rewinding, replaying |
| `protocol.h` | Packets, handshake, clock sync, desync detection |
| `simnet.h` | A bad network in a box, for tests and the lag lab |
| `udp.h`, `udp.cpp` | Real sockets on Linux, macOS and Windows |

### 1. The simulation

**The world is a value.** `WorldT` holds 93 32-bit words: positions, velocities, facing,
score, the random number state. No pointers, no containers, no padding. So:

- forking is `World copy = original;`
- comparing two machines is hashing 372 bytes
- a snapshot can never be half-updated or share state with another

**Same input, same bits.** Rollback works only if both machines compute exactly the same
result. IEEE 754 fully defines `+ - * /` and `sqrt`, so the engine uses only those plus
comparison and selection. It bans:

| Banned | Because |
|---|---|
| `sin`, `cos`, `exp` | Each maths library rounds differently |
| Fused multiply-add | One rounding instead of two changes the last bit |
| `-ffast-math` | Lets the compiler reorder arithmetic |
| `rcp`, `rsqrt` | Approximations differ between Intel and AMD |

A test pins the hash of a 60-second match. GCC, Clang, `-O0`, `-O3`, scalar, AVX2 and
WebAssembly all produce `9a235e2994ef6363`.

**Fast pucks do not tunnel.** A shot moves 0.57 m per tick, further than a goalie's reach
is forgiving. The puck is swept along its path, and the earliest contact wins, including the
goal line.

### 2. Eight universes at once

Usual SIMD advice is to process eight *skaters* at a time. That goes badly with 12 skaters
who each do something different. Forkpoint processes the same skater in eight *universes*:
word `i` of universe `L` is lane `L` of vector `i`.

`policy()` and `physics()` are templates over the width, so there is no second SIMD version
to keep in step. Branches become masks:

    // scalar thinking:  if (carrier == i) top = 7.8f; else top = 8.5f;
    F top = sel(w.carrier == F(i), F(7.8f), F(8.5f));

It is 4.2x faster, not 8x. The scalar version can skip a branch, while the wide one must do
the work if *any* of its eight universes needs it.

### 3. Future search

When a team has the puck, the search:

1. forks the world into 256 copies: 32 plans (shoot, pass or carry, in various directions) x 8 random seeds
2. simulates each for one second
3. scores each: +1 for a goal, -1 for conceding, otherwise a little for possession and position
4. averages each plan's 8 results and follows the best for 10 ticks, then looks again

**It does not cheat.** The world contains its random number state, so a naive search would
see tomorrow's dice. Every future is reseeded.

### 4. Rollback netcode

**The problem.** At 100 ms round trip, the other player's input arrives 3 ticks late. Waiting
for it makes your own controls feel like mud.

**The idea.** Do not wait. Guess, and fix it later:

1. Your input is applied 2 ticks after you press, and sent at once.
2. If the other player's input for this tick has not arrived, **guess**: their stick is where it last was, and they are not pressing a button.
3. When the real input arrives, compare it with the guess. Same? Nothing to do.
4. Different? **Restore** the saved world from that tick and **replay** up to now with the truth.

![The lag lab: two peers in one page](docs/lag-lab.png)

A worked example at 100 ms round trip:

    tick 100   you: skate up      them: no news, guess "still going left"
    tick 101   you: skate up      them: guess "still going left"
    tick 102   packet arrives: "at tick 100 I turned right"
               restore tick 100, replay 100 and 101 with "right"
               draw tick 102. Cost: about half a microsecond

Your own skater never waits. The other one is occasionally corrected, and the client glides
to the corrected position over a few frames so it does not visibly jump. That smoothing
affects only drawing.

**Four details that matter:**

- **Two ticks of input delay** (33 ms) hide small lag completely. At 40 ms round trip there are zero rollbacks. Without the delay there are 1,312.
- **A 15-tick limit on guessing.** Past 250 ms the game stalls rather than invent more. Stalling is honest. Long rollbacks look like teleporting.
- **Inputs are three bytes and carry no skater number.** Which skater you control depends on the world, and a rollback changes the world. Working it out inside the simulation keeps both sides agreeing.
- **Clock sync.** Two PCs never run at the same speed, and the one ahead does all the rolling back. Each packet says how far ahead its sender feels. Halving the difference cancels the lag, and whoever is ahead runs up to 10% slow until they match.

**Why rollback, not client-server prediction?** The world is tiny, there are two players, and
both need instant response. Rollback needs no server and only sends inputs. For 20 players
with hidden information, an authoritative server is the better choice.

### 5. Wire protocol

UDP, because TCP would hold back new inputs while resending old ones. Integers are written
byte by byte in little-endian order. Structs are never copied onto the wire.

    guest                          host
      │── Hello: nonce, build hash ─►│   host stores nothing
      │◄─ Welcome: build hash, token │   token = SipHash(secret, address, nonce)
      │── Inputs + token ───────────►│   token checks out: the match starts
      │◄═══════ Inputs, 60/s ═══════►│

The token also seeds the match. If the build hashes differ, the guest refuses to start,
because the game would desync later anyway.

**Inputs packet:** 58 bytes of fields, then 3 bytes per input.

| Field | Bytes | Purpose |
|---|---|---|
| magic, type | 4 + 1 | Ignore stray traffic |
| token, nonce | 8 + 8 | Prove this is the same connection |
| tick, lead | 4 + 2 | Clock sync |
| ack | 4 | "I have your inputs up to here" |
| sent, echo, held | 4 + 4 + 2 | Measure round-trip time |
| hash tick, hash | 4 + 8 | Detect desyncs |
| first, count | 4 + 1 | Which inputs follow |
| inputs | 3 each | Stick x, stick y, buttons |

**There are no retransmissions.** Each packet repeats every input not yet acknowledged, so
the next one to arrive repairs any loss. At 200 ms round trip that is roughly 100 bytes a
packet, or 6 KB/s each way.

**Desync detection.** Every 30 ticks each side hashes a tick that no late input can still
change, and sends it. A mismatch ends the match at once with a clear message.

### 6. Security

| Attack | Defence |
|---|---|
| Malformed packets | Bounds-checked reader. Every field is parsed and checked before any state changes. Trailing bytes are refused |
| Joining from a forged address | The host commits only after receiving a token it sent to that address |
| Filling the host's memory with fake joins | The host stores nothing until then |
| Using the host to flood someone | A reply is never larger than the request |
| Injecting into a match | Needs the right address and a 64-bit token |
| Editing your own game state | The hashes differ and the match ends |
| Impossible inputs | Range-checked on arrival and clamped in the simulation |

**What it does not stop.** Traffic is not encrypted, so someone who can read it can forge it.
Bots and aim helpers send legal inputs. A player can delay their packets on purpose. And on a
desync, neither side can prove who cheated. A ranked mode would need a server that replays
the inputs, which this engine makes cheap: at 256 ns a tick, a 10-minute match replays in
about 10 ms.

## Testing

| Test | What it proves |
|---|---|
| Golden hash | Every build computes the same match |
| Scalar vs AVX2 | 10,240 futures compared, bit for bit |
| Thread count | 1 and 4 threads give the same answers |
| Six network conditions | Both peers stay identical, and match a **referee** that replays the same inputs with no network |
| Flipped state | A desync is caught |
| Blackout | Stalls, recovers after 2 s, gives up after 5 s |
| Stranger with garbage | 40,000 mangled packets from the wrong address do not disturb the match |
| Malicious opponent | Mangled packets with a valid token never crash it or corrupt positions |
| Real UDP | Two processes on loopback with 100 ms round trip and 5% loss |

The referee matters most. Two peers agreeing could mean both are wrong in the same way.

## Exercises

Good ways to learn the code. The first two have been run, and the results are real.

1. **Break determinism.** Build `tests.cpp` with `-O3 -march=native -ffp-contract=fast` on a CPU with FMA. The golden hash fails, and all 10,240 scalar and AVX2 futures disagree.
2. **Remove the input delay.** Set `kDelay = 0` in `rollback.h` and run `net_tests`. On the 40 ms line, rollbacks go from 0 to 1,312.
3. **Guess differently.** In `Rollback::simulate`, predict a neutral stick instead of the last one. Compare the rollback counts and explain them.
4. **Forget something.** Add a `static int` counter that changes the physics. Which test catches it, and why does it not matter how small the effect is?
5. **Fix the thread pool.** A second core cut the 30-tick search from 0.48 ms to 0.27 ms in one benchmark run, but only to 0.46 ms in others. Profile it. Is it wake-up time, job size, or the two virtual cores sharing one real one?

## Limits

- Two players, IPv4, no NAT traversal, relay, matchmaking or encryption.
- Run on Linux and in Chrome. The Windows and macOS code is written but **not yet run**. The included CI workflow covers Windows, except the window client.
- Without AVX2 the engine falls back to scalar. ARM should therefore work but is untested.
- Simplified hockey: no offside, icing or penalties, and the puck can pass through a net from behind.
- Graphics are deliberately plain.

## Roadmap

1. Run CI on Windows and fix what it finds
2. Hot-reload the simulation and replay the last five seconds under the new code
3. A Vulkan renderer with a GPU-driven crowd
4. A NEON backend checked against the same golden hash
5. A referee server that verifies matches by replaying them

## Credits

The window client uses [raylib](https://www.raylib.com). The rollback approach follows the
ideas popularised by GGPO. SipHash is by Jean-Philippe Aumasson and Daniel J. Bernstein.
This code was written with AI assistance.
