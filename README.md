# Ringway

A message ring in shared memory, written in C++20. One process writes fixed-size messages and another
reads them, without locks and without a system call per message.

It is the link between two of my other projects: [Itchline](https://github.com/SohamMessi10/itchline)
decodes a market data feed, and a separate strategy process needs the result quickly.

**Status:** early. [PROGRESS.md](PROGRESS.md) says what works. [docs/design.md](docs/design.md) explains the
memory ordering, the layout in shared memory and what is left out.
