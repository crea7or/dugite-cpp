#include "detail.hpp"
#include <dugite/dugite.hpp>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#ifdef _WIN32
#include <cwchar>
#include <memory>
#include <windows.h>
#elif defined(__APPLE__)
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <cstdint>
#include <vector>
#else
#include <unistd.h>
#endif

namespace dugite {
namespace fs = std::filesystem;
namespace detail {
std::string utf8(const Path& p) {
  auto bytes = p.u8string();
  return {bytes.begin(), bytes.end()};
}
Path path(std::string_view str) {
  if (str.find('\0') != str.npos) throw std::invalid_argument("NUL in path");
  return Path(std::u8string(str.begin(), str.end()));
}
}  // namespace detail
using detail::path;
using detail::utf8;

namespace {
#ifdef _WIN32
constexpr auto host = "win32";
#elif defined(__APPLE__)
constexpr auto host = "darwin";
#elif defined(__ANDROID__)
constexpr auto host = "android";
#else
constexpr auto host = "linux";
#endif
#if defined(_M_ARM64) || defined(__aarch64__)
constexpr auto cpu = "arm64";
#elif defined(_WIN64) || defined(__x86_64__)
constexpr auto cpu = "x64";
#else
constexpr auto cpu = "ia32";
#endif

#ifdef _WIN32
constexpr std::size_t path_capacity = 32768;
#endif
Path executable() {
#ifdef _WIN32
  std::wstring buf(path_capacity, 0);
  auto n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
  if (!n || n >= buf.size()) throw std::runtime_error("Cannot locate application");
  return buf.substr(0, n);
#elif defined(__APPLE__)
  uint32_t n = 0;
  _NSGetExecutablePath(nullptr, &n);
  std::vector<char> buf(n);
  if (_NSGetExecutablePath(buf.data(), &n)) throw std::runtime_error("Cannot locate application");
  return fs::canonical(buf.data());
#else
  return fs::read_symlink("/proc/self/exe");
#endif
}

Environment inherited() {
  Environment env;
  auto add = [&](const std::string& entry) {
    auto i = entry.find('=');
    if (i != entry.npos && i) env[entry.substr(0, i)] = entry.substr(i + 1);
  };
#ifdef _WIN32
  std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> block(GetEnvironmentStringsW(),
                                                                     FreeEnvironmentStringsW);
  if (!block) throw std::runtime_error("Cannot read environment");
  // The owned Win32 block contains NUL-terminated strings followed by an empty string.
  for (auto p = block.get(); *p;
       p += std::wcslen(p) + 1)  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    add(utf8(p));
#elif defined(__APPLE__)
  // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic) POSIX null sentinel
  for (auto p = *_NSGetEnviron(); *p; ++p) add(*p);
#else
  // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic) POSIX null sentinel
  for (auto p = environ; *p; ++p) add(*p);
#endif
  return env;
}

Path env_path(const char* key) {
#ifdef _WIN32
  std::wstring value(path_capacity, 0);
  auto size =
      GetEnvironmentVariableW(path(key).c_str(), value.data(), static_cast<DWORD>(value.size()));
  if (size >= value.size()) throw std::length_error("Environment path too long");
  value.resize(size);
  return Path(std::move(value));
#else
  auto value = std::getenv(key);
  return value ? Path(value) : Path{};
#endif
}

Path helpers(const Path& root, std::string_view os, std::string_view arch, bool external) {
  if (os == "win32") {
    auto dir = arch == "x64" ? "ucrt64" : arch == "arm64" ? "clangarm64" : "mingw32";
    auto prefix = root / dir;
    if (external && arch == "x64" && !fs::exists(prefix) && fs::exists(root / "mingw64"))
      prefix = root / "mingw64";
    return prefix / "libexec/git-core";
  }
  if (external && !fs::exists(root / "libexec/git-core") && fs::exists(root / "lib/git-core"))
    return root / "lib/git-core";
  return root / "libexec/git-core";
}
}  // namespace

Path resolve_embedded_git_dir() {
  auto root = env_path("DUGITE_EMBEDDED_GIT");
  if (root.empty()) root = executable().parent_path().parent_path() / "git";
  Path unpacked;
  for (const auto& part : fs::absolute(root).lexically_normal())
    unpacked /= part == "app.asar" ? Path("app.asar.unpacked") : part;
  return unpacked;
}

Path resolve_git_dir(const std::optional<Path>& root) {
  auto p = root ? *root : env_path("LOCAL_GIT_DIRECTORY");
  return p.empty() ? resolve_embedded_git_dir() : fs::absolute(p).lexically_normal();
}

Path resolve_git_binary(const std::optional<Path>& root) {
  return resolve_git_dir(root) / (std::string_view(host) == "win32" ? "cmd/git.exe" : "bin/git");
}

Path resolve_git_exec_path(const std::optional<Path>& root,
                           const std::optional<Path>& override_path) {
  auto p = override_path ? *override_path : env_path("GIT_EXEC_PATH");
  if (!p.empty()) return fs::absolute(p).lexically_normal();
  auto local = root ? *root : env_path("LOCAL_GIT_DIRECTORY");
  return helpers(resolve_git_dir(local), host, cpu, !local.empty());
}

namespace {
struct Variables {
  bool win;
  Environment env;
  std::map<std::string, std::string> spelling;
  std::string key(std::string name) {
    if (!win) return name;
    auto upper = name;
    for (auto& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return spelling.emplace(upper, name).first->second;
  }

  void merge(const Environment& parent, const Environment& overrides) {
    for (auto source : {&parent, &overrides}) {
      for (auto& [name, value] : *source) {
        if (name.empty() || name.find_first_of("=\0", 0, 2) != name.npos ||
            (value && value->find('\0') != value->npos))
          throw std::invalid_argument("Invalid environment variable");
        if (value)
          env[key(name)] = value;
        else
          env.erase(key(name));
      }
    }
  }
  std::string get(const char* name) {
    auto it = env.find(key(name));
    return it == env.end() ? std::string{} : it->second.value();
  }
  // An undefined argument to an upstream path resolver defaults to the
  // parent's value. An explicit empty string instead selects the bundle.
  std::string discovery(const Environment& parent, const char* name) {
    if (!env.contains(key(name))) {
      auto inherited = parent.find(key(name));
      if (inherited != parent.end()) return inherited->second.value_or("");
    }
    return get(name);
  }

  void configure(std::string_view os, const Path& root, Path exec_path, bool embedded,
                 const Environment& parent) {
    if (win) {
      auto prefix = utf8(root) + "\\" + utf8(exec_path.parent_path().parent_path().filename());
      env[key("PATH")] = prefix + "\\bin;" + prefix + "\\usr\\bin;" + get("PATH");
    } else if (get("GIT_CONFIG_SYSTEM").empty()) {
      auto config = root / "etc/gitconfig";
      if (embedded || fs::exists(config))
        env["GIT_CONFIG_SYSTEM"] = utf8(config);
      else
        env.erase("GIT_CONFIG_SYSTEM");  // System Git knows its compiled-in default.
    }
    auto custom = discovery(parent, "GIT_EXEC_PATH");
    if (!custom.empty()) exec_path = fs::absolute(path(custom)).lexically_normal();
    env[key("GIT_EXEC_PATH")] = utf8(exec_path);
    if (os == "darwin" || os == "linux") {
      auto templates = root / "share/git-core/templates";
      if (embedded || (get("GIT_TEMPLATE_DIR").empty() && fs::is_directory(templates)))
        env["GIT_TEMPLATE_DIR"] = utf8(templates);
    }
    if (os == "linux") {
      env["PREFIX"] = utf8(root);
      if (embedded && get("GIT_SSL_CAINFO").empty())
        env["GIT_SSL_CAINFO"] = utf8(root / "ssl/cacert.pem");
    }
  }
};
}  // namespace
GitEnvironment detail::setup_for(std::string_view os, std::string_view arch,
                                 const Environment& overrides, const Environment& parent) {
  bool win = os == "win32";

  Variables vars{win, {}, {}};
  vars.merge(parent, overrides);
  auto local = vars.discovery(parent, "LOCAL_GIT_DIRECTORY");
  auto root = resolve_git_dir(path(local));
  vars.configure(os, root, helpers(root, os, arch, !local.empty()), local.empty(), parent);
  return {std::move(vars.env), root / (win ? "cmd/git.exe" : "bin/git")};
}

GitEnvironment setup_environment(const Environment& overrides, const Environment& parent) {
  return detail::setup_for(host, cpu, overrides, parent);
}

GitEnvironment setup_environment(const Environment& overrides) {
  return setup_environment(overrides, inherited());
}
}  // namespace dugite
