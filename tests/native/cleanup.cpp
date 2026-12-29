#include "../helpers.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#endif

namespace tests {
#ifndef _WIN32
TEST(posix_descriptor_limit) {
  auto config = setup_environment(t.env);
  rlimit limit{};
  CHECK(getrlimit(RLIMIT_NOFILE, &limit) == 0);
  auto original = limit;
  limit.rlim_cur = 4;
  CHECK(setrlimit(RLIMIT_NOFILE, &limit) == 0);
  try {
    auto e = t.failure([&] { spawn({"--version"}, t.root, t.env); });
    CHECK(e.code == "EMFILE" && e.native_code == EMFILE);
  } catch (...) {
    setrlimit(RLIMIT_NOFILE, &original);
    throw;
  }
  CHECK(setrlimit(RLIMIT_NOFILE, &original) == 0);
}
#endif
static unsigned long open_resources() {
#ifdef _WIN32
  DWORD handles = 0;
  CHECK(GetProcessHandleCount(GetCurrentProcess(), &handles));
  return handles;
#else
  unsigned long count = 0;
  constexpr int descriptor_limit = 4096;
  for (int fd = 0; fd < descriptor_limit; ++fd)
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg) F_GETFD has no third argument.
    if (fcntl(fd, F_GETFD) != -1) ++count;
  return count;
#endif
}

TEST(process_cleanup) {
  auto cycle = [&] {
    auto dir = t.root / "child";
    fs::create_directory(dir);
    {
      auto child = spawn({"--version"}, dir, t.env);
      CHECK(child.wait() == 0);
    }
    CHECK(fs::remove(dir));
  };
  cycle();
  auto before = open_resources();
  constexpr int cycles = 32;
  for (int i = 0; i < cycles; ++i) cycle();
  CHECK(open_resources() <= before);
#ifndef _WIN32
  CHECK(waitpid(-1, nullptr, WNOHANG) == -1 && errno == ECHILD);
#endif
}

TEST(completed_process_resources) {
  auto warmup = spawn({"--version"}, t.root, t.env);
  CHECK(warmup.wait() == 0);
  const auto before = open_resources();
  std::vector<Process> completed;
  for (int i = 0; i < 4; ++i) {
    auto& child = completed.emplace_back(spawn({"--version"}, t.root, t.env));
    const auto pid = child.id();
    CHECK(child.wait() == 0);
    CHECK(child.valid() && child.id() == pid && !child.terminate());
  }
  CHECK(open_resources() <= before);
}
}  // namespace tests
