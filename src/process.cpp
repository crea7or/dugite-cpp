#include "process_internal.hpp"
#include <dugite/dugite.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace dugite {
ExecError::ExecError(std::string label, const std::string& message, ErrorCause why,
                     std::int64_t number)
    : std::runtime_error(message), code(std::move(label)), cause(why), native_code(number) {}

Process::Process(std::unique_ptr<State> state) : state_(std::move(state)) {}
Process::Process(Process&&) noexcept = default;
Process& Process::operator=(Process&&) noexcept = default;
Process::~Process() = default;

bool Process::valid() const noexcept { return bool(state_); }
Process::State& Process::state() {
  if (!state_) throw std::logic_error("Empty process");
  return *state_;
}
unsigned long Process::id() const noexcept {
  return state_ ? static_cast<unsigned long>(state_->pid) : 0;
}
std::int64_t Process::termination_error() const noexcept {
  return state_ ? state_->stop_error.load() : 0;
}
bool Process::terminate(Signal signal) noexcept { return state_ && state_->stop(signal); }
void Process::close_input() {
  if (state_) state_->close_input();
}
Process::State::State(std::size_t limit, TerminalAccess access)
    : capacity(limit), terminal(access) {
  static_assert(detail::fixed_owner<State>);
}
void Launcher::validate(const Path& cwd, std::size_t capacity) {
  if (!capacity) throw std::invalid_argument("Zero input capacity");
  if (cwd.native().find(Path::value_type{}) != Path::string_type::npos)
    throw std::invalid_argument("NUL in working directory");
}
Process Launcher::launch(Arguments args, const Path& cwd, const GitEnvironment& config,
                         std::size_t capacity, TerminalAccess terminal) {
  for (const auto& arg : args)
    if (arg.find('\0') != arg.npos) throw std::invalid_argument("NUL in argument");
#if !defined(__linux__) && !defined(_WIN32)
  // On platforms without pipe2, serialize pipe creation through spawn so a
  // concurrent launch cannot inherit a descriptor before FD_CLOEXEC is set.
  static std::mutex launch_mutex;
  std::lock_guard lock(launch_mutex);
#endif
  auto state = std::make_unique<Process::State>(capacity, terminal);
  state->start(std::move(args), cwd, config);
  return Process(std::move(state));
}
Process spawn(Arguments args, const Path& cwd, const Environment& env, std::size_t capacity,
              TerminalAccess terminal) {
  Launcher::validate(cwd, capacity);
  return Launcher::launch(std::move(args), cwd, setup_environment(env), capacity, terminal);
}

void detail::signal_failure(Signal signal, bool killed) {
  const auto name = signal_name(signal);
  ExecError error("SIGNAL", "Git terminated by signal", ErrorCause::signal);
  error.signal = name.empty() ? std::to_string(static_cast<int>(signal)) : std::string(name);
  error.killed = killed;
  throw error;
}

void Process::State::close_input() noexcept {
  std::lock_guard lock(writer);
  if (closed) return;
  closed = true;
  if (!input_thread.joinable()) in.write_end.reset();
  data_ready.notify_all();
}
void Process::State::cancel_input_locked() noexcept {
  cancelled = true;
  queue.clear();
  data_ready.notify_all();
}
WriteStatus Process::State::status() const noexcept {
  if (cancelled) return WriteStatus::cancelled;
  if (closed) return WriteStatus::closed;
  return pending < capacity ? WriteStatus::writable : WriteStatus::would_block;
}
WriteResult Process::State::enqueue(std::string_view bytes, bool partial) {
  std::lock_guard lock(writer);
  if (closed || cancelled || bytes.empty()) return {status(), 0};
  const auto room = capacity - pending;
  if (!partial && bytes.size() > room) throw std::length_error("Git input queue full");
  if (!room) return {WriteStatus::would_block, 0};
  const auto n = std::min(room, bytes.size());
  if (!input_thread.joinable()) input_thread = std::jthread([this] { pump(); });
  // Combine small writes so each one does not cost a separate system call.
  if (!queue.empty() && queue.back().size() + n <= detail::write_size)
    queue.back().append(bytes.substr(0, n));
  else
    queue.emplace_back(bytes.substr(0, n));
  pending += n;
  data_ready.notify_all();
  return {WriteStatus::writable, n};
}
void Process::write(std::string_view data) { state().enqueue(data, false); }
WriteResult Process::try_write(std::string_view data) { return state().enqueue(data, true); }
WriteStatus Process::wait_writable() {
  auto& s = state();
  std::unique_lock lock(s.writer);
  s.data_ready.wait(lock, [&] { return s.status() != WriteStatus::would_block; });
  return s.status();
}

// The options payload is already owned. Send views directly without a second queue copy.
void Launcher::feed(Process& process, std::string payload) {
  auto& s = process.state();
  std::lock_guard lock(s.writer);
  if (s.cancelled || s.closed) return;
  s.input_thread =
      std::jthread([&s, data = std::move(payload)] { s.pump(data); });
  s.closed = true;
}
void Process::State::pump(std::string_view rest) {
  try {
    for (;;) {
      std::unique_lock lock(writer);
      data_ready.wait(lock, [&] { return cancelled || closed || !queue.empty(); });
      if (cancelled || exited || (queue.empty() && rest.empty())) break;
      std::string owned;
      std::string_view bytes;
      if (!rest.empty()) {
        bytes = rest.substr(0, std::min(capacity, detail::write_size));
        rest.remove_prefix(bytes.size());
        pending = bytes.size();
      } else {
        owned = std::move(queue.front());
        queue.pop_front();
        bytes = owned;
      }
      lock.unlock();
      if (!send(bytes)) break;
      lock.lock();
      pending -= bytes.size();
      data_ready.notify_all();
    }
  } catch (...) {
    write_error = std::current_exception();
    stop(Signal::kill);
  }
  std::lock_guard lock(writer);
  closed = true;
  pending = 0;
  queue.clear();
  in.write_end.reset();
  data_ready.notify_all();
}

// The direct child has exited but its identity is still reserved. A descendant
// retaining stdin alone must not strand a blocked pipe write after reaping.
void Process::State::finish_input() noexcept {
  close_input();
  bool blocked = false;
  {
    std::lock_guard lock(writer);
    exited = true;
    blocked = pending != 0;
  }
  if (blocked) release_writer();
  if (input_thread.joinable()) input_thread.join();
}

void Process::State::cleanup() noexcept {
  close_input();
  if (running) {
    stop(Signal::kill);
    try {
      reap();
    } catch (const ExecError& error) {
      if (error.cause == ErrorCause::system) stop_error = error.native_code;
    } catch (...) {
      // Destruction cannot propagate allocation failures constructing a signal error.
      if (running) std::terminate();
    }
  }
  if (input_thread.joinable()) input_thread.join();
  if (escalation.joinable()) escalation.join();
}
Process::State::~State() noexcept { cleanup(); }

int Process::wait(const Sink& output, const Sink& errors) {
  auto& s = state();
  if (s.waited.exchange(true)) throw std::logic_error("Already waited");
  std::exception_ptr first;
  std::mutex failure;
  auto reader = [&](detail::Handle h, const Sink& sink) {
    try {
      detail::drain(h, sink);
    } catch (...) {
      {
        std::lock_guard lock(failure);
        if (!first) first = std::current_exception();
      }
      terminate(Signal::kill);
    }
  };
  int code = 0;
  std::exception_ptr status;
  try {
    std::jthread err([&] { reader(s.err.read_end.h, errors); });
    reader(s.out.read_end.h, output);
    err.join();
    code = s.reap();
  } catch (...) {
    status = std::current_exception();
  }
  s.cleanup();  // Also join the escalation thread after a normal exit.
  // Both readers have stopped. A completed Process can outlive its native resources.
  s.out.read_end.reset();
  s.err.read_end.reset();
  auto write_error = std::exchange(s.write_error, {});
  if (first) std::rethrow_exception(first);
  if (write_error) std::rethrow_exception(write_error);
  if (status) std::rethrow_exception(status);
  return code;
}
}  // namespace dugite
