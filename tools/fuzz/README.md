# Fuzzing what a stranger can send

Three libFuzzer programs with AddressSanitizer and UndefinedBehaviorSanitizer, for Linux and macOS:

- **DecodeFuzz**: every decoder of `common/Protocol.h` on any bytes. Tens of thousands of inputs a second.
- **ServerFuzz**: a real server with the host's game, two players and a stranger who never said hello, all sending
  anything in any order, with drops, rejoins and time passing; or with nobody hosting, as on a dedicated server, with
  a password, which one of them proves as a joiner by address does, or with shared storage as one pile, weapons and armor in it
  (off in the mod still). It starts
  from single messages and from the sequences in `Scenarios.h` (a frame lent, an item dropped and taken...). It also checks
  that a game can read whatever the server passes on. A few inputs a second per process, because each gets a server of its own.
- **LinkFuzz**: the encrypted link's two ends (`common/SecureLink.h`) with someone on the wire between them, who holds packets
  back, sends them again, changes, cuts or makes them up. An end may hand on only what the other sealed, once.

A crash, an overflow, a hang (10 s) or a huge allocation (256 MB at once) is a finding. The plugin's own handlers in
`src/` need the game and are not covered.

## Building

A project of its own: `xmake.lua` in this folder, not the mod's. It needs clang with libFuzzer; Apple's clang has none.
On a Mac, with Homebrew's:

```sh
LLVM=$(brew --prefix llvm)
xmake f -y -P tools/fuzz --toolchain=llvm --sdk=$LLVM --cxflags=-D_LIBCPP_DISABLE_AVAILABILITY \
    --ldflags="-L$LLVM/lib/c++ -Wl,-rpath,$LLVM/lib/c++"
xmake build -y -P tools/fuzz
```

They land in `build/<platform>/<arch>/release/`. Linux has not been tried yet.

## Running

```sh
cd build/macosx/arm64/release && mkdir -p corpus found
./ServerFuzz --seeds seeds      # one valid packet of every message type (tests/ProtocolSamples.h), and the scenarios
./ServerFuzz -fork=6 -ignore_crashes=1 -ignore_timeouts=1 -ignore_ooms=1 -max_total_time=600 -timeout=10 \
    -malloc_limit_mb=256 -max_len=40000 -artifact_prefix=found/ corpus seeds
```

The same for DecodeFuzz and LinkFuzz, with folders of its own. Each finding is a file in `found/`; `./ServerFuzz found/<file>` runs it
again and prints the stack. With `FUZZ_SAY=1` it also lists what the server sent each peer, to see how far a sequence got.

After a run, whether it reached everything:

```sh
FUZZ_COUNT=1 ./ServerFuzz -runs=0 -max_len=40000 corpus seeds
```

It lists how many messages of each type were taken, and ends with an error when one never was. In ServerFuzz a message counts
once its handler in `common/server` has read it, past the join and the checks before that (`CountedServer.h`); in
DecodeFuzz once a decoder has. The seeds alone reach every type, so a type that is missed is a new one whose decoder is not
in the list in `CountedServer.h`, one without a sample or a scenario, or one whose handler has begun to ask for more. A type no input can bring there goes in `NEVER` (`ServerFuzz.cpp`),
with the reason.

A finding is a security fault until shown otherwise: it does not go into a public issue or pull request.

It runs by hand, not in CI: a useful run takes far longer than a check should, and a finding would stand in a public log.
