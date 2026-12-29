#include "../helpers.hpp"

namespace tests {
static void layout(std::string arch, std::string dir) {
  auto root = fs::absolute("git");
  Environment overrides{{"LOCAL_GIT_DIRECTORY", utf8(root)}, {"GIT_EXEC_PATH", ""}};
  auto result = detail::setup_for("win32", arch, overrides, {{"PATH", "existing-path"}});
  CHECK(result.git_location == root / "cmd/git.exe");
  CHECK(result.env.at("GIT_EXEC_PATH") == utf8(root / dir / "libexec/git-core"));
  auto prefix = utf8(root) + "\\" + dir;
  CHECK(result.env.at("PATH") == prefix + "\\bin;" + prefix + "\\usr\\bin;existing-path");
  auto custom = utf8(fs::absolute("custom-git-core"));
  overrides["GIT_EXEC_PATH"] = custom;
  CHECK(detail::setup_for("win32", arch, overrides, {}).env.at("GIT_EXEC_PATH") == custom);
}

TEST(layout_x64) { layout("x64", "ucrt64"); }
TEST(layout_ia32) { layout("ia32", "mingw32"); }
TEST(layout_arm64) { layout("arm64", "clangarm64"); }

TEST(author_env) {
  Options opts;
  opts.env = {{"GIT_AUTHOR_NAME", "Foo Bar"}, {"GIT_AUTHOR_EMAIL", "foo@bar.com"},
              {"GIT_AUTHOR_DATE", "Wed, 05 Oct 2016 23:33:27 +0200"}};
  CHECK(t.ok(t.root, {"var", "GIT_AUTHOR_IDENT"}, opts).out ==
        "Foo Bar <foo@bar.com> 1475703207 +0200\n");
}

TEST(calculated_exec_path) {
  Environment parent;
  CHECK(!parent.contains("GIT_EXEC_PATH"));
  auto actual = detail::path(setup_environment({}, parent).env.at("GIT_EXEC_PATH").value());
  CHECK(actual.is_absolute() && fs::is_directory(actual));
  CHECK(actual == resolve_git_exec_path(fs::path{}, fs::path{}));
}

TEST(inherited_exec_path) {
  Environment parent;
  CHECK(!parent.contains("GIT_EXEC_PATH"));
  auto path = utf8(fs::absolute(__FILE__));
  parent["GIT_EXEC_PATH"] = path;
  CHECK(setup_environment({}, parent).env.at("GIT_EXEC_PATH") == path);
}

TEST(win_installed_helpers) {
  auto result = setup_environment({}, {});
  auto path = result.env.at("PATH").value();
  auto bin = detail::path(path.substr(0, path.find(';')));
  CHECK(fs::exists(result.git_location));
  CHECK(fs::exists(bin / "git-credential-manager.exe"));
  CHECK(fs::exists(detail::path(result.env.at("GIT_EXEC_PATH").value()) / "git-lfs.exe"));
}

TEST(win_path_case) {
  auto env = setup_environment({{"PATH", "custom-path"}}, {{"path", "env-path"}}).env;
  CHECK(!env.contains("PATH"));
  auto path = env.at("path").value();
  CHECK(path.ends_with(";custom-path") && path.find("env-path") == std::string::npos);
}

TEST(posix_path_case) {
  auto env = setup_environment({{"PATH", "WOW_SUCH_CASE_SENSITIVITY"}},
                               {{"path", "wow-such-case-sensitivity"}}).env;
  CHECK(env.at("PATH") == "WOW_SUCH_CASE_SENSITIVITY");
  CHECK(env.at("path") == "wow-such-case-sensitivity");
}
}  // namespace tests
