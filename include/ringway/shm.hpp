#pragma once

// The ring in POSIX shared memory, for two processes on one machine.
// docs/design.md, "Shared memory", gives the layout.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "ringway/ring.hpp"

namespace ringway {

enum class ShmError : std::uint8_t {
  kNone,
  kBadName,         // not "/name", or longer than macOS allows
  kBadCapacity,     // not a power of two, or too large for memory
  kAlreadyExists,   // create: another ring, or one left by a killed process
  kNotFound,        // open: nothing has that name
  kNotReady,        // open: the creator hasn't finished; try again
  kNotARing,        // open: something else has that name
  kVersion,         // open: made by a Ringway with another layout
  kMessageType,     // open: made for another message type or size
  kSystem,          // the operating system refused; see system_error
};

[[nodiscard]] std::string_view describe(ShmError error) noexcept;

// macOS's limit (PSHMNAMLEN), used everywhere so that a name that works on
// Linux also works there.
inline constexpr std::size_t kMaxShmName = 31;

namespace detail {

inline constexpr std::uint32_t kLayoutVersion = 1;
inline constexpr std::uint64_t kMagic = 0x31594157474e4952;  // "RINGWAY1" in memory on a little-endian machine

struct ShmHeader {
  std::atomic<std::uint64_t> state;  // 0, then kMagic once everything else is in place
  std::uint32_t version;
  std::uint32_t slot_size;
  std::uint64_t capacity;
  std::uint64_t message_type;
  Counters counters;
};
static_assert(offsetof(ShmHeader, version) == 8);
static_assert(offsetof(ShmHeader, slot_size) == 12);
static_assert(offsetof(ShmHeader, capacity) == 16);
static_assert(offsetof(ShmHeader, message_type) == 24);
static_assert(offsetof(ShmHeader, counters) == 128);
static_assert(sizeof(ShmHeader) == 384);

struct Expected {
  std::uint32_t slot_size;
  std::uint64_t message_type;
};

// A mapping of one shared memory object. The process that created it removes
// its name when done; processes that already have it open keep their mapping.
class Segment {
 public:
  Segment() = default;
  Segment(Segment&& other) noexcept;
  Segment& operator=(Segment&& other) noexcept;
  Segment(const Segment&) = delete;
  Segment& operator=(const Segment&) = delete;
  ~Segment();

  ShmError create(std::string_view name, Expected expected, std::uint64_t capacity);
  ShmError open(std::string_view name, Expected expected);

  [[nodiscard]] ShmHeader& header() const noexcept { return *static_cast<ShmHeader*>(memory_); }
  [[nodiscard]] std::byte* slots() const noexcept { return static_cast<std::byte*>(memory_) + sizeof(ShmHeader); }
  [[nodiscard]] int system_error() const noexcept { return system_error_; }

 private:
  void close() noexcept;
  ShmError fail_system() noexcept;

  void* memory_ = nullptr;
  std::size_t size_ = 0;
  std::string owned_name_;  // set only in the creator
  int system_error_ = 0;
};

}  // namespace detail

// `MessageType` is any number that both programs agree on. Change it whenever
// the meaning of the message's bytes changes, even if its size does not.
template <Message T, std::uint64_t MessageType>
class ShmRing {
 public:
  struct Result {
    std::optional<ShmRing> ring;
    ShmError error = ShmError::kNone;
    int system_error = 0;  // errno, for kSystem
  };

  [[nodiscard]] static Result create(std::string_view name, std::uint64_t capacity) {
    ShmRing ring;
    return finish(ring, ring.segment_.create(name, kExpected, capacity));
  }
  [[nodiscard]] static Result open(std::string_view name) {
    ShmRing ring;
    return finish(ring, ring.segment_.open(name, kExpected));
  }

  [[nodiscard]] Producer<T> producer() const noexcept { return {segment_.header().counters, slots(), capacity()}; }
  [[nodiscard]] Consumer<T> consumer() const noexcept { return {segment_.header().counters, slots(), capacity()}; }
  [[nodiscard]] std::uint64_t capacity() const noexcept { return segment_.header().capacity; }

 private:
  static constexpr detail::Expected kExpected{sizeof(T), MessageType};

  ShmRing() = default;
  static Result finish(ShmRing& ring, ShmError error) {
    if (error != ShmError::kNone) return {std::nullopt, error, ring.segment_.system_error()};
    return {std::move(ring), ShmError::kNone, 0};
  }
  // T may be copied bytewise, so its bytes in the mapping are a T.
  [[nodiscard]] T* slots() const noexcept { return reinterpret_cast<T*>(segment_.slots()); }

  detail::Segment segment_;
};

// Removes a name left behind by a process that was killed. Returns false if
// there was nothing to remove.
bool remove_shm(std::string_view name) noexcept;

}  // namespace ringway
