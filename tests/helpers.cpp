#include "helpers.hpp"
#include <random>

namespace tests {
std::string utf8(const fs::path& path) {
  auto s = path.u8string();
  return {s.begin(), s.end()};
}

void write_file(const fs::path& path, std::string_view data) {
  std::ofstream file;
  file.exceptions(std::ios::badbit | std::ios::failbit);
  file.open(path, std::ios::binary);
  file << data;
  file.close();
}

std::string trim(std::string text) {
  text.erase(0, text.find_first_not_of(" \t\r\n"));
  text.erase(text.find_last_not_of(" \t\r\n") + 1);
  return text;
}

std::string pause(int seconds) {
#ifdef _WIN32
  // Ping waits one second between echo requests.
  return "ping -n " + std::to_string(seconds + 1) + " 127.0.0.1 >/dev/null";
#else
  return "sleep " + std::to_string(seconds);
#endif
}

Fixture::Fixture() {
  std::random_device random;
  constexpr int attempts = 10;
  for (int i = 0; i < attempts; ++i) {
    root = fs::temp_directory_path() / ("dugite-" + std::to_string(random()));
    if (fs::create_directory(root)) break;
    root.clear();
  }
  CHECK(!root.empty());
  env = {{"HOME", utf8(root)}, {"USERPROFILE", utf8(root)},
         {"XDG_CONFIG_HOME", utf8(root)}, {"GIT_CONFIG_GLOBAL", utf8(root / "global")},
         {"GIT_TERMINAL_PROMPT", "0"}, {"GIT_CEILING_DIRECTORIES", utf8(root.parent_path())}};
  for (auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_CONFIG",
                   "GIT_CONFIG_COUNT", "GIT_CONFIG_PARAMETERS", "GIT_CONFIG_NOSYSTEM",
                   "GIT_CONFIG_SYSTEM", "GIT_ASKPASS", "SSH_ASKPASS",
                   "GIT_AUTHOR_NAME", "GIT_AUTHOR_EMAIL", "GIT_COMMITTER_NAME",
                   "GIT_COMMITTER_EMAIL", "GIT_OBJECT_DIRECTORY", "GIT_COMMON_DIR"})
    env[key] = std::nullopt;
  env["GIT_EXEC_PATH"] = "";
}

Fixture::~Fixture() {
  std::error_code ec;
  fs::remove_all(root, ec);
  if (ec) std::cerr << "Cleanup failed for " << root << ": " << ec.message() << '\n';
}

Result Fixture::run(const fs::path& cwd, Args args, Options opts) {
  opts.env.insert(env.begin(), env.end());
  auto r = exec(std::move(args), cwd, std::move(opts)).get();
  constexpr std::size_t preview = 2048;
  std::cerr << "exit " << r.exit_code << "\nstdout: " << r.out.substr(0, preview)
            << "\nstderr: " << r.err.substr(0, preview) << '\n';
  return r;
}

Result Fixture::ok(const fs::path& cwd, Args args, Options opts) {
  auto r = run(cwd, std::move(args), std::move(opts));
  CHECK(r.exit_code == 0);
  return r;
}

fs::path Fixture::init(std::string name, std::string branch) {
  auto repo = root / detail::path(name);
  fs::create_directory(repo);
  Args args{"init"};
  if (!branch.empty()) args.insert(args.end(), {"-b", branch});
  ok(repo, args);
  ok(repo, {"config", "user.email", "some.user@email.com"});
  ok(repo, {"config", "user.name", "Some User"});
  return repo;
}

fs::path Fixture::with_remote(std::string name, const fs::path& remote) {
  if (fs::create_directory(remote)) ok(remote, {"init", "--bare"});
  auto repo = init(name);
  ok(repo, {"remote", "add", "origin", utf8(remote)});
  return repo;
}

void Fixture::commit(const fs::path& repo, std::string text, std::string message) {
  write_file(repo / "README.md", text);
  ok(repo, {"add", "."});
  ok(repo, {"commit", "-m", message});
}

void check_error(const Result& r, GitError expected) {
  CHECK(r.exit_code != 0);
  auto actual = parse_error(r.err);
  if (!actual) actual = parse_error(r.out);
  if (actual != expected)
    throw std::runtime_error("Expected " + std::string(error_name(expected)) +
                             ", got " + (actual ? std::string(error_name(*actual)) : "none"));
}

void check_version(const std::string& output) {
#ifdef _WIN32
  CHECK(output == "git version "s + windows_version + "\n");
#else
  CHECK(output == "git version "s + git_version + "\n");
#endif
}
}  // namespace tests
