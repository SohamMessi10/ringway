// `ringway recv` and `ringway send`: a pipe made of shared memory, to try the
// ring from two terminals.

#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include "ringway/shm.hpp"

namespace {

// Up to 1020 bytes of the stream. A size of 0 ends it.
struct Chunk {
  std::uint32_t size;
  std::array<char, 1020> bytes;
};
using Ring = ringway::ShmRing<Chunk, 0x6368756e6b0001>;  // "chunk", version 1

constexpr std::uint64_t kCapacity = 1024;
constexpr auto kPatience = std::chrono::seconds(5);

volatile std::sig_atomic_t stop_requested = 0;

// Tries again at once for a while, then gives up the processor in between, so
// that an idle end costs next to nothing.
class Backoff {
 public:
  void wait() {
    if (++tries_ < 1000) {
      std::this_thread::yield();
    } else {
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
  }
  void reset() { tries_ = 0; }

 private:
  int tries_ = 0;
};

int fail(std::string_view what, std::string_view why) {
  std::cerr << "ringway: " << what << ": " << why << '\n';
  return 1;
}

int fail(std::string_view name, const Ring::Result& result) {
  if (result.error == ringway::ShmError::kSystem) return fail(name, std::strerror(result.system_error));
  return fail(name, ringway::describe(result.error));
}

bool write_all(const char* data, std::size_t size) {
  while (size > 0) {
    const ssize_t wrote = ::write(STDOUT_FILENO, data, size);
    if (wrote < 0 && errno == EINTR) continue;
    if (wrote <= 0) return false;
    data += wrote;
    size -= static_cast<std::size_t>(wrote);
  }
  return true;
}

int receive(const std::string& name) {
  // Leaving through the end of this function removes the ring's name. Being
  // killed by a signal would not.
  struct sigaction action {};
  action.sa_handler = [](int) { stop_requested = 1; };
  ::sigaction(SIGINT, &action, nullptr);
  ::sigaction(SIGTERM, &action, nullptr);
  std::signal(SIGPIPE, SIG_IGN);

  const auto result = Ring::create(name, kCapacity);
  if (!result.ring) {
    const int code = fail(name, result);
    if (result.error == ringway::ShmError::kAlreadyExists) {
      std::cerr << "If no receiver is running, one was killed. Run: ringway remove " << name << '\n';
    }
    return code;
  }
  auto consumer = result.ring->consumer();
  Backoff backoff;
  Chunk chunk{};
  while (stop_requested == 0) {
    if (!consumer.try_pop(chunk)) {
      backoff.wait();
      continue;
    }
    backoff.reset();
    if (chunk.size == 0) return 0;
    if (chunk.size > chunk.bytes.size()) return fail(name, "received a damaged message");
    if (!write_all(chunk.bytes.data(), chunk.size)) return fail("output", std::strerror(errno));
  }
  return fail(name, "stopped before the end");
}

int send(const std::string& name) {
  // The receiver may only just be starting.
  const auto deadline = std::chrono::steady_clock::now() + kPatience;
  auto result = Ring::open(name);
  while ((result.error == ringway::ShmError::kNotFound || result.error == ringway::ShmError::kNotReady) &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    result = Ring::open(name);
  }
  if (!result.ring) return fail(name, result);

  auto producer = result.ring->producer();
  Backoff backoff;
  const auto push = [&](const Chunk& chunk) {
    while (!producer.try_push(chunk)) backoff.wait();
    backoff.reset();
  };
  for (;;) {
    Chunk chunk{};
    const ssize_t got = ::read(STDIN_FILENO, chunk.bytes.data(), chunk.bytes.size());
    if (got < 0 && errno == EINTR) continue;
    if (got < 0) {
      const int error = errno;
      push(Chunk{});  // let the receiver finish
      return fail("input", std::strerror(error));
    }
    chunk.size = static_cast<std::uint32_t>(got);
    push(chunk);
    if (got == 0) return 0;
  }
}

int usage(std::ostream& out, int code) {
  out << "usage: ringway recv NAME      create a ring and print what arrives, until the sender ends\n"
         "       ringway send NAME      send standard input to the receiver\n"
         "       ringway remove NAME    remove a ring left behind by a killed receiver\n"
         "NAME starts with /, such as /demo.\n";
  return code;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string_view command = argc > 1 ? argv[1] : "";
  if (argc == 2 && (command == "--help" || command == "-h")) return usage(std::cout, 0);
  if (argc != 3) return usage(std::cerr, 2);
  const std::string name = argv[2];
  if (command == "recv") return receive(name);
  if (command == "send") return send(name);
  if (command == "remove") {
    return ringway::remove_shm(name) ? 0 : fail(name, ringway::describe(ringway::ShmError::kNotFound));
  }
  return usage(std::cerr, 2);
}
