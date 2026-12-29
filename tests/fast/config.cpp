#include "../helpers.hpp"

namespace tests {
TEST(ssl_backend) {
#ifdef _WIN32
  CHECK(trim(t.ok(t.root, {"config", "--system", "http.sslBackend"}).out) == "schannel");
#else
  throw Skip{"Windows system config only"};
#endif
}

TEST(ssl_ca) {
#ifdef _WIN32
  const auto r = t.run(t.root, {"config", "--system", "http.sslCAInfo"});
  CHECK(r.exit_code == 1 && r.out.empty() && r.err.empty());
#else
  throw Skip{"Windows system config only"};
#endif
}

TEST(azure_path) {
  CHECK(trim(t.ok(t.root, {"config", "--system", "credential.https://dev.azure.com.useHttpPath"}).out)
        == "true");
}

TEST(maintenance_default) {
  CHECK(trim(t.ok(t.root, {"config", "--system", "maintenance.strategy"}).out) == "gc");
}

TEST(maintenance_override) {
  auto repo = t.init();
  auto global = t.root / "config";
  write_file(global, "");
  Options opts;
  opts.env["GIT_CONFIG_GLOBAL"] = utf8(global);
  auto strategy = [&] { return trim(t.ok(repo, {"config", "maintenance.strategy"}, opts).out); };
  CHECK(strategy() == "gc");
  write_file(global, "[maintenance]\n\tstrategy = geometric\n");
  CHECK(strategy() == "geometric");
  t.ok(repo, {"config", "--local", "maintenance.strategy", "incremental"}, opts);
  CHECK(strategy() == "incremental");
}

TEST(system_origin) {
#ifdef _WIN32
  throw Skip{"POSIX system config only"};
#else
  auto line = trim(t.ok(t.root, {"config", "--show-origin", "--system", "include.path"}).out);
  auto tab = line.find('\t');
  CHECK(tab != std::string::npos && line.starts_with("file:"));
  CHECK(fs::absolute(line.substr(5, tab - 5)).lexically_normal() == resolve_git_dir() / "etc/gitconfig");
  CHECK(line.substr(tab + 1) == "/etc/gitconfig");
#endif
}
}  // namespace tests
