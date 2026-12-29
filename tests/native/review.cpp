#include "../helpers.hpp"
#include <array>
#include <chrono>
#include <thread>

namespace tests {
using namespace std::chrono_literals;

TEST(missing_diagnostics) {
  const auto cases = std::to_array<std::pair<GitError, const char*>>(
      {{GitError::SSHPermissionDenied, "fatal: Could not read from remote repository."},
       {GitError::RemoteDisconnection, "fatal: the remote end hung up unexpectedly"},
       {GitError::HTTPSRepositoryNotFound,
        "fatal: repository 'https://example.invalid/repo' not found"},
       {GitError::SSHRepositoryNotFound, "ERROR: Repository not found"},
       {GitError::PushNotFastForward,
        "(non-fast-forward)\nerror: failed to push some refs to 'origin'"},
       {GitError::BranchDeletionFailed, "error: unable to delete 'foo': remote ref does not exist"},
       {GitError::DefaultBranchDeletionFailed,
        "[remote rejected] main (deletion of the current branch prohibited)"},
       {GitError::RevertConflicts,
        "error: could not revert abc\nhint: after resolving the conflicts, mark the corrected "
        "paths\nhint: with 'git add <paths>' or 'git rm <paths>'\nhint: and commit the result with "
        "'git commit'"},
       {GitError::EmptyRebasePatch,
        "Applying: fix\nNo changes - did you forget to use 'git add'?\nIf there is nothing left to "
        "stage, chances are that something else\nalready applied it"},
       {GitError::NoMatchingRemoteBranch,
        "There are no candidates for merging among the refs that you just fetched.\nGenerally this "
        "means that you provided a wildcard refspec which had no\nmatches on the remote end."},
       {GitError::NothingToCommit, "nothing to commit, working tree clean"},
       {GitError::NoSubmoduleMapping, "No submodule mapping found in .gitmodules for path 'sub'"},
       {GitError::SubmoduleRepositoryDoesNotExist,
        "fatal: repository 'sub' does not exist\nfatal: clone of 'url' into submodule path 'sub' "
        "failed"},
       {GitError::InvalidSubmoduleSHA,
        "Fetched in submodule path 'sub', but it did not contain abc. Direct fetching of that "
        "commit failed."},
       {GitError::LocalPermissionDenied,
        "fatal: could not create work tree dir 'tmp': Permission denied"},
       {GitError::InvalidMerge, "merge: unknown - not something we can merge"},
       {GitError::InvalidRebase, "fatal: invalid upstream 'unknown'"},
       {GitError::NonFastForwardMergeIntoEmptyHead,
        "fatal: Non-fast-forward commit does not make sense into an empty head"},
       {GitError::PatchDoesNotApply, "error: sample.txt: patch does not apply"},
       {GitError::ConfigLockFileAlreadyExists,
        "error: could not lock config file .git/config: File exists"},
       {GitError::MergeCommitNoMainlineOption,
        "error: commit abc is a merge but no -m option was given"}});
  for (auto [expected, text] : cases)
    if (parse_error(text) != expected) throw std::runtime_error(std::string(error_name(expected)));
}

TEST(long_messages) {
  constexpr std::size_t name_length = 100000;
  std::string long_name(name_length, 'x');
  CHECK(parse_error("fatal: repository '" + long_name + "' not found") ==
        GitError::HTTPSRepositoryNotFound);
  CHECK(!parse_error("fatal: repository '" + long_name + "' almost found"));
  auto msg = "fatal: bad numeric config value '" + long_name + "' for 'core.test'";
  CHECK(parse_error(msg) == GitError::BadConfigValue);
  auto info = parse_bad_config_value_error_info(msg);
  CHECK(info && info->key == "core.test" && info->value == long_name);
  CHECK(!parse_error("fatal: repository 'a\nb' not found"));
}

TEST(progress_and_result) {
  std::string out, err;
  std::promise<void> ready;
  auto seen = ready.get_future();
  Options opts;
  opts.on_stdout = [&](auto chunk) { out += chunk; };
  opts.on_stderr = [&](auto chunk) {
    if (err.empty()) ready.set_value();
    err += chunk;
  };
  opts.process_callback = [&](ProcessView& child) {
    CHECK(seen.wait_for(5s) == std::future_status::ready);
    child.write("payload");
    child.close_input();
  };
  auto r = t.ok(t.root, {"-c", "alias.live=!echo progress >&2 && cat", "live"}, opts);
  CHECK(out == "payload" && out == r.out);
  CHECK(err == "progress\n" && err == r.err);
}

TEST(spawn_duplex) {
  std::string block(mebibyte, 'q'), out, errors;
  write_file(t.root / "block", block);
  auto child =
      spawn({"-c", "alias.both=!cat block && cat block >&2 && cat", "both"}, t.root, t.env);
  child.write(block);
  child.close_input();
  CHECK(child.wait([&](auto s) { out += s; }, [&](auto s) { errors += s; }) == 0);
  CHECK(out == block + block && errors == block);
}

TEST(invalid_options_no_execution) {
  Options opts;
  constexpr Signal invalid_signal{9999};
  opts.kill_signal = invalid_signal;
  bool rejected = false;
  try {
    t.run(t.root, {"init"}, opts);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  CHECK(rejected && !fs::exists(t.root / ".git"));
}

TEST(nonblocking_future) {
  std::stop_source stop;
  Options opts;
  opts.signal = stop.get_token();
  opts.env = t.env;
  auto started = std::make_shared<std::promise<void>>();
  opts.on_spawn = [started] { started->set_value(); };
  auto pending = exec({"hash-object", "--stdin"}, t.root, opts);
  started->get_future().get();
  auto release = std::async(std::launch::async, [f = std::move(pending)]() mutable { f = {}; });
  auto status = release.wait_for(1s);
  stop.request_stop();
  release.get();
  CHECK(status == std::future_status::ready);
}

TEST(overflow_before_abort) {
  std::stop_source stop;
  Options opts;
  opts.signal = stop.get_token();
  opts.max_buffer = 1;
  opts.on_stdout = [&](auto) { stop.request_stop(); };
  auto error = t.failure([&] { t.run(t.root, {"--version"}, opts); });
  CHECK(error.code == "ERR_CHILD_PROCESS_STDIO_MAXBUFFER" && error.out == "g");
}

TEST(multibyte_limits) {
  Options opts;
  opts.max_buffer = 1;
  write_file(t.root / "data", "é");
  auto fail = [&] {
    auto e = t.failure([&] { t.run(t.root, {"-c", "alias.showdata=!cat data", "showdata"}, opts); });
    CHECK(e.code == "ERR_CHILD_PROCESS_STDIO_MAXBUFFER" && e.cause == ErrorCause::range);
    CHECK(e.err.empty());
    return e;
  };
  CHECK(fail().out == "é");
  opts.encoding = Encoding::buffer;
  CHECK(fail().out == "\xc3");
  CHECK(detail::limited_output("€Z", Encoding::utf8, 2) == "€Z");
  CHECK(detail::limited_output("é€Z", Encoding::utf8, 3, 2) == "é€");
  CHECK(detail::limited_output("é€Z", Encoding::utf8, 3, 3) == "é€");
  CHECK(detail::limited_output("a\0b\0"s, Encoding::utf16le, 2) == "ab");
  CHECK(detail::limited_output("abc", Encoding::hex, 3) == "616");
  CHECK(detail::limited_output("abc", Encoding::base64, 3) == "YWJ");
}

TEST(discovery_values) {
  auto root = utf8(t.root);
  auto custom = utf8(t.root / "helpers");
  Environment parent{{"LOCAL_GIT_DIRECTORY", root}, {"GIT_EXEC_PATH", custom}, {"DELETED", "x"}};
  Environment unset{{"LOCAL_GIT_DIRECTORY", {}}, {"GIT_EXEC_PATH", {}}, {"DELETED", {}}};
  auto config = setup_environment(unset, parent);
  CHECK(!config.env.contains("DELETED"));
  CHECK(!config.env.contains("LOCAL_GIT_DIRECTORY"));
  CHECK(config.git_location == resolve_git_binary(t.root));
  CHECK(config.env.at("GIT_EXEC_PATH") == custom);
  auto empty = setup_environment({{"LOCAL_GIT_DIRECTORY", ""}, {"GIT_EXEC_PATH", ""}}, parent);
  CHECK(empty.git_location == resolve_git_binary(fs::path{}));
  CHECK(detail::path(empty.env.at("GIT_EXEC_PATH").value()) ==
        resolve_git_exec_path(fs::path{}, fs::path{}));
}

TEST(cwd_snapshot) {
  auto original = fs::current_path();
  struct Restore {
    explicit Restore(fs::path saved) : cwd(std::move(saved)) {}
    Restore(const Restore&) = delete;
    Restore& operator=(const Restore&) = delete;
    Restore(Restore&&) = delete;
    Restore& operator=(Restore&&) = delete;
    fs::path cwd;
    ~Restore() {
      std::error_code ec;
      fs::current_path(cwd, ec);
    }
  } restore{original};
  auto repo = t.init("relative");
  fs::current_path(t.root);
  Options opts;
  opts.env = t.env;
  auto pending = exec({"rev-parse", "--show-toplevel"}, "relative", opts);
  fs::current_path(original);
  auto result = pending.get();
  CHECK(result.exit_code == 0);
  CHECK(fs::equivalent(detail::path(trim(result.out)), repo));
}

TEST(callback_failure) {
  Options opts;
  std::string received;
  opts.on_stdout = [&](auto chunk) {
    received += chunk;
    throw std::logic_error("receiver stopped");
  };
  try {
    t.run(t.root, {"-c", "alias.emit=!printf X", "emit"}, opts);
  } catch (const std::logic_error& error) {
    CHECK(received == "X");
    CHECK(std::string_view(error.what()) == "receiver stopped");
    return;
  }
  throw std::runtime_error("Missing callback exception");
}

TEST(posix_cancel_descendants) {
  for (auto command : {"trap \"\" TERM; echo ready; while :; do sleep 1; done",
                       "(trap \"\" TERM; echo ready; sleep 15) & exit 0"}) {
    std::stop_source stop;
    Options opts;
    opts.signal = stop.get_token();
    opts.env = t.env;
    std::promise<void> ready;
    opts.on_stdout = [&](auto) { ready.set_value(); };
    auto pending = exec({"-c", "alias.hold=!"s + command, "hold"}, t.root, opts);
    CHECK(ready.get_future().wait_for(5s) == std::future_status::ready);
    constexpr auto startup_delay = 150ms;
    std::this_thread::sleep_for(startup_delay);
    stop.request_stop();
    CHECK(pending.wait_for(4s) == std::future_status::ready);
    auto error = t.failure([&] { pending.get(); });
    CHECK(error.code == "ABORT_ERR" && error.cause == ErrorCause::aborted && error.killed);
    CHECK(error.out == "ready\n");
  }
}

TEST(posix_launch_errors) {
  auto bin = t.root / "bin";
  fs::create_directory(bin);
  write_file(bin / "git", "invalid executable");
  Options opts;
  opts.env["LOCAL_GIT_DIRECTORY"] = utf8(t.root);
  auto error = [&] { return t.failure([&] { t.run(t.root, {"status"}, opts); }); };
  CHECK(error().code == "EACCES");
  fs::permissions(bin / "git", fs::perms::owner_exec, fs::perm_options::add);
  CHECK(error().code == "ENOEXEC");
}
}  // namespace tests
