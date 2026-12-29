#include "../helpers.hpp"

namespace tests {
TEST(spawn_version) {
  auto child = spawn({"--version"}, t.root, t.env);
  std::string output, errors;
  auto status = child.wait([&](std::string_view data) { output += data; },
                           [&](std::string_view data) { errors += data; });
  CHECK(status == 0 && errors.empty());
  check_version(output);
}

TEST(spawn_exit) {
  auto child = spawn({"status"}, t.root, t.env);
  std::string output, errors;
  CHECK(child.wait([&](auto data) { output += data; }, [&](auto data) { errors += data; }) == 128);
  CHECK(output.empty() && parse_error(errors) == GitError::NotAGitRepository);
}

TEST(large_diff) {
  constexpr std::size_t limit = 268435441;
  constexpr std::size_t second = 100000000;
  auto repo = t.init();
  std::ofstream file(repo / "file.txt", std::ios::binary);
  file.exceptions(std::ios::badbit | std::ios::failbit);
  auto append = [&](std::size_t count, char ch) {
    std::string block(mebibyte, ch);
    while (count) {
      auto n = std::min(count, block.size());
      file.write(block.data(), static_cast<std::streamsize>(n));
      count -= n;
    }
  };
  append(limit - second, 'a');
  append(second, 'b');
  file.close();

  auto child = spawn({"diff", "--no-index", "--patch-with-raw", "-z",
                      "--", "/dev/null", "file.txt"}, repo, t.env);
  // Keep draining after the consumer limit and verify the complete patch in order.
  constexpr std::string_view marker = "@@ -0,0 +1 @@\n+";
  constexpr std::string_view suffix = "\n\\ No newline at end of file\n";
  std::size_t received = 0, remaining_a = limit - second, remaining_b = second;
  std::string header, tail, errors;
  bool body = false;
  bool rejected = false;
  auto status = child.wait([&](std::string_view chunk) {
    if (!rejected && chunk.size() >= limit - received) rejected = true;
    received += chunk.size();
    if (!body) {
      header += chunk;
      CHECK(header.size() < mebibyte);
      const auto start = header.find(marker);
      if (start == header.npos) return;
      CHECK(header.find("+++ b/file.txt\n") < start);
      chunk = std::string_view(header).substr(start + marker.size());
      body = true;
    }
    auto consume = [&](std::size_t& remaining, char expected) {
      const auto n = std::min(remaining, chunk.size());
      CHECK(chunk.substr(0, n).find_first_not_of(expected) == chunk.npos);
      remaining -= n;
      chunk.remove_prefix(n);
    };
    consume(remaining_a, 'a');
    consume(remaining_b, 'b');
    tail += chunk;
    CHECK(tail.size() <= suffix.size());
  }, [&](auto chunk) { errors += chunk; });
  CHECK(status == 1 && errors.empty() && rejected);
  CHECK(body && remaining_a == 0 && remaining_b == 0 && tail == suffix);
}
}  // namespace tests
