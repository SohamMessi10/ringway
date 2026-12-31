# Ringway

A message ring in shared memory, written in C++20. One process writes fixed-size messages and another
reads them, without locks and without a system call per message.

It is the link between two of my other projects: [Itchline](https://github.com/SohamMessi10/itchline)
decodes a market data feed, and a separate strategy process needs the result quickly.

**Status:** early. [PROGRESS.md](PROGRESS.md) says what works. [docs/design.md](docs/design.md) explains the
memory ordering, the layout in shared memory and what is left out.

## Try it

You need CMake 3.25 or newer, Ninja, Python 3.9 or newer and a C++20 compiler. The first build downloads Catch2.

```sh
cmake --preset release
cmake --build --preset release
ctest --preset release
```

In one terminal, wait for messages:

```sh
build/release/ringway recv /demo
```

In another, send some:

```sh
printf 'bid 100.25\nask 100.27\n' | build/release/ringway send /demo
```

The bytes go through shared memory. The receiver prints them and stops when the sender is done.

In C++, a ring carries any plain struct:

```cpp
struct Quote { std::uint64_t bid, ask; };
using Quotes = ringway::ShmRing<Quote, 1>;  // 1: a number both programs agree on

auto created = Quotes::create("/quotes", 1024);  // in one process
auto opened = Quotes::open("/quotes");           // in the other
```

`create` and `open` return the ring or the reason there is none. `ring->producer()` has `try_push`, and
`ring->consumer()` has `try_pop`. Neither ever waits.
