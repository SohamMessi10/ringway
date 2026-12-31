# Ringway design

## What it is for

One producer sends fixed-size messages to one consumer, in the same process or in another one on the same
machine. Messages arrive in order, whole, and once. The two sides never take a lock, so neither can be
stopped by the other being paused by the operating system in the middle of an update.

## The ring

The ring has `capacity` slots, a power of two, and two counters that only ever go up:

- `published`: how many messages the producer has written. Only the producer changes it.
- `consumed`: how many messages the consumer has taken. Only the consumer changes it.

Message `n` lives in slot `n & (capacity - 1)`. The ring is empty when the counters are equal and full when
they differ by `capacity`. Because the counters are not wrapped, empty and full can't be confused, and every
slot can be used. They are 64 bits wide: at a billion messages a second, one would take over 500 years to
overflow.

## Memory ordering

The compiler and the processor may both reorder ordinary reads and writes. On Apple Silicon and other Arm
chips the processor really does, more than on x86, so code that is wrong here can pass every test on an Intel
machine. Two pairs of operations make it right:

| Writer | Reader | What the pair guarantees |
| --- | --- | --- |
| producer writes the slot, then stores `published` with **release** | consumer loads `published` with **acquire**, then reads the slot | a consumer that sees message `n` counted also sees all of its bytes |
| consumer copies the slot out, then stores `consumed` with **release** | producer loads `consumed` with **acquire**, then writes the slot | a producer that sees a slot freed can't overwrite bytes still being read |

Each side reads its own counter with relaxed ordering, since nobody else writes it. Sequentially consistent
ordering would also be correct. It is not needed: no decision here depends on the order of two different
variables written by two different threads.

### Remembering the other side's counter

Reading a counter that another core has just written means fetching its cache line. Each side therefore keeps
its last reading of the other's counter and reads again only when that reading says "full" or "empty". An old
reading is safe: the counters only go up, so it can only understate the free or the filled slots.

## Cache lines

If both counters shared a cache line, each write by one side would take the line away from the other, though
neither needs the other's value: false sharing. Each counter has 128 bytes to itself. That is the line size on
Apple Silicon (`sysctl hw.cachelinesize`), and a multiple of the 64 bytes on x86. The number is fixed instead
of taken from `std::hardware_destructive_interference_size`, because two programs built by different compilers
have to agree on where the counters are.

Whether the padding helps, and by how much, is a claim to measure, not to assume. No number is given until the
benchmark exists.

## When the ring is full

The ring itself only reports that it is full. What to do about it is the caller's choice, and three policies
are planned:

| Policy | The producer | Suits |
| --- | --- | --- |
| block | waits for a free slot | a consumer that must see everything |
| fail fast | is told at once and decides | a producer that must never wait |
| drop oldest | overwrites the oldest message | a consumer that only wants the latest state |

Drop oldest is not a small variation. The producer would overwrite a slot that the consumer may be reading, so
it needs a different protocol, with a sequence number in each slot.

## Shared memory

The ring lives in a POSIX shared memory object. A header in front of it lets the second process check that it
is looking at the ring it expects, before it reads a single message.

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 8 | state: 0 until the ring is ready, then the magic number |
| 8 | 4 | layout version |
| 12 | 4 | size of one slot |
| 16 | 8 | capacity |
| 24 | 8 | message type, a number that both programs agree on |
| 128 | 8 | `published` |
| 256 | 8 | `consumed` |
| 384 | slot size × capacity | slots |

- The creator writes the state last, with release, and the other side loads it with acquire. So a process that
  attaches early sees "not ready", never half a header.
- Integers are in the machine's own byte order. Both processes are on the same machine.
- Messages must be trivially copyable, and must not hold pointers, which mean nothing in another process.
- Names start with `/`, hold no other `/` and are at most 31 bytes long: macOS allows no more
  (`PSHMNAMLEN` in Apple's `posix_shm.c`).
- On macOS the size of a shared memory object can be set only once and is rounded up to whole pages. So
  attaching checks that the object is large enough, not that its size is exact.

## Limits

- One producer and one consumer. Nothing yet stops a second producer from attaching and corrupting the count.
- If a process dies, the other isn't told. A heartbeat is planned.
- Programs that share a ring trust each other. The slot index is always masked, so wrong counters can't make
  either side read outside the ring, but they can make it read nonsense.
- A process that is killed leaves its shared memory object behind until someone removes it or the machine
  restarts.
