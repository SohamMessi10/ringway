// Two threads at full speed. The checks below catch lost, repeated, reordered
// and half-written messages. The tsan preset also catches a missing acquire or
// release that happens to do no harm on the machine running the test.

#include "ringway/ring.hpp"

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>

namespace {

constexpr std::uint64_t kMessages = 300'000;

// Larger than a cache line, with every word derived from the sequence number,
// so a mix of two messages can't look like either.
struct Wide {
  std::array<std::uint64_t, 20> words;

  static Wide make(std::uint64_t sequence) {
    Wide wide{};
    for (std::size_t i = 0; i < wide.words.size(); ++i) wide.words[i] = sequence * 0x9E3779B97F4A7C15ULL + i;
    return wide;
  }
  [[nodiscard]] bool is(std::uint64_t sequence) const { return words == make(sequence).words; }
};

struct Result {
  std::uint64_t wrong = 0;
  std::uint64_t first_wrong = 0;
};

template <std::size_t Capacity>
Result run(std::uint64_t messages) {
  const auto ring = std::make_unique<ringway::LocalRing<Wide, Capacity>>();
  std::thread writer([&ring, messages] {
    auto producer = ring->producer();
    for (std::uint64_t i = 0; i < messages; ++i) {
      const auto message = Wide::make(i);
      while (!producer.try_push(message)) std::this_thread::yield();
    }
  });
  Result result;
  auto consumer = ring->consumer();
  for (std::uint64_t i = 0; i < messages; ++i) {
    Wide message{};
    while (!consumer.try_pop(message)) std::this_thread::yield();
    if (!message.is(i) && result.wrong++ == 0) result.first_wrong = i;
  }
  writer.join();
  Wide extra{};
  if (consumer.try_pop(extra)) ++result.wrong;
  return result;
}

}  // namespace

// A ring of one slot hands over on every message; a large one lets each side
// run ahead on its remembered counter.
TEMPLATE_TEST_CASE_SIG("two threads pass every message once, whole and in order", "[threads]",
                       ((std::size_t Capacity), Capacity), 1, 2, 64, 1024) {
  const auto result = run<Capacity>(Capacity == 1 ? kMessages / 10 : kMessages);
  INFO("first wrong message: " << result.first_wrong);
  CHECK(result.wrong == 0);
}
