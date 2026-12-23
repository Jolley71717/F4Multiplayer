# Fuzzing what a stranger can send

Two libFuzzer programs with AddressSanitizer and UndefinedBehaviorSanitizer, for Linux and macOS:

- **DecodeFuzz**: every decoder of `common/Protocol.h` on any bytes. Tens of thousands of inputs a second.
- **ServerFuzz**: a real server with the host's game, two players and a stranger who never said hello, all sending
  anything in any order, with drops, rejoins and time passing; or with nobody hosting, as on a dedicated server. It starts
  from single messages and from the sequences in `Scenarios.h` (a frame lent, an item dropped and taken...). It also checks
  that a game can read whatever the server passes on. A few inputs a second per process, because each gets a server of its own.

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

Both land in `build/<platform>/<arch>/release/`. Linux has not been tried yet.

## Running

```sh
cd build/macosx/arm64/release && mkdir -p corpus found
./ServerFuzz --seeds seeds      # one valid packet of every message type (tests/ProtocolSamples.h), and the scenarios
./ServerFuzz -fork=6 -ignore_crashes=1 -ignore_timeouts=1 -ignore_ooms=1 -max_total_time=600 -timeout=10 \
    -malloc_limit_mb=256 -max_len=40000 -artifact_prefix=found/ corpus seeds
```

The same for DecodeFuzz, with folders of its own. Each finding is a file in `found/`; `./ServerFuzz found/<file>` runs it
again and prints the stack. With `FUZZ_SAY=1` it also lists what the server sent each peer, to see how far a sequence got.

A finding is a security fault until shown otherwise: it does not go into a public issue or pull request.

It runs by hand, not in CI: a useful run takes far longer than a check should, and a finding would stand in a public log.
