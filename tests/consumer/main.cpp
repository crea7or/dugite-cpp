#include <dugite/dugite.hpp>
#include <dugite/version.hpp>
#include <filesystem>
#include <span>
#include <string>
#include <type_traits>

#ifdef EXPECTED_VERSION
static_assert(dugite::version == EXPECTED_VERSION);
static_assert(dugite::version_major == EXPECTED_MAJOR);
static_assert(dugite::version_minor == EXPECTED_MINOR);
static_assert(dugite::version_patch == EXPECTED_PATCH);
#endif

static_assert(!std::is_copy_constructible_v<dugite::Process>);
static_assert(!std::is_copy_assignable_v<dugite::Process>);
static_assert(std::is_nothrow_move_constructible_v<dugite::Process>);
static_assert(std::is_nothrow_move_assignable_v<dugite::Process>);
static_assert(!std::is_copy_constructible_v<dugite::ProcessView>);
static_assert(!std::is_copy_assignable_v<dugite::ProcessView>);
static_assert(!std::is_move_constructible_v<dugite::ProcessView>);
static_assert(!std::is_move_assignable_v<dugite::ProcessView>);

int main(int argc, char** argv) {
  if (argc != 2) return 1;
  const auto expected = std::string(std::span(argv, 2).back()) + "\n";
  auto r = dugite::exec({"--version"}, std::filesystem::current_path()).get();
  return r.exit_code == 0 && r.out == expected && r.err.empty() ? 0 : 1;
}
