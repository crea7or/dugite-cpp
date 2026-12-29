#include "../helpers.hpp"

namespace tests {
TEST(status_porcelain) {
  auto repo = t.init();
  write_file(repo / "README.md", "HELLO WORLD!");
  t.ok(repo, {"add", "README.md"});
  auto r = t.ok(repo, {"status", "--untracked-files=all", "--porcelain", "-z"});
  CHECK(r.out == "A  README.md\0"s && r.err.empty());
}
}  // namespace tests
