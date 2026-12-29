#include "../helpers.hpp"
#include <barrier>
#include <chrono>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>

namespace tests {
using namespace std::chrono_literals;
static_assert(!std::is_copy_constructible_v<Process> && !std::is_copy_assignable_v<Process>);
static_assert(std::is_nothrow_move_constructible_v<Process> &&
              std::is_nothrow_move_assignable_v<Process>);
static_assert(!std::is_copy_constructible_v<ProcessView> &&
              !std::is_copy_assignable_v<ProcessView>);
static_assert(!std::is_move_constructible_v<ProcessView> &&
              !std::is_move_assignable_v<ProcessView>);

TEST(process_move) {
  for (int i = 0; i < 3; ++i) {
    auto a = spawn({"--version"}, t.root, t.env);
    auto b = std::move(a);
    CHECK(!a.valid() && !a.id() && !a.termination_error() && !a.terminate());
    a.close_input();
    try {
      a.write("a");
      CHECK(false);
    } catch (const std::logic_error&) {
    }
    try {
      a.wait();
      CHECK(false);
    } catch (const std::logic_error&) {
    }
    a = spawn({"hash-object", "--stdin"}, t.root, t.env);
    a = std::move(b);
    CHECK(!b.valid() && a.valid() && a.wait() == 0 && a.valid());
  }
  CHECK(ExecError("test", "test", ErrorCause::system, 0xf1234567U).native_code == 4045620583LL);
}

TEST(process_wait_race) {
  auto p = spawn({"hash-object", "--stdin"}, t.root, t.env);
  std::barrier gate(3);
  auto wait = [&] {
    gate.arrive_and_wait();
    try {
      return p.wait();
    } catch (const std::logic_error& e) {
      CHECK(std::string_view(e.what()) == "Already waited");
      return -1;
    }
  };
  auto a = std::async(std::launch::async, wait);
  auto b = std::async(std::launch::async, wait);
  gate.arrive_and_wait();
  p.close_input();
  p.close_input();
  const int left = a.get(), right = b.get();
  CHECK((left == 0 && right == -1) || (left == -1 && right == 0));
  CHECK(!p.terminate());
}

TEST(input_budget) {
  constexpr std::size_t tiny = 7;
  auto p = spawn({"-c", "alias.echoall=!cat", "echoall"}, t.root, t.env, tiny);
  try {
    p.write("12345678");
    CHECK(false);
  } catch (const std::length_error&) {
  }
  std::string result;
  auto done = std::async(std::launch::async, [&] { return p.wait([&](auto s) { result += s; }); });
  std::string data;
  constexpr int repetitions = 100;
  for (int i = 0; i < repetitions; ++i) data += "1234567890";
  std::string_view rest = data;
  while (!rest.empty()) {
    CHECK(p.wait_writable() == WriteStatus::writable);
    auto r = p.try_write(rest);
    CHECK(r.status == WriteStatus::writable);
    CHECK(r.accepted > 0 && r.accepted <= std::min(tiny, rest.size()));
    rest.remove_prefix(r.accepted);
  }
  p.close_input();
  CHECK(p.try_write("x").status == WriteStatus::closed);
  CHECK(done.get() == 0 && result == data);
  Options o;
  o.env = t.env;
  constexpr std::size_t small_capacity = 4096;
  o.input_capacity = small_capacity;
  o.input = std::string(2 * mebibyte, 'a');
  auto echoed = exec({"-c", "alias.echoall=!cat", "echoall"}, t.root, o).get();
  CHECK(echoed.exit_code == 0 && echoed.err.empty() && echoed.out == o.input);
}

TEST(input_cancel) {
  auto p = spawn({"-c", "alias.pause=!" + pause(long_pause), "pause"}, t.root, t.env);
  p.write(std::string(default_input_capacity, 'x'));
  CHECK(p.try_write("x").status == WriteStatus::would_block);
  auto producer = std::async(std::launch::async, [&] { return p.wait_writable(); });
  CHECK(p.terminate());
  p.terminate();
  CHECK(producer.get() == WriteStatus::cancelled);
  try {
    p.wait();
    CHECK(false);
  } catch (const ExecError& e) {
    CHECK(e.killed && e.cause == ErrorCause::signal && !e.signal.empty());
  }
}

TEST(posix_stdin_descendant) {
  auto p = spawn({"-c", "alias.hold=!exec 3<&0; sleep 30 <&3 >/dev/null 2>&1 & exit 0", "hold"},
                 t.root, t.env);
  p.write(std::string(default_input_capacity, 'x'));
  p.close_input();
  auto done = std::async(std::launch::async, [&] { return p.wait(); });
  constexpr auto deadline = 5s;
  if (done.wait_for(deadline) != std::future_status::ready) {
    p.terminate();
    CHECK(false);
  }
  CHECK(done.get() == 0);
}

static void check_aborted(std::future<Result>& f) {
  CHECK(f.wait_for(5s) == std::future_status::ready);
  try {
    f.get();
    CHECK(false);
  } catch (const ExecError& e) {
    CHECK(e.code == "ABORT_ERR" && e.cause == ErrorCause::aborted);
  }
}

TEST(context_limits) {
  ExecutionContext pool(1, 1);
  ExecutionContext other(1);
  std::promise<void> started;
  Options o;
  o.env = t.env;
  o.on_spawn = [&] { started.set_value(); };
  auto active = pool.exec({"hash-object", "--stdin"}, t.root, o);
  CHECK(started.get_future().wait_for(5s) == std::future_status::ready);
  std::stop_source cancel;
  o.on_spawn = {};
  o.signal = cancel.get_token();
  auto capture = std::make_shared<int>(0);
  std::weak_ptr<int> lifetime = capture;
  o.on_spawn = [capture] { ++*capture; };
  auto queued = pool.exec({"--version"}, t.root, o);
  capture.reset();
  o.on_spawn = {};
  try {
    pool.exec({"--version"}, t.root);
    CHECK(false);
  } catch (const std::length_error&) {
  }
  cancel.request_stop();
  CHECK(lifetime.expired());
  check_aborted(queued);
  auto pending = pool.exec({"--version"}, t.root);
  auto independent = other.exec({"--version"}, t.root).get();
  CHECK(independent.exit_code == 0 && independent.err.empty());
  check_version(independent.out);
  pool.shutdown();
  check_aborted(active);
  check_aborted(pending);
  try {
    pool.exec({"--version"}, t.root);
    CHECK(false);
  } catch (const std::logic_error&) {
  }
}

TEST(context_callback) {
  ExecutionContext pool(1);
  Options o;
  o.env = t.env;
  o.process_callback = [&](ProcessView&) {
    try {
      pool.exec({"--version"}, t.root);
      CHECK(false);
    } catch (const std::logic_error&) {
    }
    pool.shutdown();
  };
  auto active = pool.exec({"hash-object", "--stdin"}, t.root, o);
  check_aborted(active);
  pool.shutdown();
  std::future<Result> pending;
  {
    ExecutionContext busy(1);
    pending = busy.exec({"hash-object", "--stdin"}, t.root);
  }
  check_aborted(pending);
}

TEST(context_exceptions) {
  for (int i = 0; i < 4; ++i) {
    Options o;
    o.env = t.env;
    auto fail = [](auto&&...) { throw std::logic_error("user callback"); };
    if (i == 0) o.on_spawn = fail;
    if (i == 1) o.process_callback = fail;
    if (i == 2) o.on_stdout = fail;
    if (i == 3) o.on_stderr = fail;
    try {
      exec({"-c", "alias.say=!echo a && echo b >&2", "say"}, t.root, o).get();
      CHECK(false);
    } catch (const std::logic_error& e) {
      CHECK(std::string_view(e.what()) == "user callback");
    }
  }
}

TEST(callback_exception_ownership) {
  ExecError original("USER", "from callback");
  original.out = "user output";
  auto shared = std::make_exception_ptr(original);
  Options options;
  options.env = t.env;
  options.on_stdout = [shared](auto) { std::rethrow_exception(shared); };
  auto error = t.failure([&] { exec({"--version"}, t.root, options).get(); });
  CHECK(error.code == original.code && error.out == original.out && !error.killed);
  auto saved = t.failure([&] { std::rethrow_exception(shared); });
  CHECK(saved.out == original.out && !saved.killed);
}

TEST(reject_nul_cwd) {
  auto raw = t.root.native();
  raw.push_back(Path::value_type{});
  raw += Path("suffix").native();
  const Path cwd(raw);
  try {
    spawn({"--version"}, cwd, t.env).wait();
    CHECK(false);
  } catch (const std::invalid_argument&) {
  }
  try {
    exec({"--version"}, cwd).get();
    CHECK(false);
  } catch (const std::invalid_argument&) {
  }
}

TEST(context_reuse) {
  ExecutionContext pool(2);
  std::mutex mutex;
  std::set<std::thread::id> ids;
  int launches = 0;
  Options o;
  o.env = t.env;
  o.on_spawn = [&] {
    std::lock_guard lock(mutex);
    ids.insert(std::this_thread::get_id());
    ++launches;
  };
  std::vector<std::future<Result>> results;
  constexpr int submissions = 20;
  for (int i = 0; i < submissions; ++i) results.push_back(pool.exec({"--version"}, t.root, o));
  for (auto& f : results) {
    auto result = f.get();
    CHECK(result.exit_code == 0 && result.err.empty());
    check_version(result.out);
  }
  pool.shutdown();
  CHECK(launches == submissions && !ids.empty() && ids.size() <= 2);
}

TEST(context_stop_on_spawn) {
  ExecutionContext pool(1);
  Options o;
  o.env = t.env;
  o.on_spawn = [&] { pool.request_stop(); };
  o.input = std::string(default_input_capacity, 'a');
  auto f = pool.exec({"hash-object", "--stdin"}, t.root, std::move(o));
  check_aborted(f);
}

TEST(input_close_wakeup) {
  auto p = spawn({"-c", "alias.pause=!" + pause(long_pause), "pause"}, t.root, t.env);
  p.write(std::string(default_input_capacity, 'x'));
  auto producer = std::async(std::launch::async, [&] { return p.wait_writable(); });
  p.close_input();
  CHECK(producer.get() == WriteStatus::closed);
  CHECK(p.terminate());
  try {
    p.wait();
    CHECK(false);
  } catch (const ExecError& e) {
    CHECK(e.killed && e.cause == ErrorCause::signal && !e.signal.empty());
  }
}
}  // namespace tests
