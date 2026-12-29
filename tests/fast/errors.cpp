#include "../helpers.hpp"

namespace tests {
TEST(duplicate_remote) {
  auto repo = t.init();
  t.ok(repo, {"remote", "add", "new-remote", "https://github.com"});
  check_error(t.run(repo, {"remote", "add", "new-remote", "https://gitlab.com"}),
              GitError::RemoteAlreadyExists);
  CHECK(t.ok(repo, {"remote", "get-url", "new-remote"}).out == "https://github.com\n");
}

TEST(duplicate_tag) {
  auto repo = t.init();
  write_file(repo / "text.md", "some text");
  t.ok(repo, {"add", "text.md"});
  t.ok(repo, {"commit", "-m", "add a text file"});
  t.ok(repo, {"tag", "v0.1"});
  check_error(t.run(repo, {"tag", "v0.1"}), GitError::TagAlreadyExists);
}

TEST(duplicate_branch) {
  auto repo = t.init("repo", "foo");
  t.ok(repo, {"commit", "-m", "initial", "--allow-empty"});
  check_error(t.run(repo, {"branch", "foo"}), GitError::BranchAlreadyExists);
}

TEST(unsafe_directory) {
  auto repo = t.init("branch-already-exists");
  Options opts;
  opts.env = {{"GIT_TEST_ASSUME_DIFFERENT_OWNER", "1"}, {"GIT_CONFIG_PARAMETERS", "'safe.directory='"}};
  auto r = t.run(repo, {"status"}, opts);
  check_error(r, GitError::UnsafeDirectory);
  auto captures = detail::captures(GitError::UnsafeDirectory, r.err);
  CHECK(captures.size() == 1);
  auto path = captures.front();
  CHECK(path.starts_with('\'') && path.ends_with('\''));
  CHECK(fs::equivalent(detail::path(path.substr(1, path.size() - 2)), repo));
}

static std::string bad_config(Fixture& t, std::string key, std::string value) {
  auto repo = t.init();
  write_file(repo / "text.md", "some text");
  t.ok(repo, {"add", "text.md"});
  t.ok(repo, {"config", key, value});
  auto r = t.run(repo, {"commit", "-m", "add a text file"});
  check_error(r, GitError::BadConfigValue);
  return r.err;
}

TEST(bad_boolean) {
  auto info = parse_bad_config_value_error_info(bad_config(t, "core.autocrlf", "nab"));
  CHECK(info);
  CHECK(info->value == "nab");
  CHECK(info->key == "core.autocrlf");
}

TEST(bad_numeric) {
  auto err = bad_config(t, "core.repositoryformatversion", "nan");
  auto captures = detail::captures(GitError::BadConfigValue, err);
  CHECK(captures.size() == 2);
  CHECK(captures.at(0) == "nan");
  CHECK(captures.at(1) == "core.repositoryformatversion");
}
}  // namespace tests
