#include "ringway/shm.hpp"

#include <catch2/catch_test_macros.hpp>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {

using ringway::ShmError;

struct Quote {
  std::uint64_t sequence;
  std::uint64_t check;
};
using Ring = ringway::ShmRing<Quote, 1>;

// Tests run at the same time as each other, so each has its own name.
class Name {
 public:
  explicit Name(const char* test) : name_("/rw-" + std::string(test) + "-" + std::to_string(::getpid())) {
    ringway::remove_shm(name_);
  }
  ~Name() { ringway::remove_shm(name_); }
  Name(const Name&) = delete;
  Name& operator=(const Name&) = delete;
  operator std::string_view() const { return name_; }
  [[nodiscard]] const char* c_str() const { return name_.c_str(); }

 private:
  std::string name_;
};

// Raw access to an object, to damage it in ways the class never would.
void with_header(const Name& name, auto&& change) {
  const int fd = ::shm_open(name.c_str(), O_RDWR, 0);
  REQUIRE(fd >= 0);
  void* memory = ::mmap(nullptr, sizeof(ringway::detail::ShmHeader), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  ::close(fd);
  REQUIRE(memory != MAP_FAILED);
  change(*static_cast<ringway::detail::ShmHeader*>(memory));
  ::munmap(memory, sizeof(ringway::detail::ShmHeader));
}

}  // namespace

TEST_CASE("what one end writes, a separately opened end reads", "[shm]") {
  const Name name("pass");
  const auto created = Ring::create(name, 8);
  REQUIRE(created.error == ShmError::kNone);
  const auto opened = Ring::open(name);
  REQUIRE(opened.error == ShmError::kNone);
  CHECK(opened.ring->capacity() == 8);

  auto producer = created.ring->producer();
  auto consumer = opened.ring->consumer();
  REQUIRE(producer.try_push({5, 50}));
  Quote out{};
  REQUIRE(consumer.try_pop(out));
  CHECK((out.sequence == 5 && out.check == 50));
  CHECK_FALSE(consumer.try_pop(out));
}

TEST_CASE("two processes pass every message once and in order", "[shm]") {
  constexpr std::uint64_t kMessages = 200'000;
  const Name name("fork");
  const auto created = Ring::create(name, 64);
  REQUIRE(created.error == ShmError::kNone);

  const pid_t child = ::fork();
  REQUIRE(child >= 0);
  if (child == 0) {
    // Its own mapping, at its own address. Exit without running Catch2's code.
    const auto opened = Ring::open(name);
    if (opened.error != ShmError::kNone) ::_exit(2);
    auto producer = opened.ring->producer();
    for (std::uint64_t i = 0; i < kMessages; ++i) {
      while (!producer.try_push({i, ~i})) std::this_thread::yield();
    }
    ::_exit(0);
  }

  auto consumer = created.ring->consumer();
  std::uint64_t wrong = 0;
  std::uint64_t received = 0;
  bool child_gone = false;
  int status = -1;
  while (received < kMessages) {
    Quote out{};
    if (consumer.try_pop(out)) {
      if (out.sequence != received || out.check != ~received) ++wrong;
      ++received;
    } else if (child_gone) {
      break;  // it stopped early, and everything it wrote was read
    } else if (::waitpid(child, &status, WNOHANG) == child) {
      child_gone = true;
    } else {
      std::this_thread::yield();
    }
  }
  if (!child_gone) REQUIRE(::waitpid(child, &status, 0) == child);
  CHECK((WIFEXITED(status) && WEXITSTATUS(status) == 0));
  CHECK(received == kMessages);
  CHECK(wrong == 0);
}

TEST_CASE("messages wait in the ring for a consumer that comes later", "[shm]") {
  const Name name("later");
  const auto created = Ring::create(name, 4);
  REQUIRE(created.error == ShmError::kNone);
  REQUIRE(created.ring->producer().try_push({1, 1}));
  {
    const auto first = Ring::open(name);
    Quote out{};
    REQUIRE(first.ring->consumer().try_pop(out));
  }
  REQUIRE(created.ring->producer().try_push({2, 2}));
  const auto second = Ring::open(name);
  Quote out{};
  auto consumer = second.ring->consumer();
  REQUIRE(consumer.try_pop(out));
  CHECK(out.sequence == 2);  // not 1 again
}

TEST_CASE("a ring is never taken over, and its creator removes it", "[shm]") {
  const Name name("owner");
  {
    auto created = Ring::create(name, 4);
    REQUIRE(created.error == ShmError::kNone);
    CHECK(Ring::create(name, 4).error == ShmError::kAlreadyExists);
    const auto moved = std::move(created.ring);
    CHECK(Ring::open(name).error == ShmError::kNone);  // moving and opening remove nothing
    CHECK(Ring::open(name).error == ShmError::kNone);
  }
  CHECK(Ring::open(name).error == ShmError::kNotFound);
}

TEST_CASE("an open ring outlives its creator", "[shm]") {
  const Name name("outlive");
  auto created = Ring::create(name, 4);
  REQUIRE(created.ring->producer().try_push({9, 9}));
  const auto opened = Ring::open(name);
  created.ring.reset();
  Quote out{};
  REQUIRE(opened.ring->consumer().try_pop(out));
  CHECK(out.sequence == 9);
}

TEST_CASE("a ring for other messages is refused", "[shm]") {
  const Name name("type");
  const auto created = Ring::create(name, 4);
  REQUIRE(created.error == ShmError::kNone);
  CHECK(ringway::ShmRing<Quote, 2>::open(name).error == ShmError::kMessageType);
  CHECK(ringway::ShmRing<std::uint64_t, 1>::open(name).error == ShmError::kMessageType);
}

TEST_CASE("a header that isn't right is refused", "[shm]") {
  const Name name("header");
  const auto created = Ring::create(name, 4);
  REQUIRE(created.error == ShmError::kNone);
  const auto open_after = [&](auto&& change) {
    with_header(name, change);
    return Ring::open(name).error;
  };
  using Header = ringway::detail::ShmHeader;
  CHECK(open_after([](Header& h) { h.state = 0; }) == ShmError::kNotReady);
  CHECK(open_after([](Header& h) { h.state = 12345; }) == ShmError::kNotARing);
  CHECK(open_after([](Header& h) { h.state = ringway::detail::kMagic, h.version = 2; }) == ShmError::kVersion);
  // Capacities that would lead outside the mapping.
  CHECK(open_after([](Header& h) { h.version = 1, h.capacity = 1U << 20U; }) == ShmError::kNotARing);
  CHECK(open_after([](Header& h) { h.capacity = 3; }) == ShmError::kNotARing);
  CHECK(open_after([](Header& h) { h.capacity = 0; }) == ShmError::kNotARing);
  CHECK(open_after([](Header& h) { h.capacity = 4; }) == ShmError::kNone);
}

TEST_CASE("an object whose size isn't set yet is not ready", "[shm]") {
  const Name name("empty");
  const int fd = ::shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
  REQUIRE(fd >= 0);
  ::close(fd);
  CHECK(Ring::open(name).error == ShmError::kNotReady);
}

TEST_CASE("bad names and capacities are refused before anything is created", "[shm]") {
  for (const std::string bad : {"", "/", "name", "/a/b", "/0123456789012345678901234567890"}) {
    INFO(bad);
    CHECK(Ring::create(bad, 4).error == ShmError::kBadName);
    CHECK(Ring::open(bad).error == ShmError::kBadName);
  }
  const Name name("capacity");
  for (const std::uint64_t bad : {std::uint64_t{0}, std::uint64_t{3}, std::uint64_t{1} << 40U}) {
    CHECK(Ring::create(name, bad).error == ShmError::kBadCapacity);
  }
  CHECK(Ring::open(name).error == ShmError::kNotFound);
}

TEST_CASE("the longest allowed name works", "[shm]") {
  std::string name = "/rw-" + std::to_string(::getpid()) + "-";
  name.resize(ringway::kMaxShmName, 'x');
  const auto created = Ring::create(name, 1);
  CHECK(created.error == ShmError::kNone);
  CHECK(Ring::open(name).error == ShmError::kNone);
}
