#include "../helpers.hpp"

namespace tests {
TEST(truncate_stdout) {
  Options opts;
  opts.max_buffer = 3;
  auto e = t.failure([&] { t.run(t.root, {"-v"}, opts); });
  CHECK(e.code == "ERR_CHILD_PROCESS_STDIO_MAXBUFFER");
  CHECK(e.cause == ErrorCause::range && e.out == "git" && e.err.empty());
}
}  // namespace tests
