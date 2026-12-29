#ifndef DUGITE_PROCESS_INTERNAL_HPP
#define DUGITE_PROCESS_INTERNAL_HPP
#include <dugite/dugite.hpp>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#ifndef _WIN32
#include <sys/types.h>
#endif

namespace dugite {
namespace detail {
inline constexpr std::size_t read_size = 32 * 1024;
inline constexpr std::size_t write_size = 64 * 1024;
template <class T>
inline constexpr bool fixed_owner =
    !std::is_copy_constructible_v<T> && !std::is_copy_assignable_v<T> &&
    !std::is_move_constructible_v<T> && !std::is_move_assignable_v<T>;
#ifdef _WIN32
using Handle = void*;
inline constexpr Handle invalid = nullptr;
#else
using Handle = int;
inline constexpr Handle invalid = -1;
#endif
[[noreturn]] void termination_failure(std::int64_t number);
// Empty when the platform does not support the signal.
std::string_view signal_name(Signal signal);
[[noreturn]] void signal_failure(Signal signal, bool killed);
void drain(Handle fd, const Sink& sink);
struct Owned {
  Handle h = invalid;
  Owned() = default;
  Owned(const Owned&) = delete;
  Owned& operator=(const Owned&) = delete;
  Owned(Owned&&) = delete;
  Owned& operator=(Owned&&) = delete;
  ~Owned() { reset(); }
  void reset() noexcept;
};
static_assert(fixed_owner<Owned>);
struct Pipe {
  Owned read_end;
  Owned write_end;
  Pipe();
};
}  // namespace detail

struct Process::State {
  State(std::size_t capacity, TerminalAccess terminal);
  State(const State&) = delete;
  State& operator=(const State&) = delete;
  State(State&&) = delete;
  State& operator=(State&&) = delete;
  ~State() noexcept;
  detail::Pipe in;
  detail::Pipe out;
  detail::Pipe err;
  std::mutex lifetime;
  std::mutex writer;
  std::condition_variable data_ready;
  std::condition_variable finished;
  std::deque<std::string> queue;
  std::exception_ptr write_error;
  const std::size_t capacity;
  const TerminalAccess terminal;
  std::size_t pending = 0;
  bool closed = false;
  bool cancelled = false;
  bool exited = false;
  bool running = false;
  std::atomic<bool> waited = false;
  std::jthread input_thread;
  std::jthread escalation;
  std::optional<Signal> requested;
  std::atomic<std::int64_t> stop_error = 0;
#ifdef _WIN32
  detail::Owned process;
  detail::Owned job;
  unsigned long pid = 0;
#else
  pid_t pid = -1;
  pid_t signal_target() const noexcept;
  bool await_pipe(int fd);
#endif
  void start(Arguments args, const Path& cwd, const GitEnvironment& config);
  bool stop(Signal signal) noexcept;
  int reap();
  void cleanup() noexcept;
  void finish_input() noexcept;
  void release_writer() noexcept;
  void close_input() noexcept;
  void cancel_input_locked() noexcept;
  WriteStatus status() const noexcept;
  WriteResult enqueue(std::string_view bytes, bool partial);
  bool send(std::string_view bytes);
  void pump(std::string_view rest = {});
};
struct Launcher {
  static void validate(const Path& cwd, std::size_t capacity);
  static Process launch(Arguments args, const Path& cwd, const GitEnvironment& config,
                        std::size_t capacity, TerminalAccess terminal);
  static void feed(Process& process, std::string payload);
};
}  // namespace dugite
#endif  // DUGITE_PROCESS_INTERNAL_HPP
