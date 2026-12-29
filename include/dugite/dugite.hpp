#ifndef DUGITE_DUGITE_HPP
#define DUGITE_DUGITE_HPP

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace dugite {
using Path = std::filesystem::path;
using Environment = std::map<std::string, std::optional<std::string>>;
using Arguments = std::vector<std::string>;
using Sink = std::function<void(std::string_view)>;

struct GitEnvironment {
  Environment env;
  Path git_location;
};
Path resolve_embedded_git_dir();
Path resolve_git_dir(const std::optional<Path>& root = {});
Path resolve_git_binary(const std::optional<Path>& root = {});
Path resolve_git_exec_path(const std::optional<Path>& root = {},
                           const std::optional<Path>& override_path = {});
GitEnvironment setup_environment(const Environment& overrides = {});
GitEnvironment setup_environment(const Environment& overrides, const Environment& parent);

enum class GitError {
  BadConfigValue,
  SSHKeyAuditUnverified,
  SSHAuthenticationFailed,
  SSHPermissionDenied,
  HTTPSAuthenticationFailed,
  RemoteDisconnection,
  HostDown,
  RebaseConflicts,
  MergeConflicts,
  HTTPSRepositoryNotFound,
  SSHRepositoryNotFound,
  PushNotFastForward,
  BranchDeletionFailed,
  DefaultBranchDeletionFailed,
  RevertConflicts,
  EmptyRebasePatch,
  NoMatchingRemoteBranch,
  NoExistingRemoteBranch,
  NothingToCommit,
  NoSubmoduleMapping,
  SubmoduleRepositoryDoesNotExist,
  InvalidSubmoduleSHA,
  LocalPermissionDenied,
  InvalidMerge,
  InvalidRebase,
  NonFastForwardMergeIntoEmptyHead,
  PatchDoesNotApply,
  BranchAlreadyExists,
  BadRevision,
  NotAGitRepository,
  CannotMergeUnrelatedHistories,
  LFSAttributeDoesNotMatch,
  BranchRenameFailed,
  PathDoesNotExist,
  InvalidObjectName,
  OutsideRepository,
  LockFileAlreadyExists,
  NoMergeToAbort,
  LocalChangesOverwritten,
  UnresolvedConflicts,
  GPGFailedToSignData,
  ConflictModifyDeletedInBranch,
  PushWithFileSizeExceedingLimit,
  HexBranchNameRejected,
  ForcePushRejected,
  InvalidRefLength,
  ProtectedBranchRequiresReview,
  ProtectedBranchForcePush,
  ProtectedBranchDeleteRejected,
  ProtectedBranchRequiredStatus,
  PushWithPrivateEmail,
  ConfigLockFileAlreadyExists,
  RemoteAlreadyExists,
  TagAlreadyExists,
  MergeWithLocalChanges,
  RebaseWithLocalChanges,
  MergeCommitNoMainlineOption,
  UnsafeDirectory,
  PathExistsButNotInRef,
  PushWithSecretDetected,
  Count
};
struct ConfigValue {
  std::string key, value;
};
std::string_view error_name(GitError error);
std::optional<GitError> parse_error(std::string_view text);
std::optional<ConfigValue> parse_bad_config_value_error_info(std::string_view text);

enum class ErrorCause { system, range, aborted, signal };
struct ExecError : std::runtime_error {
  std::string code, out, err, signal;
  ErrorCause cause;
  bool killed = false;
  std::int64_t native_code = 0;
  ExecError(std::string code, const std::string& message, ErrorCause cause = ErrorCause::system,
            std::int64_t native_code = 0);
};

struct Result {
  int exit_code = 0;
  std::string out, err;
};
inline constexpr std::size_t default_input_capacity = 1024 * 1024;
// Byte representation of input and captured output. Text is UTF-8 in memory.
enum class Encoding { utf8, buffer, utf16le, ascii, latin1, hex, base64, base64url };
// Signals common to every platform. On POSIX, name any other standard signal
// by its native number, such as Signal{SIGHUP}.
enum class Signal : int { interrupt = 2, quit = 3, kill = 9, terminate = 15 };
// Whether Git can prompt on the application's controlling terminal (POSIX only).
// With none, Git runs in its own session and a terminal prompt fails at once.
// With inherit, Git shares the application's process group, so termination
// signals only Git itself and not its descendants.
enum class TerminalAccess { none, inherit };
enum class WriteStatus { writable, would_block, closed, cancelled };
struct WriteResult {
  WriteStatus status = WriteStatus::closed;
  std::size_t accepted = 0;
};

// Move and destroy exclusively. One waiter may run alongside writers, close and terminate.
// An empty moved-from process rejects wait and writes with logic_error. Closing is harmless.
class Process {
 public:
  Process(const Process&) = delete;
  Process& operator=(const Process&) = delete;
  [[nodiscard]] bool valid() const noexcept;  // Owns state, even after wait.
  Process(Process&&) noexcept;
  Process& operator=(Process&&) noexcept;
  ~Process();
  // All or length_error at capacity. Closed pipes tolerate late writes.
  void write(std::string_view bytes);
  [[nodiscard]] WriteResult try_write(std::string_view bytes);
  // Requires a concurrent waiter for progress with duplex commands.
  [[nodiscard]] WriteStatus wait_writable();
  void close_input();
  bool terminate(Signal signal = Signal::terminate) noexcept;
  [[nodiscard]] std::int64_t termination_error() const noexcept;
  [[nodiscard]] unsigned long id() const noexcept;
  // Call once. Sinks can run concurrently and must copy any retained bytes.
  int wait(const Sink& output = {}, const Sink& errors = {});

 private:
  struct State;
  std::unique_ptr<State> state_;
  explicit Process(std::unique_ptr<State> state);
  State& state();
  friend struct Launcher;
};

// Borrowed for a callback. The owning exec operation handles wait and cleanup.
class ProcessView {
 public:
  explicit ProcessView(Process& child) : child_(child) {}
  ProcessView(const ProcessView&) = delete;
  ProcessView& operator=(const ProcessView&) = delete;
  ProcessView(ProcessView&&) = delete;
  ProcessView& operator=(ProcessView&&) = delete;
  ~ProcessView() = default;
  [[nodiscard]] WriteResult try_write(std::string_view data) { return child_.try_write(data); }
  [[nodiscard]] WriteStatus wait_writable() { return child_.wait_writable(); }
  void write(std::string_view data) { child_.write(data); }
  void close_input() { child_.close_input(); }
  bool terminate(Signal signal = Signal::terminate) noexcept { return child_.terminate(signal); }
  [[nodiscard]] unsigned long id() const noexcept { return child_.id(); }

 private:
  Process& child_;
};

struct Options {
  Environment env;
  std::optional<std::string> input;
  Encoding stdin_encoding = Encoding::utf8;
  Encoding encoding = Encoding::utf8;
  std::optional<std::size_t> max_buffer;
  std::stop_token signal;
  Signal kill_signal = Signal::terminate;
  std::function<void()> on_spawn;
  std::function<void(ProcessView&)> process_callback;
  // Raw chunks observed concurrently, in addition to the buffered result.
  Sink on_stdout, on_stderr;
  std::size_t input_capacity = default_input_capacity;
  TerminalAccess terminal = TerminalAccess::none;
};

Process spawn(Arguments args, const Path& cwd, const Environment& env = {},
              std::size_t input_capacity = default_input_capacity,
              TerminalAccess terminal = TerminalAccess::none);

inline constexpr std::size_t default_workers = 4;
inline constexpr std::size_t default_queue_limit = 64;

// Own outside callbacks. Same-context nested submissions and late submissions
// throw logic_error. A full pending queue throws length_error.
class ExecutionContext {
 public:
  explicit ExecutionContext(std::size_t workers = default_workers,
                            std::size_t queue_limit = default_queue_limit);
  ExecutionContext(const ExecutionContext&) = delete;
  ExecutionContext& operator=(const ExecutionContext&) = delete;
  ExecutionContext(ExecutionContext&&) = delete;
  ExecutionContext& operator=(ExecutionContext&&) = delete;
  ~ExecutionContext();
  std::future<Result> exec(Arguments args, Path cwd, Options options = {});
  void request_stop() noexcept;
  // Cancels queued and active work. From our own callbacks only requests stop.
  void shutdown() noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Shared default context. Dropping the returned future never joins a worker.
std::future<Result> exec(Arguments args, Path cwd, Options options = {});
}  // namespace dugite
#endif  // DUGITE_DUGITE_HPP
