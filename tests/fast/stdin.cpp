#include "../helpers.hpp"

namespace tests {
TEST(stdin_large) {
  Options opts;
  constexpr std::size_t payload_mib = 10;
  opts.input = std::string(payload_mib * mebibyte, '\0');
  opts.stdin_encoding = Encoding::buffer;
  CHECK(t.ok(t.root, {"hash-object", "--stdin"}, opts).out ==
        "6c5d4031e03408e34ae476c5053ee497a91ac37b\n");
}

TEST(stdin_string) {
  Options opts;
  opts.input = "foo bar";
  CHECK(t.ok(t.root, {"hash-object", "--stdin"}, opts).out ==
        "96c906756d7b91c45322617c9295e4a80d52d1c5\n");
}

TEST(stdin_encoding) {
  Options opts;
  opts.input = "åäö";
  opts.stdin_encoding = Encoding::utf8;
  CHECK(t.ok(t.root, {"hash-object", "--stdin"}, opts).out ==
        "3889b04ced1aef334c8caaa923559abba286394e\n");
  opts.stdin_encoding = Encoding::ascii;
  CHECK(t.ok(t.root, {"hash-object", "--stdin"}, opts).out ==
        "652b06b434a5750d876f9eb55c07c0f1fab93464\n");
}

TEST(stdin_default) {
  Options opts;
  opts.input = "åäö";
  CHECK(t.ok(t.root, {"hash-object", "--stdin"}, opts).out ==
        "3889b04ced1aef334c8caaa923559abba286394e\n");
}
}  // namespace tests
