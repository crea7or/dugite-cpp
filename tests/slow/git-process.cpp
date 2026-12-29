#include "../helpers.hpp"

namespace tests {
static std::string missing_url(Fixture& t) {
  auto raw = (t.root / "i-for-sure-donut-exist").generic_u8string();
  std::string url = raw.front() == u8'/' ? "file://" : "file:///";
  constexpr unsigned nibble_mask = 15;
  constexpr std::string_view hex = "0123456789ABCDEF";
  for (unsigned char c : raw) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        std::string_view("/:-._~").find(static_cast<char>(c)) != std::string_view::npos)
      url += static_cast<char>(c);
    else {
      url += '%';
      url += hex.at(c >> 4);
      url += hex.at(c & nibble_mask);
    }
  }
  return url;
}

static void check_missing_remote(const Result& r) {
  CHECK(r.exit_code == 128 && r.out.empty());
  CHECK(r.err.find("i-for-sure-donut-exist") != std::string::npos);
  CHECK(r.err.find("does not appear to be a git repository") != std::string::npos);
}

TEST(clone_missing) {
  check_missing_remote(t.run(t.root, {"clone", "--", missing_url(t), "."}));
  CHECK(!fs::exists(t.root / ".git"));
}

TEST(clone_credentials) {
  CHECK(parse_error(challenge_clone(t)) == GitError::HTTPSAuthenticationFailed);
}

TEST(fetch_missing) {
  auto repo = t.init();
  t.ok(repo, {"remote", "add", "origin", missing_url(t)});
  check_missing_remote(t.run(repo, {"fetch", "origin"}));
}

TEST(checkout_hook) {
  auto repo = t.init("repo", "main");
  t.commit(repo, "# README", "added README");
  t.ok(repo, {"checkout", "-b", "some-other-branch"});
  auto hook = repo / ".git/hooks/post-checkout";
  fs::create_directories(hook.parent_path());
  write_file(hook, "#!/bin/sh\necho 'post-check out hook ran'\n");
#ifndef _WIN32
  fs::permissions(hook, fs::perms::owner_exec, fs::perm_options::add);
#endif
  auto r = t.ok(repo, {"checkout", "main"});
  CHECK(r.err.find("post-check out hook ran") != std::string::npos);
  CHECK(t.ok(repo, {"branch", "--show-current"}).out == "main\n");
}
}  // namespace tests
