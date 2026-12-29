#include "process_internal.hpp"
#include "detail.hpp"
#include <dugite/dugite.hpp>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace dugite::detail {
namespace {
void release(Handle h) { close(h); }
int last_error() { return errno; }

[[noreturn]] void fail(const char* action, int number = last_error()) {
  const char* label = "EIO";
  switch (number) {
    case ENOENT:
      label = "ENOENT";
      break;
    case EACCES:
      label = "EACCES";
      break;
    case ENOEXEC:
      label = "ENOEXEC";
      break;
    case EMFILE:
      label = "EMFILE";
      break;
    case ENFILE:
      label = "ENFILE";
      break;
    case ENOMEM:
      label = "ENOMEM";
      break;
    case EAGAIN:
      label = "EAGAIN";
      break;
    case E2BIG:
      label = "E2BIG";
      break;
    case EINVAL:
      label = "EINVAL";
      break;
    case EPERM:
      label = "EPERM";
      break;
    case EBADF:
      label = "EBADF";
      break;
    case ECHILD:
      label = "ECHILD";
      break;
    case ENOTDIR:
      label = "ENOTDIR";
      break;
    case ENAMETOOLONG:
      label = "ENAMETOOLONG";
      break;
    case ELOOP:
      label = "ELOOP";
      break;
    case ETXTBSY:
      label = "ETXTBSY";
      break;
    case ENOSPC:
      label = "ENOSPC";
      break;
    case ESRCH:
      label = "ESRCH";
      break;
    case EINTR:
      label = "EINTR";
      break;
  }

  std::string message = std::string(label) + ": Git failed to execute. ";
  throw ExecError(label, message + action + ": " + std::system_category().message(number),
                  ErrorCause::system, number);
}
}  // namespace

std::string_view signal_name(Signal signal) {
  switch (static_cast<int>(signal)) {
    case SIGHUP:
      return "SIGHUP";
    case SIGINT:
      return "SIGINT";
    case SIGQUIT:
      return "SIGQUIT";
    case SIGILL:
      return "SIGILL";
    case SIGABRT:
      return "SIGABRT";
    case SIGFPE:
      return "SIGFPE";
    case SIGKILL:
      return "SIGKILL";
    case SIGSEGV:
      return "SIGSEGV";
    case SIGPIPE:
      return "SIGPIPE";
    case SIGALRM:
      return "SIGALRM";
    case SIGTERM:
      return "SIGTERM";
    case SIGUSR1:
      return "SIGUSR1";
    case SIGUSR2:
      return "SIGUSR2";
    case SIGBUS:
      return "SIGBUS";
    case SIGTRAP:
      return "SIGTRAP";
    case SIGXCPU:
      return "SIGXCPU";
    case SIGXFSZ:
      return "SIGXFSZ";
    case SIGSYS:
      return "SIGSYS";
    case SIGPROF:
      return "SIGPROF";
    case SIGVTALRM:
      return "SIGVTALRM";
  }

  return {};
}

void Owned::reset() noexcept {
  if (h != invalid) release(std::exchange(h, invalid));
}
Pipe::Pipe() {
  std::array<int, 2> pair{};
#ifdef __linux__
  if (pipe2(pair.data(), O_CLOEXEC) < 0) fail("pipe2");
#else
  if (pipe(pair.data()) < 0) fail("pipe");
#endif
  read_end.h = pair.front();
  write_end.h = pair.back();
  for (auto fd : {&read_end.h, &write_end.h}) {
    if (*fd <= STDERR_FILENO) {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) fcntl requires an integer lower bound.
      int other = fcntl(*fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
      if (other < 0) fail("dup");
      close(*fd);
      *fd = other;
    }
#ifndef __linux__
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) POSIX descriptor flags.
    if (fcntl(*fd, F_SETFD, FD_CLOEXEC) < 0) fail("fcntl");
#endif
  }
}
namespace {
#ifndef F_SETNOSIGPIPE
// Block SIGPIPE on the writing thread only, preserving any previously pending signal.
struct PipeGuard {
  PipeGuard(const PipeGuard&) = delete;
  PipeGuard& operator=(const PipeGuard&) = delete;
  PipeGuard(PipeGuard&&) = delete;
  PipeGuard& operator=(PipeGuard&&) = delete;
  sigset_t mask{}, original{};
  bool pending{};
  PipeGuard() {
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    if (auto rc = pthread_sigmask(SIG_BLOCK, &mask, &original)) fail("pthread_sigmask", rc);
    sigset_t before{};
    sigpending(&before);
    pending = sigismember(&before, SIGPIPE);
  }
  ~PipeGuard() {
    sigset_t after{};
    sigpending(&after);
    if (!pending && sigismember(&after, SIGPIPE)) {
      int signal{};
      sigwait(&mask, &signal);
    }
    pthread_sigmask(SIG_SETMASK, &original, nullptr);
  }
};

static_assert(fixed_owner<PipeGuard>);
#endif
}  // namespace

void drain(Handle fd, const Sink& sink) {
  std::array<char, read_size> data{};
  for (;;) {
    auto count = read(fd, data.data(), data.size());
    if (count < 0 && errno == EINTR) continue;
    if (count < 0) fail("read");
    if (!count) break;
    if (sink) sink({data.data(), static_cast<std::size_t>(count)});
  }
}

[[noreturn]] void termination_failure(std::int64_t number) {
  fail("terminate", static_cast<int>(number));
}
}  // namespace dugite::detail

namespace dugite {
using namespace detail;
namespace {
constexpr std::chrono::milliseconds grace_period{500};
// Every signal whose disposition can be changed.
sigset_t resettable_signals() {
  sigset_t set{};
  sigfillset(&set);
  sigdelset(&set, SIGKILL);
  sigdelset(&set, SIGSTOP);
  return set;
}
}  // namespace

// A detached child leads its own process group. Otherwise the group is ours.
pid_t Process::State::signal_target() const noexcept {
  return terminal == TerminalAccess::none ? -pid : pid;
}
void Process::State::start(Arguments args, const Path& cwd, const GitEnvironment& config) {
#ifdef F_SETNOSIGPIPE
  // Darwin can deliver SIGPIPE to another thread. Request EPIPE only on our writer.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) POSIX descriptor flags.
  if (fcntl(in.write_end.h, F_SETNOSIGPIPE, 1) < 0) fail("fcntl");
#endif
  auto& exe = config.git_location;
  std::vector<std::string> env;
  for (auto& [key, value] : config.env)
    if (value) env.push_back(key + "=" + *value);
  auto executable = exe.string();
  std::vector<char*> argv{executable.data()};
  std::vector<char*> envp;
  for (auto& arg : args) argv.push_back(arg.data());
  for (auto& entry : env) envp.push_back(entry.data());
  argv.push_back(nullptr);
  envp.push_back(nullptr);
#ifdef DUGITE_SPAWN_CHDIR
  auto check = [](int rc) {
    if (rc) fail("posix_spawn", rc);
  };
  posix_spawn_file_actions_t actions{};
  check(posix_spawn_file_actions_init(&actions));
  auto destroy_actions = [](auto* p) { posix_spawn_file_actions_destroy(p); };
  std::unique_ptr<posix_spawn_file_actions_t, decltype(destroy_actions)> free_actions(
      &actions, destroy_actions);
  posix_spawnattr_t attributes{};
  check(posix_spawnattr_init(&attributes));
  auto destroy_attributes = [](auto* p) { posix_spawnattr_destroy(p); };
  std::unique_ptr<posix_spawnattr_t, decltype(destroy_attributes)> free_attributes(
      &attributes, destroy_attributes);
  // Git must not inherit signals the application blocks or ignores.
  sigset_t unblocked{};
  sigemptyset(&unblocked);
  const auto defaults = resettable_signals();
  check(posix_spawnattr_setsigmask(&attributes, &unblocked));
  check(posix_spawnattr_setsigdefault(&attributes, &defaults));
  // A new session has no controlling terminal, so a prompt fails rather than
  // stopping Git as a background job. It also starts a new process group.
  int flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
  if (terminal == TerminalAccess::none) flags |= POSIX_SPAWN_SETSID;
  check(posix_spawnattr_setflags(&attributes, static_cast<short>(flags)));
  check(posix_spawn_file_actions_addchdir_np(&actions, cwd.c_str()));
  check(posix_spawn_file_actions_adddup2(&actions, in.read_end.h, 0));
  check(posix_spawn_file_actions_adddup2(&actions, out.write_end.h, 1));
  check(posix_spawn_file_actions_adddup2(&actions, err.write_end.h, 2));
  check(posix_spawn(&pid, exe.c_str(), &actions, &attributes, argv.data(), envp.data()));
#else
  Pipe status;
  const auto defaults = resettable_signals();
  sigset_t unblocked{};
  sigemptyset(&unblocked);
  // Keep the application's handlers from running in the child before exec.
  sigset_t original{};
  if (auto rc = pthread_sigmask(SIG_SETMASK, &defaults, &original)) fail("pthread_sigmask", rc);
  pid = fork();
  const int fork_error = errno;
  if (!pid) {
    for (int number = 1; number < NSIG; ++number)
      if (sigismember(&defaults, number) == 1) std::signal(number, SIG_DFL);
    pthread_sigmask(SIG_SETMASK, &unblocked, nullptr);
    if ((terminal == TerminalAccess::inherit || setsid() >= 0) && chdir(cwd.c_str()) == 0 && dup2(in.read_end.h, 0) >= 0 &&
        dup2(out.write_end.h, 1) >= 0 && dup2(err.write_end.h, 2) >= 0)
      execve(exe.c_str(), argv.data(), envp.data());
    int error = errno;
    while (::write(status.write_end.h, &error, sizeof error) < 0 && errno == EINTR) {
    }
    constexpr int exec_failed = 127;
    _exit(exec_failed);
  }
  pthread_sigmask(SIG_SETMASK, &original, nullptr);
  if (pid < 0) fail("fork", fork_error);
  status.write_end.reset();
  int error = 0;
  ssize_t n{};
  for (;;) {
    n = read(status.read_end.h, &error, sizeof error);
    if (n >= 0 || errno != EINTR) break;
  }
  if (n != 0) {
    if (n < 0) {
      error = errno;
      kill(pid, SIGKILL);
    }
    while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
    }
    fail("execve", error);
  }
#endif
  in.read_end.reset();
  out.write_end.reset();
  err.write_end.reset();
  running = true;
  // Descendants cannot be killed as a group here, so writes must not block.
  if (terminal == TerminalAccess::inherit) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) POSIX descriptor flags.
    if (fcntl(in.write_end.h, F_SETFL, O_WRONLY | O_NONBLOCK) < 0) fail("fcntl");
  }
}

bool Process::State::stop(Signal signal) noexcept {
  std::lock_guard lock(lifetime);
  stop_error = 0;
  if (!running || signal_name(signal).empty()) return false;
  {
    // Publish cancellation before a writer can observe the resulting EPIPE.
    std::lock_guard input(writer);
    if (kill(signal_target(), static_cast<int>(signal)) != 0) {
      if (errno != ESRCH) stop_error = errno;
      return false;
    }
    cancel_input_locked();
  }
  if (signal != Signal::kill && !escalation.joinable()) {
    try {
      escalation = std::jthread([this] {
        std::unique_lock guard(lifetime);
        if (!finished.wait_for(guard, grace_period, [&] { return !running; }))
          kill(signal_target(), SIGKILL);
      });
    } catch (...) {
      kill(signal_target(), SIGKILL);
    }
  }
  requested = signal;
  return true;
}

void Process::State::release_writer() noexcept {
  if (terminal == TerminalAccess::inherit) return;  // await_pipe observes the exit.
  std::lock_guard lock(lifetime);
  if (kill(-pid, SIGKILL) != 0 && errno != ESRCH) stop_error = errno;
}

int Process::State::reap() {
  siginfo_t info{};
  while (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT) < 0) {
    if (errno == EINTR) continue;
    const auto error = errno;
    if (error == ECHILD) {
      std::lock_guard lock(lifetime);
      running = false;
      finished.notify_all();
    }
    fail("waitid", error);
  }
  finish_input();
  std::lock_guard lock(lifetime);
  running = false;
  finished.notify_all();
  int status{};
  while (waitpid(pid, &status, 0) < 0)
    if (errno != EINTR) fail("waitpid");
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  signal_failure(Signal{WTERMSIG(status)}, requested.has_value());
}

// Wait for space in a nonblocking pipe. False once the child exited or was stopped.
bool Process::State::await_pipe(int fd) {
  constexpr int interval_ms = 50;
  pollfd request{fd, POLLOUT, 0};
  if (poll(&request, 1, interval_ms) < 0 && errno != EINTR) fail("poll");
  std::lock_guard lock(writer);
  return !cancelled && !exited;
}

bool Process::State::send(std::string_view data) {
  auto fd = in.write_end.h;
#ifndef F_SETNOSIGPIPE
  PipeGuard guard;
#endif
  while (!data.empty()) {
    auto size = std::min<std::size_t>(data.size(), write_size);
    auto n = ::write(fd, data.data(), size);
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && errno == EAGAIN) {
      if (!await_pipe(fd)) return false;
      continue;
    }
    if (n < 0 && (errno == EPIPE || errno == ECONNRESET)) return false;
    if (n < 0) fail("write");
    if (!n) return false;
    data.remove_prefix(static_cast<std::size_t>(n));
  }
  return true;
}

}  // namespace dugite
