# Progress

Next: the first unchecked item. An item is checked only after its tests were run.

- [x] 01 `docs(design):` memory ordering, layout and policies
- [x] 02 `feat(ring):` ring inside one process, with the CMake build
- [x] 03 `test(ring):` two-thread stress under ThreadSanitizer
- [ ] 04 `ci:` build and test on Linux and macOS
- [ ] 05 `feat(shm):` ring in POSIX shared memory with a versioned header
- [ ] 06 `feat(cli):` send messages between two programs
- [ ] 07 `feat(backpressure):` block and fail-fast policies, with timeouts
- [ ] 08 `feat(recovery):` heartbeat, so each side notices that the other died
- [ ] 09 `test(recovery):` kill -9 either side at random moments
- [ ] 10 `feat(backpressure):` drop oldest, with a sequence number in each slot
- [ ] 11 `feat(multi):` several consumers, each with its own position
- [ ] 12 `perf:` latency against pipes and Unix domain sockets, with and without padding
- [ ] 13 `feat(demo):` Itchline to Ringway to a top-of-book reader
- [ ] 14 `docs:` results, method and limits

## Verification

Cloud workspace: Linux x86-64, 2 cores, GCC 13.3.0, Clang 18.1.3, CMake 3.28.3. Nothing has run on a Mac yet.

- **02 (2026-12-30):** `ctest` 8/8 with GCC in `dev` and `asan`, and with Clang in `dev`. All on one thread, so
  this says nothing yet about the memory ordering.
- **03 (2026-12-30):** `ctest` 12/12 in `dev`, `asan` and `tsan` with GCC, and in `release` with Clang. Six
  deliberate bugs, one at a time: replacing any one acquire or release with relaxed (four of them), counting a
  slot as free before copying it, and accepting one message too many. ThreadSanitizer caught all six. The
  optimized build without it caught only the last two, so on this x86 machine ordinary tests can't see a
  memory-ordering mistake.
