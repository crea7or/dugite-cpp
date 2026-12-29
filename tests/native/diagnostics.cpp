// Produce diagnostics with the bundled Git so a changed message fails here.
#include "../helpers.hpp"

namespace tests {
TEST(real_lock_file) {
  auto repo = t.init();
  t.commit(repo, "first", "first");
  write_file(repo / ".git/index.lock", "");
  write_file(repo / "README.md", "second");
  check_error(t.run(repo, {"add", "README.md"}), GitError::LockFileAlreadyExists);
  // Variants printed by older Git and with recorded lock owners.
  const auto created = "fatal: Unable to create '/repo/.git/index.lock': File exists.\n\n"s;
  CHECK(parse_error("Another git process seems to be running in this repository, e.g.\n") ==
        GitError::LockFileAlreadyExists);
  CHECK(parse_error(created + "Lock may be held by process 42; if no git process is running, the "
                              "lock file may be stale (PIDs can be reused)") ==
        GitError::LockFileAlreadyExists);
  CHECK(!parse_error("fatal: Unable to create '/repo/.git/index.lock': No space left on device"));
}

TEST(real_unknown_host) {
  auto repo = t.init();
  t.commit(repo, "text", "first");
  const auto url = "http://dugite.invalid/repo.git"s;
  const std::vector<Args> commands{{"fetch", url}, {"push", url, "HEAD:main"},
                                   {"ls-remote", url}, {"clone", url, "copy"}};
  for (auto args : commands) {
    args.insert(args.begin(), {"-c", "http.proxy="});
    check_error(t.run(repo, args), GitError::HostDown);
  }
}

TEST(real_revert_conflict) {
  auto repo = t.init();
  for (auto text : {"one\n", "two\n", "three\n"}) t.commit(repo, text, text);
  for (auto advice : {"true", "false"}) {
    check_error(t.run(repo, {"-c", "advice.mergeConflict="s + advice, "revert", "--no-edit",
                             "HEAD~1"}),
                GitError::RevertConflicts);
    CHECK(t.ok(repo, {"diff", "--name-only", "--diff-filter=U"}).out == "README.md\n");
    t.ok(repo, {"revert", "--abort"});
  }
}

TEST(real_branch_rename) {
  auto repo = t.init("repo", "main");
  t.commit(repo, "text", "first");
  check_error(t.run(repo, {"branch", "-m", "missing", "other"}), GitError::BranchRenameFailed);
  CHECK(parse_error("fatal: branch rename failed") == GitError::BranchRenameFailed);
  CHECK(t.ok(repo, {"branch", "--format=%(refname:short)"}).out == "main\n");
}
}  // namespace tests
