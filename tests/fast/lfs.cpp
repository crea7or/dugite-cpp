#include "../helpers.hpp"

namespace tests {
TEST(lfs_help) {
  auto r = t.ok(t.root, {"lfs"});
  CHECK(r.out.find("Git LFS is a system for managing and versioning large files") != std::string::npos);
}

TEST(lfs_release) {
  auto r = t.ok(t.root, {"lfs", "version"});
  CHECK(r.out.starts_with("git-lfs/"s + lfs_version + " ("));
}
}  // namespace tests
