#include "../helpers.hpp"
#include <chrono>

namespace tests {
TEST(encoding_roundtrip) {
  const auto text = "ºåö"s;
  CHECK(detail::encode(text, Encoding::utf8, true) == text);
  CHECK(detail::encode(text, Encoding::utf8, false) == text);
  CHECK(detail::encode(text, Encoding::latin1, true) == "\xba\xe5\xf6");
  CHECK(detail::encode("\xba\xe5\xf6", Encoding::latin1, false) == text);
  CHECK(detail::encode(text, Encoding::utf16le, true) == "\xba\0\xe5\0\xf6\0"s);
  CHECK(detail::encode("\xba\0\xe5\0\xf6\0"s, Encoding::utf16le, false) == text);
  CHECK(detail::encode("😀", Encoding::utf16le, true) == "\x3d\xd8\x00\xde"s);
  CHECK(detail::encode("\xff", Encoding::ascii, false) == "\x7f");
  CHECK(detail::encode("\x80", Encoding::utf8, false) == "�");
  auto bytes = "\0\xff\xfe\xfb"s;
  CHECK(detail::encode(bytes, Encoding::hex, false) == "00fffefb");
  CHECK(detail::encode("00Fffefb", Encoding::hex, true) == bytes);
  CHECK(detail::encode(bytes, Encoding::base64, false) == "AP/++w==");
  CHECK(detail::encode("AP_--w", Encoding::base64url, true) == bytes);
  CHECK(detail::encode(bytes, Encoding::base64url, false) == "AP_--w");
}

TEST(callback_input) {
  Options opts;
  opts.process_callback = [](auto& process) {
    CHECK(process.id() != 0);
    process.write("foo ");
    process.write("bar");
    process.close_input();
  };
  CHECK(t.ok(t.root, {"hash-object", "--stdin"}, opts).out ==
        "96c906756d7b91c45322617c9295e4a80d52d1c5\n");
}

TEST(delayed_cancel) {
  using namespace std::chrono_literals;
  std::stop_source stop;
  Options opts;
  opts.env = t.env;
  opts.signal = stop.get_token();
  std::promise<void> launched;
  opts.on_spawn = [&] { launched.set_value(); };
  auto result = exec({"hash-object", "--stdin"}, t.root, opts);
  CHECK(launched.get_future().wait_for(10s) == std::future_status::ready);
  CHECK(result.wait_for(300ms) == std::future_status::timeout);
  stop.request_stop();
  auto e = t.failure([&] { result.get(); });
  CHECK(e.code == "ABORT_ERR" && e.cause == ErrorCause::aborted);
  CHECK(e.killed);
}

TEST(stderr_limit) {
  Options opts;
  opts.max_buffer = 3;
  auto e = t.failure([&] { t.run(t.root, {"show", "HEAD"}, opts); });
  CHECK(e.code == "ERR_CHILD_PROCESS_STDIO_MAXBUFFER");
  CHECK(e.cause == ErrorCause::range && e.err == "fat" && e.out.empty());
}

TEST(empty_input) {
  Options opts;
  opts.input = "";
  CHECK(t.ok(t.root, {"hash-object", "--stdin"}, opts).out ==
        "e69de29bb2d1d6434b8b29ae775ad8c2e48c5391\n");
}

TEST(parser_order) {
  constexpr std::size_t remote_length = 50000;
  auto remote = std::string(remote_length, 'x');
  CHECK(parse_error("ERROR: " + remote + "\n[EPOLICYKEYAGE]\n\nfatal: Could not read from remote repository.") ==
        GitError::SSHKeyAuditUnverified);
  CHECK(parse_error("GITHUB PUSH PROTECTION" + remote + "Push cannot contain secrets") ==
        GitError::PushWithSecretDetected);
  CHECK(!parse_error("unknown diagnostic"));
  CHECK(!parse_bad_config_value_error_info("fatal: bad boolean config value '' for 'x'"));
  CHECK(parse_error("fatal: Authentication failed for 'https://example.invalid'") ==
        GitError::HTTPSAuthenticationFailed);
  CHECK(detail::error_patterns().size() == 62);
}
}  // namespace tests
