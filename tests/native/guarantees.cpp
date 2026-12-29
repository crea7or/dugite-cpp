// Documented behavior that must hold while Git or its descendants keep running.
#include "../helpers.hpp"
#include <atomic>
#include <chrono>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

namespace tests {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
// Children wait for long_pause. Anything near that means Git was not stopped.
static constexpr auto prompt_limit = 15s;
static constexpr auto poll_interval = 20ms;

static bool appears(const fs::path& file) {
  const auto deadline = Clock::now() + prompt_limit;
  while (!fs::exists(file)) {
    if (Clock::now() > deadline) return false;
    std::this_thread::sleep_for(poll_interval);
  }
  return true;
}

TEST(overflow_stops_git) {
  Options opts;
  opts.max_buffer = 2;
  const auto start = Clock::now();
  auto e = t.failure([&] {
    t.run(t.root, {"-c", "alias.hold=!printf abcd; " + pause(long_pause), "hold"}, opts);
  });
  CHECK(Clock::now() - start < prompt_limit);
  CHECK(e.code == "ERR_CHILD_PROCESS_STDIO_MAXBUFFER" && e.out == "ab" && e.killed);
}

TEST(callback_failure_stops_git) {
  for (bool in_sink : {true, false}) {
    Options opts;
    opts.env = t.env;
    if (in_sink)
      opts.on_stdout = [](auto) { throw std::logic_error("stop"); };
    else
      opts.process_callback = [](ProcessView&) { throw std::logic_error("stop"); };
    const auto start = Clock::now();
    bool caught = false;
    try {
      exec({"-c", "alias.hold=!echo ready; " + pause(long_pause), "hold"}, t.root, opts).get();
    } catch (const std::logic_error& e) {
      caught = std::string_view(e.what()) == "stop";
    }
    CHECK(caught && Clock::now() - start < prompt_limit);
  }
  auto child = spawn({"-c", "alias.hold=!echo ready; " + pause(long_pause), "hold"}, t.root, t.env);
  const auto start = Clock::now();
  bool caught = false;
  try {
    child.wait([](auto) { throw std::logic_error("stop"); });
  } catch (const std::logic_error&) {
    caught = true;
  }
  CHECK(caught && Clock::now() - start < prompt_limit);
}

TEST(destroy_stops_git) {
  {
    auto child = spawn({"-c", "alias.hold=!echo x >started; " + pause(2) + "; echo x >survived",
                        "hold"}, t.root, t.env);
    CHECK(appears(t.root / "started"));
  }
  std::this_thread::sleep_for(4s);  // Long enough for a surviving child to write.
  CHECK(!fs::exists(t.root / "survived"));
}

TEST(background_survives_exit) {
  // Git leaves maintenance and credential daemons behind after a normal exit.
  const Args args{"-c", "alias.leave=!(" + pause(3) +
                            "; echo x >finished) </dev/null >/dev/null 2>&1 & exit 0", "leave"};
  CHECK(t.ok(t.root, args).err.empty());
  CHECK(!fs::exists(t.root / "finished"));
  CHECK(appears(t.root / "finished"));
}

TEST(kill_signal_option) {
  std::stop_source stop;
  Options opts;
  opts.signal = stop.get_token();
  opts.kill_signal = Signal::interrupt;
  opts.on_spawn = [&] { stop.request_stop(); };
  auto e = t.failure([&] { t.run(t.root, {"hash-object", "--stdin"}, opts); });
  CHECK(e.code == "ABORT_ERR" && e.killed && e.signal == "SIGINT");
}

TEST(stderr_encoding) {
  Options opts;
  opts.encoding = Encoding::hex;
  auto r = t.ok(t.root, {"-c", "alias.both=!printf A; printf B >&2", "both"}, opts);
  CHECK(r.out == "41" && r.err == "42");
}

TEST(failed_sink_is_final) {
  // Fill the pipe before the sink throws, so more data is waiting for it.
  constexpr std::size_t payload = 48 * 1024;
  write_file(t.root / "data", std::string(payload, 'x'));
  std::atomic<int> calls = 0;
  Options opts;
  opts.env = t.env;
  opts.on_stdout = [&](auto chunk) {
    ++calls;
    CHECK(chunk.size() < payload && appears(t.root / "written"));
    throw std::logic_error("rejected");
  };
  bool caught = false;
  try {
    exec({"-c", "alias.fill=!cat data; echo x >written; " + pause(long_pause), "fill"},
         t.root, opts).get();
  } catch (const std::logic_error& e) {
    caught = std::string_view(e.what()) == "rejected";
  }
  CHECK(caught && calls == 1);
}

#ifdef _WIN32
TEST(win_stdin_descendant) {
  // Exceed the 1 MiB pipe so the writer is still blocked when Git exits.
  constexpr std::size_t capacity = 4 * mebibyte;
  auto p = spawn({"-c", "alias.hold=!exec 3<&0; " + pause(long_pause) +
                            " <&3 2>&1 & exit 0", "hold"},
                 t.root, t.env, capacity);
  p.write(std::string(capacity, 'x'));
  p.close_input();
  const auto start = Clock::now();
  CHECK(p.wait() == 0);
  CHECK(Clock::now() - start < prompt_limit);
}

TEST(win_handle_isolation) {
  // An inheritable handle elsewhere in the application must not reach Git.
  SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE read_end = nullptr;
  HANDLE write_end = nullptr;
  CHECK(CreatePipe(&read_end, &write_end, &inheritable, 0));
  auto child = spawn({"hash-object", "--stdin"}, t.root, t.env);
  CloseHandle(write_end);
  // The pipe is broken only if no other process holds the write end.
  const bool open = PeekNamedPipe(read_end, nullptr, 0, nullptr, nullptr, nullptr);
  const auto error = GetLastError();
  CloseHandle(read_end);
  CHECK(!open && error == ERROR_BROKEN_PIPE);
  child.close_input();
  CHECK(child.wait() == 0);
}
#endif
}  // namespace tests
