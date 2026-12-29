#include "detail.hpp"
#include <dugite/dugite.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <optional>
#include <regex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dugite {
namespace {
constexpr auto names = std::to_array<std::string_view>({
    "BadConfigValue",
    "SSHKeyAuditUnverified",
    "SSHAuthenticationFailed",
    "SSHPermissionDenied",
    "HTTPSAuthenticationFailed",
    "RemoteDisconnection",
    "HostDown",
    "RebaseConflicts",
    "MergeConflicts",
    "HTTPSRepositoryNotFound",
    "SSHRepositoryNotFound",
    "PushNotFastForward",
    "BranchDeletionFailed",
    "DefaultBranchDeletionFailed",
    "RevertConflicts",
    "EmptyRebasePatch",
    "NoMatchingRemoteBranch",
    "NoExistingRemoteBranch",
    "NothingToCommit",
    "NoSubmoduleMapping",
    "SubmoduleRepositoryDoesNotExist",
    "InvalidSubmoduleSHA",
    "LocalPermissionDenied",
    "InvalidMerge",
    "InvalidRebase",
    "NonFastForwardMergeIntoEmptyHead",
    "PatchDoesNotApply",
    "BranchAlreadyExists",
    "BadRevision",
    "NotAGitRepository",
    "CannotMergeUnrelatedHistories",
    "LFSAttributeDoesNotMatch",
    "BranchRenameFailed",
    "PathDoesNotExist",
    "InvalidObjectName",
    "OutsideRepository",
    "LockFileAlreadyExists",
    "NoMergeToAbort",
    "LocalChangesOverwritten",
    "UnresolvedConflicts",
    "GPGFailedToSignData",
    "ConflictModifyDeletedInBranch",
    "PushWithFileSizeExceedingLimit",
    "HexBranchNameRejected",
    "ForcePushRejected",
    "InvalidRefLength",
    "ProtectedBranchRequiresReview",
    "ProtectedBranchForcePush",
    "ProtectedBranchDeleteRejected",
    "ProtectedBranchRequiredStatus",
    "PushWithPrivateEmail",
    "ConfigLockFileAlreadyExists",
    "RemoteAlreadyExists",
    "TagAlreadyExists",
    "MergeWithLocalChanges",
    "RebaseWithLocalChanges",
    "MergeCommitNoMainlineOption",
    "UnsafeDirectory",
    "PathExistsButNotInRef",
    "PushWithSecretDetected",
});
constexpr std::size_t category_count = 60;
static_assert(names.size() == category_count);
static_assert(std::size(names) == static_cast<unsigned>(GitError::Count));
constexpr auto patterns = std::to_array<detail::Pattern>({
    {GitError::BadConfigValue, "fatal: bad (?:numeric|boolean) config value '(.+)' for '(.+)'"},
    {GitError::SSHKeyAuditUnverified,
     "ERROR: ([\\s\\S]+?)\\n+\\[EPOLICYKEYAGE\\]\\n+fatal: Could not read from remote repository."},
    {GitError::HTTPSAuthenticationFailed, "fatal: Authentication failed for 'https?://"},
    {GitError::SSHAuthenticationFailed, "fatal: Authentication failed"},
    {GitError::SSHPermissionDenied, "fatal: Could not read from remote repository."},
    {GitError::HTTPSAuthenticationFailed, "The requested URL returned error: 403"},
    {GitError::RemoteDisconnection, "fatal: [Tt]he remote end hung up unexpectedly"},
    {GitError::HostDown, "fatal: unable to access '(.+)': Failed to connect to (.+): Host is down"},
    {GitError::HostDown, "fatal: unable to access '(.+)': Could not resolve host: (.+)"},
    {GitError::RebaseConflicts, "Resolve all conflicts manually, mark them as resolved with"},
    {GitError::MergeConflicts,
     "(Merge conflict|Automatic merge failed; fix conflicts and then commit the result)"},
    {GitError::HTTPSRepositoryNotFound, "fatal: repository '(.+)' not found"},
    {GitError::SSHRepositoryNotFound, "ERROR: Repository not found"},
    {GitError::PushNotFastForward,
     "\\((non-fast-forward|fetch first)\\)\nerror: failed to push some refs to '.*'"},
    {GitError::BranchDeletionFailed, "error: unable to delete '(.+)': remote ref does not exist"},
    {GitError::DefaultBranchDeletionFailed,
     "\\[remote rejected\\] (.+) \\(deletion of the current branch prohibited\\)"},
    // The hints after this line vary by Git version and advice.mergeConflict.
    {GitError::RevertConflicts, "error: could not revert .+"},
    {GitError::EmptyRebasePatch,
     "Applying: .*\nNo changes - did you forget to use 'git add'\\?\nIf there is nothing left to "
     "stage, chances are that something else\n.*"},
    {GitError::NoMatchingRemoteBranch,
     "There are no candidates for (rebasing|merging) among the refs that you just "
     "fetched.\nGenerally this means that you provided a wildcard refspec which had no\nmatches on "
     "the remote end."},
    {GitError::NoExistingRemoteBranch,
     "Your configuration specifies to merge with the ref '(.+)'\nfrom the remote, but no such ref "
     "was fetched."},
    {GitError::NothingToCommit, "nothing to commit"},
    {GitError::NoSubmoduleMapping, "[Nn]o submodule mapping found in .gitmodules for path '(.+)'"},
    {GitError::SubmoduleRepositoryDoesNotExist,
     "fatal: repository '(.+)' does not exist\nfatal: clone of '.+' into submodule path '(.+)' "
     "failed"},
    {GitError::InvalidSubmoduleSHA,
     "Fetched in submodule path '(.+)', but it did not contain (.+). Direct fetching of that "
     "commit failed."},
    {GitError::LocalPermissionDenied,
     "fatal: could not create work tree dir '(.+)'.*: Permission denied"},
    {GitError::InvalidMerge, "merge: (.+) - not something we can merge"},
    {GitError::InvalidRebase, "invalid upstream (.+)"},
    {GitError::NonFastForwardMergeIntoEmptyHead,
     "fatal: Non-fast-forward commit does not make sense into an empty head"},
    {GitError::PatchDoesNotApply,
     "error: (.+): (patch does not apply|already exists in working directory)"},
    {GitError::BranchAlreadyExists, "fatal: [Aa] branch named '(.+)' already exists.?"},
    {GitError::BadRevision, "fatal: bad revision '(.*)'"},
    {GitError::NotAGitRepository,
     "fatal: [Nn]ot a git repository \\(or any of the parent directories\\): (.*)"},
    {GitError::CannotMergeUnrelatedHistories, "fatal: refusing to merge unrelated histories"},
    {GitError::LFSAttributeDoesNotMatch, "[Tt]he .+ attribute should be .+ but is .+"},
    {GitError::BranchRenameFailed, "fatal: [Bb]ranch rename failed|fatal: no branch named '(.+)'"},
    {GitError::PathDoesNotExist, "fatal: path '(.+)' does not exist .+"},
    {GitError::InvalidObjectName, "fatal: invalid object name '(.+)'."},
    {GitError::OutsideRepository, "fatal: .+: '(.+)' is outside repository"},
    {GitError::LockFileAlreadyExists,
     "Another git process seems to be running in this repository|"
     "Unable to create '(.+)\\.lock': File exists"},
    {GitError::NoMergeToAbort, "fatal: There is no merge to abort"},
    {GitError::LocalChangesOverwritten,
     "error: (?:Your local changes to the following|The following untracked working tree) files "
     "would be overwritten by checkout:"},
    {GitError::UnresolvedConflicts,
     "You must edit all merge conflicts and then\nmark them as resolved using git add|fatal: "
     "Exiting because of an unresolved conflict"},
    {GitError::GPGFailedToSignData, "error: gpg failed to sign the data"},
    {GitError::ConflictModifyDeletedInBranch,
     "CONFLICT \\(modify/delete\\): (.+) deleted in (.+) and modified in (.+)"},
    {GitError::PushWithFileSizeExceedingLimit, "error: GH001: "},
    {GitError::HexBranchNameRejected, "error: GH002: "},
    {GitError::ForcePushRejected, "error: GH003: Sorry, force-pushing to (.+) is not allowed."},
    {GitError::InvalidRefLength,
     "error: GH005: Sorry, refs longer than (.+) bytes are not allowed"},
    {GitError::ProtectedBranchRequiresReview,
     "error: GH006: Protected branch update failed for (.+)\nremote: error: At least one approved "
     "review is required"},
    {GitError::ProtectedBranchForcePush,
     "error: GH006: Protected branch update failed for (.+)\nremote: error: Cannot force-push to a "
     "protected branch"},
    {GitError::ProtectedBranchDeleteRejected,
     "error: GH006: Protected branch update failed for (.+)\nremote: error: Cannot delete a "
     "protected branch"},
    {GitError::ProtectedBranchRequiredStatus,
     "error: GH006: Protected branch update failed for (.+).\nremote: error: Required status check "
     "\"(.+)\" is expected"},
    {GitError::PushWithPrivateEmail,
     "error: GH007: Your push would publish a private email address."},
    {GitError::ConfigLockFileAlreadyExists, "error: could not lock config file (.+): File exists"},
    {GitError::RemoteAlreadyExists, "error: remote (.+) already exists."},
    {GitError::TagAlreadyExists, "fatal: tag '(.+)' already exists"},
    {GitError::MergeWithLocalChanges,
     "error: Your local changes to the following files would be overwritten by merge:\n"},
    {GitError::RebaseWithLocalChanges,
     "error: cannot (pull with rebase|rebase): You have unstaged changes\\.\n\\s*error: [Pp]lease "
     "commit or stash them\\."},
    {GitError::MergeCommitNoMainlineOption,
     "error: commit (.+) is a merge but no -m option was given"},
    {GitError::UnsafeDirectory, "fatal: detected dubious ownership in repository at (.+)"},
    {GitError::PathExistsButNotInRef, "fatal: path '(.+)' exists on disk, but not in '(.+)'"},
    {GitError::PushWithSecretDetected,
     "GITHUB PUSH PROTECTION[.\\s\\S]+Push cannot contain secrets"},
});
// Only the fixed fragments of a diagnostic go through std::regex. In particular
// libstdc++ can recurse once per byte for .+ and .* on large Git messages.
constexpr std::size_t pattern_count = 62;
static_assert(patterns.size() == pattern_count);
struct Fragment {
  std::regex expression;
  std::size_t minimum;
  bool whitespace;
  std::size_t width;
};

struct Rule {
  // Every match contains this text, so its absence skips the regex search.
  std::string needle;
  bool literal = false;  // The needle is the whole rule.
  std::vector<Fragment> parts;
};

// Split a top-level A|B or (A|B). MSVC's std::regex takes quadratic time to
// reject long text against such an alternation.
std::vector<std::string> alternatives(std::string_view expression) {
  if (expression.starts_with('(') && expression.find(')') == expression.size() - 1)
    expression = expression.substr(1, expression.size() - 2);
  std::vector<std::string> result(1);
  int depth = 0;
  bool escaped = false;
  for (char c : expression) {
    if (!escaped && c == '|' && !depth) {
      result.emplace_back();
      continue;
    }
    if (!escaped && c == '(') ++depth;
    if (!escaped && c == ')') --depth;
    escaped = !escaped && c == '\\';
    result.back() += c;
  }
  return result;
}

// Longest run of ordinary characters outside groups and classes.
std::string required_text(std::string_view expression, bool& literal) {
  std::string longest;
  std::string run;
  auto flush = [&] {
    if (run.size() > longest.size()) longest = run;
    run.clear();
  };
  literal = true;
  char closing = 0;
  bool escaped = false;
  for (char c : expression) {
    if (escaped) {
      escaped = false;
      if (!closing) run += c;
    } else if (c == '\\') {
      escaped = true;
    } else if (closing) {
      if (c == closing) closing = 0;
    } else if (c == '(' || c == '[' || c == '.' || c == '?') {
      if (c == '?' && !run.empty()) run.pop_back();
      flush();
      literal = false;
      if (c == '(') closing = ')';
      if (c == '[') closing = ']';
    } else {
      run += c;
    }
  }
  flush();
  return longest;
}

Rule compile(std::string remaining) {
  static const std::regex variable(R"(\(\.[+*]\)|\.[+*]|\\s\*)");
  std::smatch m;
  Rule rule;
  std::size_t minimum = 0;
  bool whitespace = false;
  bool literal = false;
  auto add = [&](const std::string& part) {
    auto text = required_text(part, literal);
    if (text.size() > rule.needle.size()) rule.needle = std::move(text);
    rule.parts.push_back({std::regex(part), minimum, whitespace, part.size()});
  };
  while (std::regex_search(remaining, m, variable)) {
    add(m.prefix().str());
    minimum = m.str().find('+') != std::string::npos;
    whitespace = m.str() == "\\s*";
    remaining = m.suffix().str();
  }
  add(remaining);
  rule.literal = literal && rule.parts.size() == 1;
  return rule;
}

bool match(const Rule& rule, std::string_view text) {
  if (text.find(rule.needle) == text.npos) return false;
  if (rule.literal) return true;
  const auto& parts = rule.parts;
  std::match_results<std::string_view::const_iterator> m;
  while (!text.empty() && std::regex_search(text.begin(), text.end(), m, parts.front().expression)) {
    text.remove_prefix(m.position());
    auto tail = text.substr(m.length());
    if (parts.size() == 1) return true;
    // Each wildcard is confined to one line. The earliest matching separator
    // leaves the most space for subsequent fragments.
    bool found = true;
    for (std::size_t i = 1; i < parts.size(); ++i) {
      const auto& part = parts.at(i);
      if (part.whitespace) {
        while (!tail.empty() && std::isspace(static_cast<unsigned char>(tail.front())))
          tail.remove_prefix(1);
      }
      auto end = tail.find_first_of("\r\n");
      // A separator can span lines, but the wildcard before it cannot.
      auto range = end == tail.npos
                       ? tail.size()
                       : std::min(tail.size(), end + std::min(part.width, tail.size() - end));
      auto window = tail.substr(std::min(tail.size(), part.minimum),
                                range >= part.minimum ? range - part.minimum : 0);
      if (range < part.minimum || end < part.minimum ||
          !std::regex_search(window.begin(), window.end(), m, part.expression) ||
          (part.whitespace && m.position() != 0) ||
          (end != tail.npos && part.minimum + static_cast<std::size_t>(m.position()) > end)) {
        found = false;
        break;
      }
      tail.remove_prefix(part.minimum + static_cast<std::size_t>(m.position()) +
                         static_cast<std::size_t>(m.length()));
    }
    if (found) return true;
    auto next = text.find_first_of("\r\n");
    if (next == text.npos) break;
    text.remove_prefix(next + 1);
  }
  return false;
}

bool match(std::size_t index, std::string_view text) {
  static const auto rules = [] {
    std::vector<std::vector<Rule>> result;
    result.reserve(patterns.size());
    for (const auto& pattern : patterns) {
      auto& group = result.emplace_back();
      if (pattern.error == GitError::SSHKeyAuditUnverified ||
          pattern.error == GitError::PushWithSecretDetected)
        continue;  // handled by parse_error
      for (auto& expression : alternatives(pattern.expression))
        group.push_back(compile(std::move(expression)));
    }
    return result;
  }();
  return std::ranges::any_of(rules.at(index), [&](const Rule& rule) { return match(rule, text); });
}
}  // namespace

std::span<const detail::Pattern> detail::error_patterns() { return patterns; }

std::string_view error_name(GitError error) {
  auto i = static_cast<std::size_t>(error);
  return i < std::size(names) ? names.at(i) : "Unknown";
}

std::optional<GitError> parse_error(std::string_view text) {
  for (std::size_t i = 0; i < std::size(patterns); ++i) {
    // Avoid recursive regex matching across arbitrarily large remote messages.
    auto error = patterns.at(i).error;
    if (error == GitError::PushWithSecretDetected) {
      constexpr std::string_view prefix = "GITHUB PUSH PROTECTION";
      auto start = text.find(prefix);
      if (start != text.npos && start + prefix.size() < text.size() &&
          text.find("Push cannot contain secrets", start + prefix.size() + 1) != text.npos)
        return error;
      continue;
    }
    if (error == GitError::SSHKeyAuditUnverified) {
      constexpr std::string_view marker = "\n[EPOLICYKEYAGE]\n";
      constexpr std::string_view prefix = "ERROR: ";
      auto start = text.find(prefix);
      if (start == text.npos || text.size() - start <= prefix.size()) continue;
      auto pos = text.find(marker, start + prefix.size() + 1);
      while (pos != text.npos) {
        auto rest = text.substr(pos + marker.size());
        while (rest.starts_with('\n')) rest.remove_prefix(1);
        constexpr std::string_view message = "fatal: Could not read from remote repository";
        if (rest.starts_with(message) && rest.size() > message.size() &&
            rest.at(message.size()) != '\r' && rest.at(message.size()) != '\n')
          return error;
        pos = text.find(marker, pos + 1);
      }
      continue;
    }
    if (match(i, text)) return error;
  }
  return {};
}

std::vector<std::string> detail::captures(GitError error, std::string_view text) {
  // Both exported captures are greedy within a single diagnostic line.
  constexpr std::string_view unsafe = "fatal: detected dubious ownership in repository at ";
  constexpr std::string_view boolean = "fatal: bad boolean config value '";
  constexpr std::string_view numeric = "fatal: bad numeric config value '";
  while (!text.empty()) {
    auto end = text.find_first_of("\r\n");
    auto line = text.substr(0, end);
    if (error == GitError::UnsafeDirectory) {
      auto pos = line.find(unsafe);
      if (pos != line.npos && pos + unsafe.size() < line.size())
        return {std::string(line.substr(pos + unsafe.size()))};
    } else if (error == GitError::BadConfigValue) {
      auto pos = std::min(line.find(boolean), line.find(numeric));
      if (pos != line.npos) {
        line.remove_prefix(pos + boolean.size());
        auto last = line.rfind('\'');
        constexpr std::string_view sep = "' for '";
        if (last != line.npos && last > sep.size() + 1) {
          auto split = line.rfind(sep, last - sep.size() - 1);
          if (split != line.npos && split > 0)
            return {std::string(line.substr(0, split)),
                    std::string(line.substr(split + sep.size(), last - split - sep.size()))};
        }
      }
    }
    if (end == text.npos) break;
    text.remove_prefix(end + 1);
  }
  return {};
}

std::optional<ConfigValue> parse_bad_config_value_error_info(std::string_view text) {
  auto m = detail::captures(GitError::BadConfigValue, text);
  if (m.size() < 2 || m.at(0).empty() || m.at(1).empty()) return {};
  return ConfigValue{m.at(1), m.at(0)};
}
}  // namespace dugite
