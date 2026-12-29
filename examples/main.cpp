#include <dugite/dugite.hpp>
#include <iostream>
#include <span>
#include <filesystem>
#include <string_view>

int main(int argc, char** argv) try {
  if (argc < 0) return 1;
  std::span<char*> words(argv, static_cast<std::size_t>(argc));
  auto cwd = std::filesystem::current_path();
  dugite::Arguments args{"status", "--short"};
  dugite::Options options;
  options.on_stderr = [](std::string_view bytes) { std::cerr << bytes << std::flush; };
  options.process_callback = [](dugite::ProcessView& child) {
    std::clog << "Git PID " << child.id() << '\n';
  };
  const std::string_view action = words.size() == 3 ? words.subspan(1).front() : "";
  if (action == "--clone") {
    args = {"clone", "--progress", "--", words.back()};
  } else if (action == "--commit") {
    args = {"commit", "-F", "-"};
    options.input = words.back();
  }
  auto result = dugite::exec(args, cwd, options).get();
  if (auto error = dugite::parse_error(result.err)) std::cerr << dugite::error_name(*error) << '\n';
  std::cout << result.out;
  return result.exit_code;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
