#include "../helpers.hpp"

namespace tests {
TEST(external_paths) {
  auto embedded = setup_environment({}, {});
  auto external = setup_environment({{"LOCAL_GIT_DIRECTORY", utf8(t.root)}}, {});
  CHECK(embedded.git_location == resolve_git_binary(fs::path{}));
  CHECK(external.git_location == resolve_git_binary(t.root));
  CHECK(detail::path(external.env.at("GIT_EXEC_PATH").value()) ==
        resolve_git_exec_path(t.root, fs::path{}));
  CHECK(embedded.env.at("GIT_EXEC_PATH") != external.env.at("GIT_EXEC_PATH"));
  CHECK(embedded.git_location != external.git_location);
}
}  // namespace tests
