#include "ringway/shm.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <limits>
#include <new>

namespace ringway {

namespace {

bool is_valid_name(std::string_view name) noexcept {
  return name.size() >= 2 && name.size() <= kMaxShmName && name.front() == '/' &&
         name.find('/', 1) == std::string_view::npos && name.find('\0') == std::string_view::npos;
}

// Closes a descriptor without disturbing errno. The mapping outlives it.
class Descriptor {
 public:
  explicit Descriptor(int fd) noexcept : fd_(fd) {}
  ~Descriptor() {
    const int saved = errno;
    if (fd_ >= 0) ::close(fd_);
    errno = saved;
  }
  Descriptor(const Descriptor&) = delete;
  Descriptor& operator=(const Descriptor&) = delete;
  [[nodiscard]] int get() const noexcept { return fd_; }

 private:
  int fd_;
};

// The whole object's size, or nothing if it could not be a size in memory.
std::optional<std::size_t> total_size(std::uint64_t capacity, std::uint32_t slot_size) noexcept {
  constexpr auto kMost = static_cast<std::uint64_t>(std::numeric_limits<off_t>::max());
  if (!is_valid_capacity(capacity) || slot_size == 0) return std::nullopt;
  if (capacity > (kMost - sizeof(detail::ShmHeader)) / slot_size) return std::nullopt;
  return sizeof(detail::ShmHeader) + static_cast<std::size_t>(capacity) * slot_size;
}

}  // namespace

std::string_view describe(ShmError error) noexcept {
  switch (error) {
    case ShmError::kNone: return "no error";
    case ShmError::kBadName: return "a name must be / and then 1 to 30 characters without another /";
    case ShmError::kBadCapacity: return "the capacity must be a power of two that fits in memory";
    case ShmError::kAlreadyExists: return "a ring with that name already exists";
    case ShmError::kNotFound: return "there is no ring with that name";
    case ShmError::kNotReady: return "the ring is still being created";
    case ShmError::kNotARing: return "that shared memory is not a ring";
    case ShmError::kVersion: return "the ring was made by another version of Ringway";
    case ShmError::kMessageType: return "the ring carries another type of message";
    case ShmError::kSystem: return "the operating system refused";
  }
  return "unknown error";
}

bool remove_shm(std::string_view name) noexcept {
  return is_valid_name(name) && ::shm_unlink(std::string(name).c_str()) == 0;
}

namespace detail {

Segment::Segment(Segment&& other) noexcept
    : memory_(std::exchange(other.memory_, nullptr)),
      size_(std::exchange(other.size_, 0)),
      owned_name_(std::exchange(other.owned_name_, {})),
      system_error_(other.system_error_) {}

Segment& Segment::operator=(Segment&& other) noexcept {
  if (this != &other) {
    close();
    memory_ = std::exchange(other.memory_, nullptr);
    size_ = std::exchange(other.size_, 0);
    owned_name_ = std::exchange(other.owned_name_, {});
    system_error_ = other.system_error_;
  }
  return *this;
}

Segment::~Segment() { close(); }

void Segment::close() noexcept {
  if (memory_ != nullptr) ::munmap(memory_, size_);
  if (!owned_name_.empty()) ::shm_unlink(owned_name_.c_str());
  memory_ = nullptr;
  size_ = 0;
  owned_name_.clear();
}

ShmError Segment::fail_system() noexcept {
  system_error_ = errno;
  close();
  return ShmError::kSystem;
}

ShmError Segment::create(std::string_view name, Expected expected, std::uint64_t capacity) {
  close();
  if (!is_valid_name(name)) return ShmError::kBadName;
  const auto size = total_size(capacity, expected.slot_size);
  if (!size) return ShmError::kBadCapacity;

  std::string owned(name);
  // O_EXCL: never take over a ring that another process may be using. 0600:
  // only this user.
  const Descriptor fd(::shm_open(owned.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600));
  if (fd.get() < 0) return errno == EEXIST ? ShmError::kAlreadyExists : fail_system();
  owned_name_ = std::move(owned);  // from here on, a failure removes the name

  if (::ftruncate(fd.get(), static_cast<off_t>(*size)) != 0) return fail_system();
  void* memory = ::mmap(nullptr, *size, PROT_READ | PROT_WRITE, MAP_SHARED, fd.get(), 0);
  if (memory == MAP_FAILED) return fail_system();
  memory_ = memory;
  size_ = *size;

  // New shared memory is all zeros, so the state already reads "not ready".
  auto* header = new (memory_) ShmHeader{};
  header->version = kLayoutVersion;
  header->slot_size = expected.slot_size;
  header->capacity = capacity;
  header->message_type = expected.message_type;
  header->state.store(kMagic, std::memory_order_release);
  return ShmError::kNone;
}

ShmError Segment::open(std::string_view name, Expected expected) {
  close();
  if (!is_valid_name(name)) return ShmError::kBadName;
  const Descriptor fd(::shm_open(std::string(name).c_str(), O_RDWR, 0));
  if (fd.get() < 0) return errno == ENOENT ? ShmError::kNotFound : fail_system();

  struct stat info {};
  if (::fstat(fd.get(), &info) != 0) return fail_system();
  if (info.st_size == 0) return ShmError::kNotReady;  // created, but its size isn't set yet
  const auto actual = static_cast<std::uint64_t>(info.st_size);
  if (actual < sizeof(ShmHeader)) return ShmError::kNotARing;

  void* memory = ::mmap(nullptr, static_cast<std::size_t>(actual), PROT_READ | PROT_WRITE, MAP_SHARED, fd.get(), 0);
  if (memory == MAP_FAILED) return fail_system();
  memory_ = memory;
  size_ = static_cast<std::size_t>(actual);

  const auto refuse = [this](ShmError error) {
    close();
    return error;
  };
  const auto& found = header();
  const auto state = found.state.load(std::memory_order_acquire);
  if (state == 0) return refuse(ShmError::kNotReady);
  if (state != kMagic) return refuse(ShmError::kNotARing);
  if (found.version != kLayoutVersion) return refuse(ShmError::kVersion);
  if (found.slot_size != expected.slot_size || found.message_type != expected.message_type) {
    return refuse(ShmError::kMessageType);
  }
  // At least, not exactly: macOS rounds the size up to whole pages.
  const auto needed = total_size(found.capacity, found.slot_size);
  if (!needed || actual < *needed) return refuse(ShmError::kNotARing);
  return ShmError::kNone;
}

}  // namespace detail

}  // namespace ringway
