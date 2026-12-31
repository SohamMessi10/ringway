# Progress

Next: the first unchecked item. An item is checked only after its tests were run.

- [x] 01 `docs(design):` memory ordering, layout and policies
- [x] 02 `feat(ring):` ring inside one process, with the CMake build
- [x] 03 `test(ring):` two-thread stress under ThreadSanitizer
- [ ] 04 `ci:` build and test on Linux and macOS (written; check it once its first run on GitHub passes)
- [x] 05 `feat(shm):` ring in POSIX shared memory with a versioned header
- [x] 06 `feat(cli):` send messages between two programs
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
- **05 (2026-12-30), done before 04 so that CI covers it from its first run:** `ctest` 22/22 in `dev`, `asan`
  and `tsan` with GCC and in `release` with Clang. One test forks a second process, which opens the ring by name
  and sends 200,000 messages. ThreadSanitizer sees only one process at a time, so the ordering across processes
  rests on the two-thread tests of the same code. Four deliberate bugs were each caught: size not checked,
  message type not checked, name left behind, and an existing ring taken over.
- **06 (2026-12-30):** `ctest` 23/23 in all four builds, and 15 more runs in `release` without a failure.
  `cli.python` starts the real program as separate processes: 5,000,000 random bytes arrive unchanged through a
  ring that holds about 1 MB, an interrupted receiver removes its ring, and one that is killed leaves a ring
  that `ringway remove` clears. Known gap: a sender whose receiver was killed waits for ever once the ring is
  full. Item 08 fixes that.
- **04 (2026-12-30), IMPLEMENTED, not verified:** the repository isn't on GitHub yet, so the workflow has never
  run. Its Linux commands were run from a clean clone with the pinned Catch2 download, 23/23 in `release`. The two
  Mac jobs matter most: they are the first run on an Arm processor, on macOS's shared memory, and with Apple's
  compiler.
