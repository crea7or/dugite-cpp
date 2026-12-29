#include "../helpers.hpp"
#include <array>
#include <chrono>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace tests {
using namespace std::chrono_literals;

TEST(utf8_passthrough) {
  // Valid text, including a genuine U+FFFD, is unchanged at every alignment.
  const std::string text = "plain ascii, \xc3\xa5\xe2\x82\xac\xf0\x9f\x98\x80\xef\xbf\xbd end";
  std::string padding;
  constexpr int alignments = 9;
  for (int i = 0; i < alignments; ++i, padding += 'x') {
    const auto valid = padding + text;
    CHECK(detail::encode(valid, Encoding::utf8, false) == valid);
    CHECK(detail::transcode(valid, Encoding::utf8, false) == valid);
    const auto fixed = valid + "\xef\xbf\xbd" + valid;
    CHECK(detail::transcode(valid + "\xff" + valid, Encoding::utf8, false) == fixed);
    // A truncated four-byte sequence consumes three bytes, like U+FFFD itself.
    CHECK(detail::transcode(valid + "\xf0\x9f\x98" + valid, Encoding::utf8, false) == fixed);
    CHECK(detail::transcode(valid + "\xf0\x9f\x98", Encoding::utf8, false) == valid + "\xef\xbf\xbd");
  }
  CHECK(detail::transcode("\xff", Encoding::buffer, false) == "\xff");
}

TEST(parse_long_output) {
  std::string text;
  while (text.size() < mebibyte) text += "remote: Resolving deltas: 45% (123/456) the quick brown fox\n";
  const auto start = std::chrono::steady_clock::now();
  CHECK(!parse_error(text));
  CHECK(parse_error(text + "fatal: Exiting because of an unresolved conflict") ==
        GitError::UnresolvedConflicts);
  CHECK(parse_error(text + "Merge conflict in a.txt") == GitError::MergeConflicts);
  CHECK(std::chrono::steady_clock::now() - start < 10s);
}

TEST(input_small_writes) {
  auto p = spawn({"-c", "alias.echoall=!cat", "echoall"}, t.root, t.env);
  std::string expected;
  constexpr int writes = 20000;
  for (int i = 0; i < writes; ++i) {
    const auto item = std::to_string(i) + ",";
    p.write(item);
    expected += item;
  }
  p.close_input();
  std::string result;
  CHECK(p.wait([&](auto chunk) { result += chunk; }) == 0);
  CHECK(result == expected);
}

#ifdef _WIN32
TEST(win_late_terminate) {
  auto p = spawn({"-c", "alias.leave=!exit 7", "leave"}, t.root, t.env);
  const auto child = OpenProcess(SYNCHRONIZE, FALSE, p.id());
  CHECK(child);
  constexpr DWORD deadline_ms = 30000;
  const auto state = WaitForSingleObject(child, deadline_ms);
  CloseHandle(child);
  CHECK(state == WAIT_OBJECT_0);
  CHECK(p.terminate() && p.termination_error() == 0);
  CHECK(p.wait() == 7);
}
#else
TEST(posix_signal_state) {
  sigset_t blocked{};
  sigemptyset(&blocked);
  sigaddset(&blocked, SIGTERM);
  CHECK(pthread_sigmask(SIG_BLOCK, &blocked, nullptr) == 0);
  CHECK(std::signal(SIGUSR1, SIG_IGN) != SIG_ERR);
  auto ignored = spawn({"-c", "alias.usr=!echo before; kill -USR1 $$; echo survived", "usr"},
                       t.root, t.env);
  std::string out;
  CHECK(ignored.wait([&](auto chunk) { out += chunk; }) != 0);
  CHECK(out == "before\n");
  auto p = spawn({"-c", "alias.pause=!echo ready; exec sleep 30", "pause"}, t.root, t.env);
  auto e = t.failure([&] { p.wait([&](auto) { p.terminate(); }); });
  CHECK(e.signal == "SIGTERM");  // Not the SIGKILL fallback.
}

TEST(posix_native_signal) {
  auto p = spawn({"-c", "alias.pause=!echo ready; exec sleep 30", "pause"}, t.root, t.env);
  auto e = t.failure([&] { p.wait([&](auto) { p.terminate(Signal{SIGHUP}); }); });
  CHECK(e.signal == "SIGHUP" && e.killed);
}

// Run in a child that owns a pseudoterminal.
enum class PromptResult { prompted, no_session, no_terminal, detached_read, inherit_failed };
static PromptResult prompt_on_terminal(const fs::path& root, const Environment& env,
                                       const char* slave) {
  if (setsid() < 0) return PromptResult::no_session;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) POSIX open.
  const int fd = open(slave, O_RDWR | O_CLOEXEC);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) POSIX ioctl.
  if (fd < 0 || ioctl(fd, TIOCSCTTY, 0) < 0) return PromptResult::no_terminal;
  const Args args{"-c", "alias.ask=!echo ready >/dev/tty && read answer </dev/tty && echo \"got $answer\"", "ask"};
  Options o;
  o.env = env;
  auto detached = exec(args, root, o).get();
  if (detached.exit_code == 0 || !detached.out.empty() || detached.err.find("/dev/tty") == std::string::npos)
    return PromptResult::detached_read;
  o.terminal = TerminalAccess::inherit;
  auto inherited = exec(args, root, o).get();
  if (inherited.exit_code != 0 || inherited.out != "got hello\n" || !inherited.err.empty())
    return PromptResult::inherit_failed;
  return PromptResult::prompted;
}

TEST(posix_terminal_prompt) {
  const int master = posix_openpt(O_RDWR | O_NOCTTY);
  CHECK(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) POSIX descriptor flags.
  CHECK(fcntl(master, F_SETFL, O_NONBLOCK) == 0);
  const std::string slave = ptsname(master);
  const auto child = fork();
  if (!child) {
    close(master);
    _exit(static_cast<int>(prompt_on_terminal(t.root, t.env, slave.c_str())));
  }
  CHECK(child > 0);
  // Act as a terminal emulator. Drain the echo too, so Darwin can close the slave.
  constexpr std::size_t terminal_read_size = 128;
  std::array<char, terminal_read_size> buffer{};
  std::string transcript;
  bool answered = false;
  constexpr std::string_view answer = "hello\n";
  int status = -1;
  pid_t done = 0;
  constexpr int attempts = 600;
  for (int i = 0; i < attempts && !done; ++i) {
    std::this_thread::sleep_for(50ms);
    const auto n = read(master, buffer.data(), buffer.size());
    if (n > 0) transcript.append(buffer.data(), static_cast<std::size_t>(n));
    if (!answered && transcript.find("ready") != std::string::npos)
      answered = write(master, answer.data(), answer.size()) == static_cast<ssize_t>(answer.size());
    done = waitpid(child, &status, WNOHANG);
  }
  if (!done) {
    std::cerr << "Timed out waiting for terminal child, transcript: " << transcript << '\n';
    kill(child, SIGKILL);
  }
  close(master);
  if (!done) waitpid(child, &status, 0);
  CHECK(done == child);
  CHECK(WIFEXITED(status));
  CHECK(WEXITSTATUS(status) == static_cast<int>(PromptResult::prompted));
  CHECK(answered);
}

TEST(posix_terminal_input) {
  // Without a private group, a descendant holding stdin must not block wait.
  auto p = spawn({"-c", "alias.hold=!exec 3<&0; sleep 15 <&3 >/dev/null 2>&1 & exit 0", "hold"},
                 t.root, t.env, default_input_capacity, TerminalAccess::inherit);
  p.write(std::string(default_input_capacity, 'x'));
  p.close_input();
  const auto start = std::chrono::steady_clock::now();
  CHECK(p.wait() == 0);
  CHECK(std::chrono::steady_clock::now() - start < 10s);
  Options o;
  o.env = t.env;
  o.terminal = TerminalAccess::inherit;
  o.input = std::string(4 * mebibyte, 'a');
  auto result = exec({"-c", "alias.echoall=!cat", "echoall"}, t.root, o).get();
  CHECK(result.exit_code == 0 && result.err.empty() && result.out == o.input);
  auto stopped = spawn({"-c", "alias.pause=!echo ready; exec sleep 30", "pause"}, t.root, t.env,
                       default_input_capacity, TerminalAccess::inherit);
  CHECK(stopped.terminate());
}
#endif
}  // namespace tests
