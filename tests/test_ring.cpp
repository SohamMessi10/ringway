#include "ringway/ring.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <random>
#include <string>

using ringway::Consumer;
using ringway::Counters;
using ringway::LocalRing;
using ringway::Producer;

TEST_CASE("an empty ring has nothing to take") {
  LocalRing<int, 4> ring;
  auto consumer = ring.consumer();
  int out = 7;
  CHECK_FALSE(consumer.try_pop(out));
  CHECK(out == 7);
}

TEST_CASE("messages come out in the order they went in") {
  LocalRing<int, 4> ring;
  auto producer = ring.producer();
  auto consumer = ring.consumer();
  for (int i = 1; i <= 3; ++i) REQUIRE(producer.try_push(i));
  for (int i = 1; i <= 3; ++i) {
    int out = 0;
    REQUIRE(consumer.try_pop(out));
    CHECK(out == i);
  }
  int out = 0;
  CHECK_FALSE(consumer.try_pop(out));
}

TEST_CASE("every slot can be used, and a full ring refuses without losing anything") {
  LocalRing<int, 4> ring;
  auto producer = ring.producer();
  auto consumer = ring.consumer();
  for (int i = 0; i < 4; ++i) REQUIRE(producer.try_push(i));
  CHECK_FALSE(producer.try_push(99));

  int out = -1;
  REQUIRE(consumer.try_pop(out));
  CHECK(out == 0);
  REQUIRE(producer.try_push(4));
  CHECK_FALSE(producer.try_push(99));
  for (int i = 1; i <= 4; ++i) {
    REQUIRE(consumer.try_pop(out));
    CHECK(out == i);
  }
}

TEST_CASE("a ring of one slot works") {
  LocalRing<int, 1> ring;
  auto producer = ring.producer();
  auto consumer = ring.consumer();
  for (int i = 0; i < 5; ++i) {
    REQUIRE(producer.try_push(i));
    CHECK_FALSE(producer.try_push(99));
    int out = -1;
    REQUIRE(consumer.try_pop(out));
    CHECK(out == i);
  }
}

TEST_CASE("a new end continues where the last one stopped") {
  LocalRing<int, 4> ring;
  {
    auto producer = ring.producer();
    REQUIRE(producer.try_push(1));
    REQUIRE(producer.try_push(2));
    auto consumer = ring.consumer();
    int out = 0;
    REQUIRE(consumer.try_pop(out));
  }
  auto producer = ring.producer();
  auto consumer = ring.consumer();
  CHECK(producer.published() == 2);
  CHECK(consumer.consumed() == 1);
  REQUIRE(producer.try_push(3));
  for (int expected : {2, 3}) {
    int out = 0;
    REQUIRE(consumer.try_pop(out));
    CHECK(out == expected);
  }
}

TEST_CASE("the counters may pass the largest 64-bit number") {
  // Unsigned arithmetic wraps, so the difference stays right. It would take
  // centuries to get here, which is why it is worth a test.
  Counters counters;
  int slots[4] = {};
  const auto start = std::numeric_limits<std::uint64_t>::max() - 1;
  counters.published = start;
  counters.consumed = start;
  Producer<int> producer(counters, slots, 4);
  Consumer<int> consumer(counters, slots, 4);
  for (int round = 0; round < 3; ++round) {
    for (int i = 0; i < 4; ++i) REQUIRE(producer.try_push(i));
    CHECK_FALSE(producer.try_push(99));
    for (int i = 0; i < 4; ++i) {
      int out = -1;
      REQUIRE(consumer.try_pop(out));
      CHECK(out == i);
    }
  }
}

TEST_CASE("random pushes and pops match a plain queue") {
  std::mt19937 rng(20261230);
  LocalRing<std::uint32_t, 8> ring;
  auto producer = ring.producer();
  auto consumer = ring.consumer();
  std::deque<std::uint32_t> model;
  for (std::uint32_t i = 0; i < 100'000; ++i) {
    if (rng() % 2 == 0) {
      const bool pushed = producer.try_push(i);
      REQUIRE(pushed == (model.size() < 8));
      if (pushed) model.push_back(i);
    } else {
      std::uint32_t out = 0;
      const bool popped = consumer.try_pop(out);
      REQUIRE(popped == !model.empty());
      if (popped) {
        REQUIRE(out == model.front());
        model.pop_front();
      }
    }
  }
}

TEST_CASE("only sensible capacities and plain messages are accepted") {
  STATIC_CHECK(ringway::is_valid_capacity(1));
  STATIC_CHECK(ringway::is_valid_capacity(1024));
  STATIC_CHECK_FALSE(ringway::is_valid_capacity(0));
  STATIC_CHECK_FALSE(ringway::is_valid_capacity(6));
  STATIC_CHECK_FALSE(ringway::is_valid_capacity(std::uint64_t{1} << 33U));
  STATIC_CHECK(ringway::Message<int>);
  STATIC_CHECK_FALSE(ringway::Message<std::string>);
  STATIC_CHECK_FALSE(ringway::Message<std::unique_ptr<int>>);
}
