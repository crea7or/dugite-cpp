#ifndef DUGITE_DETAIL_HPP
#define DUGITE_DETAIL_HPP
#include <dugite/dugite.hpp>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace dugite::detail {
struct Pattern {
  GitError error;
  const char* expression;
};
std::span<const Pattern> error_patterns();
std::vector<std::string> captures(GitError, std::string_view);
GitEnvironment setup_for(std::string_view os, std::string_view arch, const Environment& overrides,
                         const Environment& parent);
std::string encode(std::string_view data, Encoding encoding, bool input);
// Returns the buffer itself when no conversion is needed.
std::string transcode(std::string data, Encoding encoding, bool input);
std::size_t utf16_pending(std::size_t pending, std::string_view chunk);
std::string limited_output(std::string_view data, Encoding encoding, std::size_t limit,
                           std::size_t previous = 0, std::optional<std::size_t> pending = {});
std::string utf8(const Path&);
Path path(std::string_view);
}  // namespace dugite::detail
#endif  // DUGITE_DETAIL_HPP
