#include "process_internal.hpp"
#include "detail.hpp"
#include <dugite/dugite.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#define NOMINMAX
#include <windows.h>

namespace dugite::detail {
namespace {
void release(Handle h) { CloseHandle(h); }
DWORD last_error() { return GetLastError(); }

[[noreturn]] void fail(const char* action, DWORD number = last_error()) {
  const char* label = "EIO";
  switch (number) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_DIRECTORY:
    case ERROR_INVALID_NAME:
      label = "ENOENT";
      break;
    case ERROR_ACCESS_DENIED:
    case ERROR_ELEVATION_REQUIRED:
      label = "EACCES";
      break;
    case ERROR_BAD_EXE_FORMAT:
      label = "ENOEXEC";
      break;
    case ERROR_TOO_MANY_OPEN_FILES:
      label = "EMFILE";
      break;
    case ERROR_OUTOFMEMORY:
    case ERROR_NOT_ENOUGH_MEMORY:
      label = "ENOMEM";
      break;
    case ERROR_FILENAME_EXCED_RANGE:
      label = "ENAMETOOLONG";
      break;
    case ERROR_INVALID_PARAMETER:
      label = "EINVAL";
      break;
    case ERROR_NO_SYSTEM_RESOURCES:
      label = "EAGAIN";
      break;
    case ERROR_DISK_FULL:
      label = "ENOSPC";
      break;
  }
  std::string message = std::string(label) + ": Git failed to execute. ";
  throw ExecError(
      label, message + action + ": " + std::system_category().message(std::bit_cast<int>(number)),
      ErrorCause::system, number);
}
}  // namespace

std::string_view signal_name(Signal signal) {
  switch (signal) {
    case Signal::interrupt:
      return "SIGINT";
    case Signal::quit:
      return "SIGQUIT";
    case Signal::kill:
      return "SIGKILL";
    case Signal::terminate:
      return "SIGTERM";
  }
  return {};
}

void Owned::reset() noexcept {
  if (h != invalid) release(std::exchange(h, invalid));
}
Pipe::Pipe() {
  // The small default makes both ends switch far more often on large transfers.
  constexpr DWORD buffer_size = 1024 * 1024;
  if (!CreatePipe(&read_end.h, &write_end.h, nullptr, buffer_size)) fail("CreatePipe");
}

namespace {
std::wstring quote(const std::wstring& word) {
  std::wstring result = L"\"";
  std::size_t slashes = 0;
  for (auto c : word) {
    if (c == L'\\') {
      ++slashes;
      continue;
    }
    result.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
    result += c;
    slashes = 0;
  }
  result.append(slashes * 2, L'\\');
  return result + L'"';
}

struct Attributes {
  Attributes(const Attributes&) = delete;
  Attributes& operator=(const Attributes&) = delete;
  Attributes(Attributes&&) = delete;
  Attributes& operator=(Attributes&&) = delete;
  std::vector<std::max_align_t> storage;
  LPPROC_THREAD_ATTRIBUTE_LIST list{};
  Attributes() {
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes || GetLastError() != ERROR_INSUFFICIENT_BUFFER) fail("attribute size");
    storage.resize(1 + (bytes - 1) / sizeof(std::max_align_t));
    list = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(static_cast<void*>(storage.data()));
    if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes)) fail("attribute list");
  }
  ~Attributes() { DeleteProcThreadAttributeList(list); }
};

static_assert(fixed_owner<Attributes>);
}  // namespace

void drain(Handle fd, const Sink& sink) {
  std::array<char, read_size> data{};
  for (;;) {
    DWORD count{};
    if (!ReadFile(fd, data.data(), static_cast<DWORD>(data.size()), &count, nullptr)) {
      if (GetLastError() == ERROR_BROKEN_PIPE) break;
      fail("ReadFile");
    }
    if (!count) break;
    if (sink) sink({data.data(), static_cast<std::size_t>(count)});
  }
}

[[noreturn]] void termination_failure(std::int64_t number) {
  fail("terminate", static_cast<DWORD>(number));
}
}  // namespace dugite::detail

namespace dugite {
using namespace detail;
void Process::State::start(Arguments args, const Path& cwd, const GitEnvironment& config) {
  auto& exe = config.git_location;
  std::wstring command = quote(exe.native());
  for (auto& arg : args) command += L" " + quote(detail::path(arg).native());
  std::vector<std::wstring> lines;
  for (auto& [key, value] : config.env)
    if (value) lines.push_back(detail::path(key + "=" + *value).native());
  std::sort(lines.begin(), lines.end(),
            [](auto& a, auto& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
  std::wstring block;
  for (auto& line : lines) {
    block += line;
    block += L'\0';
  }
  Attributes attributes;
  std::array<HANDLE, 3> handles = {in.read_end.h, out.write_end.h, err.write_end.h};
  for (auto h : handles)
    if (!SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) fail("inherit pipe");
  if (!UpdateProcThreadAttribute(attributes.list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                 handles.data(), handles.size() * sizeof(HANDLE), nullptr, nullptr))
    fail("handle list");
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof startup;
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = handles.at(0);
  startup.StartupInfo.hStdOutput = handles.at(1);
  startup.StartupInfo.hStdError = handles.at(2);
  startup.lpAttributeList = attributes.list;
  // Git for Windows starts the real git.exe via a launcher. Assign it before
  // resuming so cancellation also releases pipes held by the real child.
  job.h = CreateJobObjectW(nullptr, nullptr);
  if (!job.h) fail("CreateJobObject");
  PROCESS_INFORMATION info{};
  if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
                      CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT |
                          EXTENDED_STARTUPINFO_PRESENT,
                      block.data(), cwd.c_str(), &startup.StartupInfo, &info))
    fail("CreateProcess");
  Owned thread;
  thread.h = info.hThread;
  process.h = info.hProcess;
  if (!AssignProcessToJobObject(job.h, process.h) ||
      ResumeThread(thread.h) == static_cast<DWORD>(-1)) {
    auto error = last_error();
    TerminateProcess(process.h, 1);
    WaitForSingleObject(process.h, INFINITE);
    fail("Start Git job", error);
  }
  pid = info.dwProcessId;
  in.read_end.reset();
  out.write_end.reset();
  err.write_end.reset();
  running = true;
}

bool Process::State::stop(Signal signal) noexcept {
  std::lock_guard lock(lifetime);
  stop_error = 0;
  if (!running || signal_name(signal).empty()) return false;
  // Publish cancellation before a writer can observe the broken pipe.
  std::lock_guard input(writer);
  // A child that already exited keeps its own exit code. Its descendants may
  // still hold the pipes, so the job is terminated either way.
  const bool exited_already = WaitForSingleObject(process.h, 0) == WAIT_OBJECT_0;
  if (!TerminateJobObject(job.h, 1)) {
    stop_error = last_error();
    return false;
  }
  cancel_input_locked();
  if (!exited_already) requested = signal;
  return true;
}

void Process::State::release_writer() noexcept {
  // Do not turn a normal exit into a requested termination.
  std::lock_guard lock(lifetime);
  if (!TerminateJobObject(job.h, 1)) stop_error = last_error();
}

int Process::State::reap() {
  if (WaitForSingleObject(process.h, INFINITE) != WAIT_OBJECT_0) fail("wait");
  finish_input();
  std::lock_guard lock(lifetime);
  running = false;
  finished.notify_all();
  DWORD code{};
  const auto error_code = GetExitCodeProcess(process.h, &code) ? ERROR_SUCCESS : last_error();
  process.reset();
  job.reset();
  if (error_code != ERROR_SUCCESS) fail("exit code", error_code);
  if (!requested) return std::bit_cast<int>(code);
  signal_failure(*requested, true);
}

bool Process::State::send(std::string_view data) {
  auto fd = in.write_end.h;
  while (!data.empty()) {
    auto size = std::min<std::size_t>(data.size(), write_size);
    DWORD n{};
    if (!WriteFile(fd, data.data(), static_cast<DWORD>(size), &n, nullptr)) {
      auto e = GetLastError();
      if (e == ERROR_BROKEN_PIPE || e == ERROR_NO_DATA || e == ERROR_HANDLE_EOF) return false;
      fail("WriteFile", e);
    }
    if (!n) return false;
    data.remove_prefix(static_cast<std::size_t>(n));
  }
  return true;
}

}  // namespace dugite
