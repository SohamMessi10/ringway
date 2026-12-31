#pragma once

// A ring for one producer and one consumer, without locks. docs/design.md
// gives the argument for each acquire and release below.

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace ringway {

// Apple Silicon's cache line, and two of x86's. Fixed, not taken from the
// compiler, because it is part of the layout that two processes share.
inline constexpr std::size_t kCacheLine = 128;

// A message is copied byte for byte, possibly into another process.
template <class T>
concept Message = std::is_trivially_copyable_v<T> && std::is_default_constructible_v<T> && alignof(T) <= kCacheLine;

// Both counters only go up. Each is written by one side alone, and has a cache
// line of its own so that writing one doesn't slow down the other side.
struct Counters {
  alignas(kCacheLine) std::atomic<std::uint64_t> published{0};
  alignas(kCacheLine) std::atomic<std::uint64_t> consumed{0};
};
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(sizeof(Counters) == 2 * kCacheLine);

[[nodiscard]] constexpr bool is_valid_capacity(std::uint64_t capacity) noexcept {
  return std::has_single_bit(capacity) && capacity <= (std::uint64_t{1} << 32U);
}

// The writing end. Use it from one thread at a time, and have only one of them
// per ring. It continues from the ring's counters, so it may be a new one.
template <Message T>
class Producer {
 public:
  Producer(Counters& counters, T* slots, std::uint64_t capacity) noexcept
      : counters_(&counters),
        slots_(slots),
        capacity_(capacity),
        published_(counters.published.load(std::memory_order_relaxed)),
        consumed_seen_(counters.consumed.load(std::memory_order_acquire)) {}

  // Writes one message, or returns false at once if the ring is full.
  [[nodiscard]] bool try_push(const T& message) noexcept {
    if (published_ - consumed_seen_ >= capacity_) {
      // Pairs with the consumer's release: a slot seen as free is no longer
      // being read.
      consumed_seen_ = counters_->consumed.load(std::memory_order_acquire);
      if (published_ - consumed_seen_ >= capacity_) return false;
    }
    slots_[published_ & (capacity_ - 1)] = message;
    ++published_;
    // Release: whoever sees the new count also sees the message.
    counters_->published.store(published_, std::memory_order_release);
    return true;
  }

  [[nodiscard]] std::uint64_t published() const noexcept { return published_; }

 private:
  Counters* counters_;
  T* slots_;
  std::uint64_t capacity_;
  std::uint64_t published_;
  std::uint64_t consumed_seen_;
};

// The reading end, under the same rules as Producer.
template <Message T>
class Consumer {
 public:
  Consumer(Counters& counters, const T* slots, std::uint64_t capacity) noexcept
      : counters_(&counters),
        slots_(slots),
        capacity_(capacity),
        consumed_(counters.consumed.load(std::memory_order_relaxed)),
        published_seen_(counters.published.load(std::memory_order_acquire)) {}

  // Takes the oldest message, or returns false at once if there is none.
  [[nodiscard]] bool try_pop(T& message) noexcept {
    if (consumed_ == published_seen_) {
      // Pairs with the producer's release: a message seen as counted is
      // completely written.
      published_seen_ = counters_->published.load(std::memory_order_acquire);
      if (consumed_ == published_seen_) return false;
    }
    message = slots_[consumed_ & (capacity_ - 1)];
    ++consumed_;
    // Release: the copy above is finished before the slot counts as free.
    counters_->consumed.store(consumed_, std::memory_order_release);
    return true;
  }

  [[nodiscard]] std::uint64_t consumed() const noexcept { return consumed_; }

 private:
  Counters* counters_;
  const T* slots_;
  std::uint64_t capacity_;
  std::uint64_t consumed_;
  std::uint64_t published_seen_;
};

// A ring inside one process, for two threads.
template <Message T, std::size_t Capacity>
class LocalRing {
  static_assert(is_valid_capacity(Capacity), "the capacity must be a power of two, and at most 2^32");

 public:
  LocalRing() = default;
  LocalRing(const LocalRing&) = delete;
  LocalRing& operator=(const LocalRing&) = delete;

  [[nodiscard]] Producer<T> producer() noexcept { return {counters_, slots_.data(), Capacity}; }
  [[nodiscard]] Consumer<T> consumer() noexcept { return {counters_, slots_.data(), Capacity}; }

 private:
  Counters counters_;
  alignas(kCacheLine) std::array<T, Capacity> slots_{};
};

}  // namespace ringway
