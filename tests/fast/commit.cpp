#include "../helpers.hpp"

namespace tests {
TEST(commit_stdin) {
  auto repo = t.init();
  t.ok(repo, {"config", "user.email", "test@example.com"});
  t.ok(repo, {"config", "user.name", "Some Test User"});
  write_file(repo / "README.md", "HELLO WORLD!");
  t.ok(repo, {"add", "README.md"});
  Options opts;
  opts.input = "committed the README";
  auto r = t.ok(repo, {"commit", "-F", "-"}, opts);
  CHECK(r.out.find("committed the README") != std::string::npos);
  CHECK(t.ok(repo, {"log", "-1", "--format=%s"}).out == "committed the README\n");
  CHECK(t.ok(repo, {"show", "HEAD:README.md"}).out == "HELLO WORLD!");
}
}  // namespace tests
