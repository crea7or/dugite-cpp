#include "../helpers.hpp"
#include "../../src/process_internal.hpp"
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace tests {
TEST(utf16_boundaries) {
  using detail::encode;
  constexpr auto wide = Encoding::utf16le;
  const auto pair = "\x3d\xd8\x00\xde"s;
  const auto bad = "\xef\xbf\xbd"s;
  CHECK(encode(pair, wide, false) == "😀");
  CHECK(encode(pair + "x", wide, false) == "😀");
  CHECK(encode("\x00\xdc"s, wide, false) == bad);
  CHECK(encode("\x00\xd8"s, wide, false) == bad);
  CHECK(encode("\x00\xd8X\0"s, wide, false) == bad + "X");
  CHECK(encode("\x00\xd8\x00\xe0"s, wide, false) == bad + "\xee\x80\x80");
  CHECK(encode("\x00\xd8"s + pair, wide, false) == bad + "😀");
  CHECK(encode("\x00\xd8\x00\xdc\xff\xdb\xff\xdf"s, wide, false) ==
        "\xf0\x90\x80\x80\xf4\x8f\xbf\xbf");
  CHECK(encode("€", wide, true) == "\xac\x20");
  CHECK(encode("\xac\x20", wide, false) == "€");
}

TEST(utf8_invalid_sequences) {
  const auto bad = "\xef\xbf\xbd"s;
  const auto decode = [](std::string_view s) { return detail::encode(s, Encoding::utf8, false); };
  CHECK(decode("\xe0\x9f\xbf") == bad + bad + bad);
  CHECK(decode("\xed\xa0\x80") == bad + bad + bad);
  CHECK(decode("\xf0\x8f\xbf\xbf") == bad + bad + bad + bad);
  CHECK(decode("\xf4\x90\x80\x80") == bad + bad + bad + bad);
  CHECK(decode("\xf5\xff") == bad + bad);
  CHECK(decode("\xe2\x82Z") == bad + "Z");
  CHECK(decode("\xf0\x90\xc2\xa2") == bad + "¢");
  CHECK(decode("\xe0\xa0\x80\xed\x9f\xbf\xf4\x8f\xbf\xbf") ==
        "\xe0\xa0\x80\xed\x9f\xbf\xf4\x8f\xbf\xbf");
}

TEST(radix_boundaries) {
  using detail::encode;
  const auto bytes = "\xfb\xff"s;
  for (auto codec : {Encoding::base64, Encoding::base64url}) {
    CHECK(encode("+/8=ignored", codec, true) == bytes);
    CHECK(encode(" -\n_!8", codec, true) == bytes);
    CHECK(encode("TQ==", codec, true) == "M");
    CHECK(encode("Z", codec, true).empty());
  }
  CHECK(encode("aB0", Encoding::hex, true) == "\xab");
  CHECK(encode("aB!CD", Encoding::hex, true) == "\xab");
  CHECK(encode("x\0y"s, Encoding::buffer, false) == "x\0y"s);
}

TEST(decoder_split_limits) {
  using detail::limited_output;
  const auto bad = "\xef\xbf\xbd"s;
  const auto data = "x\0\x3d\xd8\x00\xdeZ\0"s;
  CHECK(detail::utf16_pending(1, data.substr(1, 3)) == 2);
  CHECK(detail::utf16_pending(2, data.substr(4, 2)) == 0);
  CHECK(detail::utf16_pending(3, data.substr(5)) == 0);
  CHECK(limited_output(data, Encoding::utf16le, 1) == "x");
  CHECK(limited_output(data, Encoding::utf16le, 1, 1) == "x");
  CHECK(limited_output(data, Encoding::utf16le, 2, 2) == "x");
  CHECK(limited_output(data, Encoding::utf16le, 3, 2) == "x" + bad);
  CHECK(limited_output(data, Encoding::utf16le, 3, 3) == "x" + bad);
  CHECK(limited_output(data, Encoding::utf16le, 4, 4) == "x😀");
  CHECK(limited_output(data, Encoding::utf16le, 5, 5) == "x😀");
  CHECK(limited_output(data, Encoding::utf16le, 6, 6) == "x😀");
  CHECK(limited_output(data, Encoding::utf16le, 7, 7) == "x😀Z");
  CHECK(limited_output("😀!", Encoding::utf8, 1) == bad);
  CHECK(limited_output("😀!", Encoding::utf8, 2, 2) == "😀");
  CHECK(limited_output("abcde", Encoding::base64url, 4, 4) == "YWJjZ");
}

TEST(utf16_stream_overflow) {
  using namespace std::chrono_literals;
  // Make Git wait for an acknowledgement between writes so separate reads
  // are guaranteed. Node's StringDecoder treats 5 and 4+1 differently.
  const auto data = "x\0\x3d\xd8\x00\xdeZ\0"s;
  constexpr std::size_t limit = 5;
  for (const auto first : {limit, limit - 1}) {
    write_file(t.root / "first", data.substr(0, first));
    write_file(t.root / "middle", data.substr(first, limit - first));
    write_file(t.root / "last", data.substr(limit));
    std::promise<void> read_first, read_middle;
    std::string observed;
    Options opts;
    opts.encoding = Encoding::utf16le;
    opts.max_buffer = limit;
    opts.on_stdout = [&](auto chunk) {
      observed += chunk;
      if (observed.size() == first) read_first.set_value();
      if (observed.size() == limit) read_middle.set_value();
    };
    opts.process_callback = [&](ProcessView& p) {
      CHECK(read_first.get_future().wait_for(5s) == std::future_status::ready);
      p.write("go\n");
      CHECK(read_middle.get_future().wait_for(5s) == std::future_status::ready);
      p.write("go\n");
      p.close_input();
    };
    auto error = t.failure([&] {
      t.run(t.root, {"-c", "alias.emit=!cat first && read a && cat middle && read b && cat last",
                     "emit"}, opts);
    });
    CHECK(observed == data);
    CHECK(error.code == "ERR_CHILD_PROCESS_STDIO_MAXBUFFER" && error.cause == ErrorCause::range);
    CHECK(error.out == (first == limit ? "x😀" : "x😀Z") && error.err.empty());
  }
}

TEST(diagnostic_boundaries) {
  CHECK(error_name(GitError::BadConfigValue) == "BadConfigValue");
  CHECK(error_name(GitError::Count) == "Unknown");
  CHECK(!parse_bad_config_value_error_info("no config diagnostics"));
  CHECK(!parse_bad_config_value_error_info("fatal: bad boolean config value '' for 'core.a'"));
  CHECK(!parse_bad_config_value_error_info("fatal: bad numeric config value '1' for ''"));
  CHECK(!parse_bad_config_value_error_info("fatal: bad numeric config value 'long value'"));
  auto info = parse_bad_config_value_error_info(
      "unrelated\r\nfatal: bad numeric config value 'oops\r\n"
      "fatal: bad boolean config value 'can't' for 'core.flag'\nignored");
  CHECK(info && info->key == "core.flag" && info->value == "can't");
  auto unsafe = detail::captures(GitError::UnsafeDirectory,
      "fatal: detected dubious ownership in repository at \r\n"
      "fatal: detected dubious ownership in repository at /repo\nhint");
  CHECK(unsafe == std::vector<std::string>{"/repo"});
  CHECK(detail::captures(GitError::UnsafeDirectory, "no match").empty());
  const auto audit = "ERROR: key\n[EPOLICYKEYAGE]\nfatal: Could not read from remote repository"s;
  CHECK(!parse_error(audit));
  CHECK(!parse_error(audit + "\r\n"));
  CHECK(parse_error(audit + "\n" + audit + ".") == GitError::SSHKeyAuditUnverified);
  CHECK(!parse_error("GITHUB PUSH PROTECTION"));
  CHECK(!parse_error("GITHUB PUSH PROTECTIONPush cannot contain secrets"));
}

TEST(rebase_diagnostic_spacing) {
  const auto first = "error: cannot rebase: You have unstaged changes.\n"s;
  const auto last = "error: Please commit or stash them."s;
  CHECK(parse_error(first + "  \t\n" + last) == GitError::RebaseWithLocalChanges);
  CHECK(!parse_error(first + "other " + last));
}

TEST(archive_path_discovery) {
  const auto root = fs::absolute("app.asar.unpacked") / "git";
  CHECK(resolve_embedded_git_dir() == root);
  CHECK(resolve_git_dir() == root);
  CHECK(resolve_git_exec_path() == fs::absolute("custom-helpers"));
  auto linux_config = detail::setup_for("linux", "x64", {}, {});
  CHECK(linux_config.env.at("PREFIX") == utf8(root));
  CHECK(linux_config.env.at("GIT_SSL_CAINFO") == utf8(root / "ssl/cacert.pem"));
  auto custom = detail::setup_for("linux", "x64", {{"GIT_SSL_CAINFO", "trusted.pem"}}, {});
  CHECK(custom.env.at("GIT_SSL_CAINFO") == "trusted.pem");
}

TEST(external_layouts) {
  Environment external{{"LOCAL_GIT_DIRECTORY", utf8(t.root)}};
  auto resolve = [&](std::string_view os) {
    return detail::setup_for(os, "x64", external, {}).env;
  };
  fs::create_directories(t.root / "mingw64");
  CHECK(resolve("win32").at("GIT_EXEC_PATH") == utf8(t.root / "mingw64" / "libexec/git-core"));
  fs::create_directories(t.root / "ucrt64");
  CHECK(resolve("win32").at("GIT_EXEC_PATH") == utf8(t.root / "ucrt64" / "libexec/git-core"));
  fs::create_directories(t.root / "lib/git-core");
  auto linux_env = resolve("linux");
  CHECK(linux_env.at("GIT_EXEC_PATH") == utf8(t.root / "lib/git-core"));
  CHECK(!linux_env.contains("GIT_CONFIG_SYSTEM") && !linux_env.contains("GIT_TEMPLATE_DIR"));
  CHECK(!linux_env.contains("GIT_SSL_CAINFO"));
  fs::create_directories(t.root / "etc");
  fs::create_directories(t.root / "share/git-core/templates");
  fs::create_directories(t.root / "libexec/git-core");
  write_file(t.root / "etc/gitconfig", "");
  auto mac = resolve("darwin");
  CHECK(mac.at("GIT_EXEC_PATH") == utf8(t.root / "libexec/git-core"));
  CHECK(mac.at("GIT_TEMPLATE_DIR") == utf8(t.root / "share/git-core/templates"));
  CHECK(mac.at("GIT_CONFIG_SYSTEM") == utf8(t.root / "etc/gitconfig"));
  CHECK(!mac.contains("PREFIX"));
  external["GIT_CONFIG_SYSTEM"] = "custom";
  external["GIT_TEMPLATE_DIR"] = "templates";
  CHECK(resolve("linux").at("GIT_CONFIG_SYSTEM") == "custom");
  CHECK(resolve("linux").at("GIT_TEMPLATE_DIR") == "templates");
  CHECK(resolve_git_exec_path(t.root, t.root / "x/../override") == t.root / "override");
}

TEST(invalid_environment_and_input) {
  auto rejects = [](auto action) {
    try {
      action();
    } catch (const std::invalid_argument&) {
      return true;
    }
    return false;
  };
  for (auto key : {""s, "A=B"s, "A\0B"s})
    CHECK(rejects([&] { setup_environment({{key, "ignored"}}, {}); }));
  CHECK(rejects([] { setup_environment({}, {{"KEY", "x\0y"s}}); }));
  CHECK(rejects([] { detail::path("a\0b"s); }));
  CHECK(rejects([&] { spawn({"bad\0argument"s}, t.root, t.env); }));
  CHECK(rejects([&] { spawn({"status"}, t.root, t.env, 0); }));
  CHECK(rejects([] { ExecutionContext context(1, 0); }));
  CHECK(rejects([] { ExecutionContext context(0, 1); }));
}

TEST(process_view_flow) {
  Options opts;
  opts.process_callback = [](ProcessView& p) {
    auto empty = p.try_write("");
    CHECK(empty.accepted == 0 && empty.status == WriteStatus::writable);
    CHECK(p.wait_writable() == WriteStatus::writable);
    auto result = p.try_write("foo bar");
    CHECK(result.status == WriteStatus::writable && result.accepted == std::string_view("foo bar").size());
    p.close_input();
    CHECK(p.wait_writable() == WriteStatus::closed);
    auto late = p.try_write("late");
    CHECK(late.accepted == 0 && late.status == WriteStatus::closed);
  };
  CHECK(t.ok(t.root, {"hash-object", "--stdin"}, opts).out ==
        "96c906756d7b91c45322617c9295e4a80d52d1c5\n");
}

TEST(process_view_stop) {
  Options opts;
  opts.env = t.env;
  opts.process_callback = [](ProcessView& p) {
    CHECK(!p.terminate(Signal{0}));
    CHECK(p.terminate(Signal::kill));
    auto late = p.try_write("after stop");
    CHECK(late.status == WriteStatus::cancelled && late.accepted == 0);
    CHECK(p.wait_writable() == WriteStatus::cancelled);
  };
  auto e = t.failure([&] { exec({"hash-object", "--stdin"}, t.root, opts).get(); });
  CHECK(e.signal == "SIGKILL" && e.killed && e.cause == ErrorCause::signal);
}

TEST(spawn_sink_failure) {
  for (bool stderr_only : {false, true}) {
    auto process = spawn({"-c", stderr_only ? "alias.emit=!printf diagnostic >&2"
                                           : "alias.emit=!printf payload", "emit"}, t.root, t.env);
    const std::string_view expected = stderr_only ? "diagnostic" : "payload";
    std::string received, other;
    auto reject = [&](std::string_view chunk) {
      received += chunk;
      if (received.size() >= expected.size()) throw std::runtime_error("sink failure");
    };
    auto collect = [&](std::string_view chunk) { other += chunk; };
    bool caught = false;
    try {
      if (stderr_only)
        process.wait(collect, reject);
      else
        process.wait(reject, collect);
    } catch (const std::runtime_error& e) {
      caught = std::string_view(e.what()) == "sink failure";
    }
    CHECK(caught && received == expected && other.empty());
    CHECK(process.termination_error() == 0);
    CHECK(!process.terminate());
  }
}

TEST(native_error_translation) {
  // Exercise a real launch failure as well as exceptional system conditions.
  auto missing = t.failure([&] { spawn({"--version"}, t.root / "missing", t.env); });
  CHECK(missing.cause == ErrorCause::system && missing.code == "ENOENT");
#ifdef _WIN32
  CHECK(missing.native_code == ERROR_DIRECTORY || missing.native_code == ERROR_PATH_NOT_FOUND);
#else
  CHECK(missing.native_code == ENOENT);
#endif
  // Feed native errors directly to the same translator used after a failed stop.
  // This avoids exhausting system memory, descriptors or disk in the test runner.
  struct Mapping {
    std::int64_t number;
    std::string_view code;
  };
  constexpr auto cases = std::to_array<Mapping>({
#ifdef _WIN32
      {ERROR_FILE_NOT_FOUND, "ENOENT"}, {ERROR_PATH_NOT_FOUND, "ENOENT"},
      {ERROR_DIRECTORY, "ENOENT"}, {ERROR_INVALID_NAME, "ENOENT"},
      {ERROR_ACCESS_DENIED, "EACCES"}, {ERROR_ELEVATION_REQUIRED, "EACCES"},
      {ERROR_BAD_EXE_FORMAT, "ENOEXEC"}, {ERROR_TOO_MANY_OPEN_FILES, "EMFILE"},
      {ERROR_OUTOFMEMORY, "ENOMEM"}, {ERROR_NOT_ENOUGH_MEMORY, "ENOMEM"},
      {ERROR_FILENAME_EXCED_RANGE, "ENAMETOOLONG"}, {ERROR_INVALID_PARAMETER, "EINVAL"},
      {ERROR_NO_SYSTEM_RESOURCES, "EAGAIN"}, {ERROR_DISK_FULL, "ENOSPC"},
      {ERROR_INVALID_HANDLE, "EIO"},
#else
      {ENOENT, "ENOENT"}, {EACCES, "EACCES"}, {ENOEXEC, "ENOEXEC"}, {EMFILE, "EMFILE"},
      {ENFILE, "ENFILE"}, {ENOMEM, "ENOMEM"}, {EAGAIN, "EAGAIN"}, {E2BIG, "E2BIG"},
      {EINVAL, "EINVAL"}, {EPERM, "EPERM"}, {EBADF, "EBADF"}, {ECHILD, "ECHILD"},
      {ENOTDIR, "ENOTDIR"}, {ENAMETOOLONG, "ENAMETOOLONG"}, {ELOOP, "ELOOP"},
      {ETXTBSY, "ETXTBSY"}, {ENOSPC, "ENOSPC"}, {ESRCH, "ESRCH"}, {EINTR, "EINTR"},
      {EIO, "EIO"},
#endif
  });
  for (const auto& item : cases) {
    auto e = t.failure([&] { detail::termination_failure(item.number); });
    CHECK(e.cause == ErrorCause::system && e.code == item.code && e.native_code == item.number);
    CHECK(std::string_view(e.what()).find("terminate") != std::string_view::npos);
  }
}

TEST(signal_metadata) {
  auto child = spawn({"hash-object", "--stdin"}, t.root, t.env);
  CHECK(child.terminate(Signal::interrupt));
  auto interrupted = t.failure([&] { child.wait(); });
  CHECK(interrupted.code == "SIGNAL" && interrupted.cause == ErrorCause::signal);
  CHECK(interrupted.signal == "SIGINT" && interrupted.killed);
  struct Mapping {
    Signal signal;
    std::string_view name;
  };
  constexpr auto cases = std::to_array<Mapping>({
      {Signal::interrupt, "SIGINT"}, {Signal::quit, "SIGQUIT"}, {Signal::kill, "SIGKILL"},
      {Signal::terminate, "SIGTERM"}, {Signal{0}, "0"},
#ifndef _WIN32
      {Signal{SIGHUP}, "SIGHUP"}, {Signal{SIGILL}, "SIGILL"}, {Signal{SIGABRT}, "SIGABRT"},
      {Signal{SIGFPE}, "SIGFPE"}, {Signal{SIGSEGV}, "SIGSEGV"}, {Signal{SIGPIPE}, "SIGPIPE"},
      {Signal{SIGALRM}, "SIGALRM"}, {Signal{SIGUSR1}, "SIGUSR1"}, {Signal{SIGUSR2}, "SIGUSR2"},
      {Signal{SIGBUS}, "SIGBUS"}, {Signal{SIGTRAP}, "SIGTRAP"}, {Signal{SIGXCPU}, "SIGXCPU"},
      {Signal{SIGXFSZ}, "SIGXFSZ"}, {Signal{SIGSYS}, "SIGSYS"}, {Signal{SIGPROF}, "SIGPROF"},
      {Signal{SIGVTALRM}, "SIGVTALRM"},
#endif
  });
  for (const auto& item : cases) {
    auto e = t.failure([&] { detail::signal_failure(item.signal, false); });
    CHECK(e.cause == ErrorCause::signal && e.code == "SIGNAL" && !e.killed);
    CHECK(e.signal == item.name);
  }
}

#ifndef _WIN32
TEST(posix_reaped_child) {
  // Simulate an application-wide child reaper consuming this exit status first.
  auto p = spawn({"--version"}, t.root, t.env);
  auto pid = static_cast<pid_t>(p.id());
  int status = 0;
  CHECK(waitpid(pid, &status, 0) == pid);
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
  auto e = t.failure([&] { p.wait(); });
  CHECK(e.code == "ECHILD" && e.native_code == ECHILD);
  CHECK(!p.terminate());
}

TEST(posix_closed_standard_input) {
  // Each CTest case owns a separate process. The new pipe must move away from fd 0.
  CHECK(close(STDIN_FILENO) == 0 || errno == EBADF);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) Verify the fd is unoccupied.
  CHECK(fcntl(STDIN_FILENO, F_GETFD) == -1 && errno == EBADF);
  auto child = spawn({"hash-object", "--stdin"}, t.root, t.env);
  child.write("foo bar");
  child.close_input();
  std::string output;
  CHECK(child.wait([&](auto bytes) { output.append(bytes); }) == 0);
  CHECK(output == "96c906756d7b91c45322617c9295e4a80d52d1c5\n");
}
#endif
}  // namespace tests
