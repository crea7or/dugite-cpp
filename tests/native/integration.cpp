#include "../helpers.hpp"

namespace tests {
TEST(argument_roundtrip) {
  auto repo = t.init("folder å中 with spaces");
  for (std::string value : {"", "quoted \"value\" ends\\", "a & b | $HOME %PATH%", "日本語"}) {
    auto r = t.ok(repo, {"-c", "demo.value=" + value, "config", "--get", "demo.value"});
    CHECK(r.out == value + "\n");
  }
}

TEST(binary_output) {
  auto repo = t.init();
  auto data = "abc\0\xff\0xyz"s;
  write_file(repo / "sample.bin", data);
  auto id = trim(t.ok(repo, {"hash-object", "-w", "sample.bin"}).out);
  Options opts;
  opts.encoding = Encoding::buffer;
  CHECK(t.ok(repo, {"cat-file", "blob", id}, opts).out == data);
}

TEST(duplex_pipes) {
  // Git's shell alias supplies a child that fills both pipes before reading stdin.
  std::string block(mebibyte, 'x');
  write_file(t.root / "block", block);
  Options opts;
  opts.input = block;
  auto r = t.ok(t.root, {"-c", "alias.duplex=!cat block && cat block >&2 && cat", "duplex"}, opts);
  CHECK(r.out == block + block);
  CHECK(r.err == block);
}

TEST(spawn_early_close) {
  auto child = spawn({"--trololol"}, t.root, t.env);
  child.write(std::string(mebibyte, 'x'));
  child.close_input();
  std::string output, errors;
  CHECK(child.wait([&](auto data) { output += data; }, [&](auto data) { errors += data; }) == 129);
  CHECK(output.empty() && errors.starts_with("unknown option: --trololol\nusage: git "));
}

TEST(cancel_race) {
  constexpr int attempts = 20;
  for (int i = 0; i < attempts; ++i) {
    std::stop_source stop;
    Options opts;
    opts.env = t.env;
    opts.signal = stop.get_token();
    auto pending = exec({"--version"}, t.root, opts);
    stop.request_stop();
    try {
      auto result = pending.get();
      CHECK(result.exit_code == 0);
      check_version(result.out);
    } catch (const ExecError& e) {
      CHECK(e.code == "ABORT_ERR" && e.cause == ErrorCause::aborted);
    }
  }
}

TEST(concurrent_commands) {
  auto cwd = fs::current_path();
  auto a = t.init("one"), b = t.init("two");
  Options opts;
  opts.env = t.env;
  opts.env["GIT_AUTHOR_NAME"] = "First";
  opts.env["GIT_AUTHOR_DATE"] = "Wed, 05 Oct 2016 23:33:27 +0200";
  t.ok(a, {"config", "user.email", "one@example.org"});
  t.ok(b, {"config", "user.email", "two@example.org"});
  auto first = exec({"var", "GIT_AUTHOR_IDENT"}, a, opts);
  opts.env["GIT_AUTHOR_NAME"] = "Second";
  auto second = exec({"var", "GIT_AUTHOR_IDENT"}, b, opts);
  const auto one = first.get(), two = second.get();
  CHECK(one.exit_code == 0 && one.err.empty() && one.out == "First <one@example.org> 1475703207 +0200\n");
  CHECK(two.exit_code == 0 && two.err.empty() && two.out == "Second <two@example.org> 1475703207 +0200\n");
  CHECK(fs::current_path() == cwd);
}

TEST(external_execution) {
  auto dir = setup_environment().env["DUGITE_TEST_EXTERNAL_ROOT"];
  if (!dir || dir->empty())
    throw Skip{"Supply DUGITE_TEST_EXTERNAL_ROOT for a separate Git installation"};
  auto root = fs::absolute(detail::path(*dir));
  CHECK(!fs::equivalent(root, resolve_embedded_git_dir()));
  Options opts;
  opts.env["LOCAL_GIT_DIRECTORY"] = utf8(root);
  auto result = t.ok(t.root, {"--exec-path"}, opts);
  CHECK(fs::equivalent(detail::path(trim(result.out)), resolve_git_exec_path(root)));
  CHECK(t.ok(t.root, {"--version"}, opts).out.starts_with("git version "));
  auto env = setup_environment(opts.env, {}).env;
#ifndef _WIN32
  if (!fs::exists(root / "etc/gitconfig")) CHECK(!env.contains("GIT_CONFIG_SYSTEM"));
#endif
  auto repo = t.root / "external";
  fs::create_directory(repo);
  auto templates = t.root / "templates";
  fs::create_directories(templates / "hooks");
  write_file(templates / "description", "external template");
  auto hook = templates / "hooks/pre-commit";
  write_file(hook, "#!/bin/sh\necho external-hook >&2\n");
#ifndef _WIN32
  fs::permissions(hook, fs::perms::owner_exec, fs::perm_options::add);
#endif
  opts.env["GIT_TEMPLATE_DIR"] = utf8(templates);
  opts.env["GIT_CONFIG_SYSTEM"] = utf8(t.root / "system");
  write_file(t.root / "system", "[user]\n name = External\n email = external@example.org\n");
  t.ok(repo, {"init"}, opts);
  std::ifstream description(repo / ".git/description");
  std::string text;
  CHECK(std::getline(description, text) && text == "external template");
  CHECK(trim(t.ok(repo, {"config", "--system", "user.name"}, opts).out) == "External");
  CHECK(t.ok(repo, {"commit", "--allow-empty", "-m", "external"}, opts).err.find("external-hook") !=
        std::string::npos);
  opts.input = "protocol=https\nhost=example.invalid\n\n";
  auto credential =
      t.ok(repo,
           {"-c", "credential.helper=", "-c",
            "credential.helper=!f() { echo username=fixture; echo password=test; }; f",
            "credential", "fill"},
           opts);
  CHECK(credential.out == "protocol=https\nhost=example.invalid\nusername=fixture\npassword=test\n");
}
}  // namespace tests
