#ifndef DUGITE_TESTS_HELPERS_HPP
#define DUGITE_TESTS_HELPERS_HPP

#include <dugite/dugite.hpp>
#include "../src/detail.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tests {
namespace fs = std::filesystem;
using namespace dugite;
using Args = std::vector<std::string>;
using namespace std::string_literals;

inline constexpr auto git_version = "2.56.1";
inline constexpr auto windows_version = "2.56.1.windows.1";
inline constexpr auto lfs_version = "3.8.1";
inline constexpr auto gcm_version = "2.9.1";

inline constexpr std::size_t mebibyte = 1024 * 1024;
struct Skip { std::string reason; };
struct Fixture;
using Case = void (*)(Fixture&);
std::map<std::string, Case>& registry();

#define TEST(name) \
  static void name(Fixture&); \
  static const auto registered_##name = registry().emplace(#name, &name); \
  static void name([[maybe_unused]] Fixture& t)

inline void check(bool ok, const char* file, int line, const char* expr) {
  if (!ok)
    throw std::runtime_error(std::string(file) + ":" + std::to_string(line) + " failed: " + expr);
}
#define CHECK(...) \
  ::tests::check(static_cast<bool>((__VA_ARGS__)), __FILE__, __LINE__, #__VA_ARGS__)

std::string utf8(const fs::path& path);
void write_file(const fs::path& path, std::string_view data);
std::string trim(std::string text);
// Shell command that waits. The bundled Windows Git has no sleep program.
std::string pause(int seconds);
inline constexpr int long_pause = 30;  // Outlasts any test that stops Git promptly.
void check_error(const Result& result, GitError expected);
void check_version(const std::string& output);
std::string challenge_clone(Fixture& t);

struct Fixture {
  fs::path root;
  Environment env;
  Fixture();
  ~Fixture();
  Fixture(const Fixture&) = delete;
  Fixture& operator=(const Fixture&) = delete;
  Fixture(Fixture&&) = delete;
  Fixture& operator=(Fixture&&) = delete;

  fs::path init(std::string name = "repo", std::string branch = "");
  fs::path with_remote(std::string name, const fs::path& remote);
  void commit(const fs::path& repo, std::string text, std::string message);
  Result run(const fs::path& cwd, Args args, Options opts = {});
  Result ok(const fs::path& cwd, Args args, Options opts = {});
  template<class Action>
  ExecError failure(Action action) {
    try { action(); } catch (const ExecError& e) { return e; }
    throw std::runtime_error("Expected ExecError");
  }
};
}  // namespace tests
#endif  // DUGITE_TESTS_HELPERS_HPP
