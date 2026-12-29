#include "../helpers.hpp"

namespace tests {
TEST(gcm_release) {
  auto version = trim(t.ok(t.root, {"credential-manager", "--version"}).out);
  CHECK(version.substr(0, version.find('+')) == gcm_version);
}
}  // namespace tests
