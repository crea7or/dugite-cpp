#include "helpers.hpp"
#include <span>

namespace tests {
std::map<std::string, Case>& registry() {
  static std::map<std::string, Case> cases;
  return cases;
}
}  // namespace tests

int main(int argc, char** argv) {
  try {
    CHECK(argc == 2);
    std::span<char*> words(argv, static_cast<std::size_t>(argc));
    tests::Fixture fixture;
    tests::registry().at(words.back())(fixture);
    return 0;
  } catch (const tests::Skip& skip) {
    std::cout << skip.reason << '\n';
    constexpr int skipped = 77;
    return skipped;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
