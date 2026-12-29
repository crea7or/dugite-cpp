# Dugite for C++20

[![Latest stable release](https://img.shields.io/github/v/release/crea7or/dugite-cpp)](https://github.com/crea7or/dugite-cpp/releases/latest)
[![Native library](https://github.com/crea7or/dugite-cpp/actions/workflows/ci.yml/badge.svg)](https://github.com/crea7or/dugite-cpp/actions/workflows/ci.yml)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C)](#build-and-run)
[![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20macOS-475569)](#download-a-release)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

Run Git from a native C++ application. Ask for a repository's status, stream clone progress to a desktop UI, or cancel a long operation while keeping the application responsive.

Dugite is a C++20 port of [desktop/dugite 3.3.4](https://github.com/desktop/dugite/tree/6161d8253f0b1dca778d8d8d3900195e81b7403f). The static library starts the Git executable directly, manages its pipes and lifetime, and recognizes common Git diagnostics. It uses the standard library and native Windows and POSIX APIs. You can ship a pinned Git distribution with your app or use an existing installation. Neither Node.js nor libgit2 is required.

[Download](#download-a-release) · [Build](#build-and-run) · [Integrate](#use-dugite-in-your-app) · [API](#choose-an-execution-model) · [Testing](#tests-and-coverage) · [Versioning](#versioning) · [Changelog](CHANGELOG.md)

## Download a release

Choose a [release archive](https://github.com/crea7or/dugite-cpp/releases/latest) for your application. Each contains the Release static library, headers, CMake package, Git bundle and licenses.

| Target | 1.0.0 archive |
| --- | --- |
| Windows x64 | `dugite-1.0.0-windows-x64.zip` |
| Linux x64 | `dugite-1.0.0-linux-x64.tar.gz` |

Download `SHA256SUMS` alongside the archive. Compare its entry with the output of `Get-FileHash <archive> -Algorithm SHA256` on Windows or `sha256sum <archive>` on Linux. On macOS, [build from source](#build-and-run).

Extract the archive and use the directory containing `include/` and `lib/` as your [CMake prefix](#use-dugite-in-your-app). Build from source for a different architecture, a Debug runtime or an incompatible compiler or standard library ABI.

## Build and run

You need **CMake 3.21+**, a **C++20 compiler** and a standard library with `std::jthread` and `std::stop_token`. Start in a Visual Studio 2022 developer shell on Windows or a terminal with GCC or Clang on Linux or macOS.

```sh
git clone https://github.com/crea7or/dugite-cpp.git
cd dugite-cpp
cmake --preset release
cmake --build --preset release --parallel 2
```

Run the example from the repository root. It prints the child PID and the short Git status. A clean checkout has no status lines.

| Platform | Command |
| --- | --- |
| Windows PowerShell | `.\build\release\bin-Release\dugite_example.exe` |
| Linux or macOS | `./build/release/bin-Release/dugite_example` |

The first build downloads the target's Git archive, verifies its SHA-256 against the [manifest](cmake/embedded-git.json), then stages it in `build/release/git`. Use the `debug` preset for a separate build in `build/debug`.

### Build options

Pass these options when configuring, for example `cmake --preset release -DDUGITE_BUNDLE=OFF -DBUILD_TESTING=OFF`.

| Option | When to use it |
| --- | --- |
| `DUGITE_BUNDLE` | Stage Git with the library. Defaults to `ON` for a standalone build and `OFF` under `add_subdirectory`. |
| `DUGITE_CACHE_DIR` | Share downloaded archives across builds. Also accepted as an environment variable. |
| `DUGITE_OFFLINE=ON` | Require the matching archive in the cache and fail if it is missing or invalid. |
| `DUGITE_TARGET` | Override target detection with a manifest key such as `darwin-arm64`. Build one bundle per architecture. An unsupported target falls back to external Git. |
| `BUILD_TESTING=OFF` | Omit the standalone test executable. The example still builds. |
| `DUGITE_TEST_UNITY=OFF` | Compile each test source separately to check includes and isolate build failures. |

## Use Dugite in your app

Install the Release build into a staging directory.

```sh
cmake --install build/release --config Release --prefix build/stage
```

Point your application's `CMAKE_PREFIX_PATH` at the absolute path to `build/stage`. This minimal `CMakeLists.txt` builds an executable from the example below.

```cmake
cmake_minimum_required(VERSION 3.21)
project(status_app LANGUAGES CXX)
find_package(dugite 1.0 CONFIG REQUIRED)
add_executable(status_app main.cpp)
target_link_libraries(status_app PRIVATE dugite::dugite)
```

Alternatively, place this repository under `third_party/dugite` and replace `find_package` with `add_subdirectory(third_party/dugite)`. Set `DUGITE_BUNDLE` to `ON` before adding the subdirectory if you want to package Git. The same target supplies the headers and C++20 requirement.

### Read a repository's status

```cpp
#include <dugite/dugite.hpp>
#include <exception>
#include <filesystem>
#include <iostream>

int main() {
  try {
    dugite::Options options;
    options.env["LC_ALL"] = "C";
    options.env["LANGUAGE"] = "C";
    auto pending = dugite::exec({"status", "--short"},
                                std::filesystem::current_path(), options);
    auto result = pending.get();
    if (result.exit_code == 0) {
      std::cout << result.out;
    } else {
      if (auto error = dugite::parse_error(result.err)) {
        std::cerr << dugite::error_name(*error) << '\n';
      }
      std::cerr << result.err;
    }
    return result.exit_code;
  } catch (const dugite::ExecError& error) {
    std::cerr << error.code << " " << error.what() << '\n' << error.err;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
  }
  return 1;
}
```

Each argument is a separate UTF-8 string. Omit the leading `git` and shell quoting. Git can still run hooks, aliases and credential helpers. The example waits immediately for clarity. In a GUI, keep `.get()` off the UI thread.

Save this file as `main.cpp` alongside the application’s `CMakeLists.txt`. From that directory, configure and build with the path to the installed package.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="/absolute/path/to/dugite-cpp/build/stage"
cmake --build build --config Release
```

### Choose the Git executable

For a self-contained deployment, place the application and the complete bundle side by side as shown below. Dugite resolves the bundle from the running executable, independently of the repository path.

```text
build/stage/
├── bin/
│   └── status_app
└── git/
    └── … complete Git distribution
```

On macOS the corresponding locations are `Contents/MacOS/status_app` and `Contents/git/`. Preserve executable permissions, symlinks, helpers, templates, certificates and license notices.

| Setting | Meaning |
| --- | --- |
| `DUGITE_EMBEDDED_GIT` | Set in the host environment before starting the app to point at a bundle outside the default layout. For the sample app, point it at the absolute path to `dugite-cpp/build/stage/git` before running the executable. |
| `LOCAL_GIT_DIRECTORY` | Select an external installation in the host environment or `options.env`. Use a root containing `cmd/git.exe` on Windows or `bin/git` on Unix, for example `C:\Program Files\Git` or `/usr`. |
| `GIT_EXEC_PATH` | Override the directory containing Git's helper programs. |

Dugite does not search `PATH` for Git. A missing executable usually means the deployment layout or distribution root is wrong. The [installed consumer test](tests/consumer) shows how an independent application links the package.

## Choose an execution model

| API | Best for | What you own |
| --- | --- | --- |
| `dugite::exec` | Short commands, buffered results and progress notifications | A `std::future<dugite::Result>` |
| `dugite::ExecutionContext` | A desktop app or service that needs explicit limits and shutdown | A worker pool and a future per submission |
| `dugite::spawn` | Large diffs, logs and interactive input | A move-only `Process` with one waiter |

**Exit codes and exceptions.** A Git command that exits normally returns a `Result`, including nonzero exit codes. Launch failures, cancellation, signals and output limits raise `ExecError` with available output and native diagnostics. `parse_error` recognizes 60 error categories from English diagnostics and returns an empty optional for unknown messages. Some commands write diagnostics to stdout. Use `parse_bad_config_value_error_info` to extract the key and value from a configuration error.

### Stream output without retaining the whole result

```cpp
auto child = dugite::spawn({"log", "--oneline"}, repository);
child.close_input();
int exit_code = child.wait(
    [](std::string_view bytes) { std::cout << bytes; },
    [](std::string_view bytes) { std::cerr << bytes; });
```

Call `wait()` once. It drains both pipes, reaps the child and releases native handles. The two callbacks can run concurrently. Copy any bytes you retain because views expire when the callback returns and chunks can split records or characters. Destroying an unwaited process terminates and reaps it.

### Cancel a command and shut down cleanly

```cpp
dugite::ExecutionContext git(2, 16);  // Two workers, 16 waiting slots.
std::stop_source stop;
dugite::Options options;
options.signal = stop.get_token();
options.on_stderr = [](std::string_view bytes) { std::cerr << bytes; };
auto pending = git.exec({"fetch", "--progress"}, repository, options);

// A Cancel button can call stop.request_stop() while the command runs.
// Consume pending.get() on a background thread and handle ExecError.
// At application shutdown, call git.shutdown() from the owning thread.
```

Dropping a future leaves the command running. A stop request can cancel queued work before launch or terminate a running command. Cancellation reports `ABORT_ERR`. The [example program](examples/main.cpp) also demonstrates clone progress and passing a commit message through stdin.

<details>
<summary>Execution limits, callbacks and process lifetime</summary>

- The free `exec` uses four workers and 64 waiting slots. Context limits must be positive. A full queue throws `std::length_error`. Submitting to a stopped context or recursively from the same context's callback throws `std::logic_error`.
- Own the context outside callbacks. `request_stop()` cancels queued work and requests termination of active work. `shutdown()` also joins workers. Inside a callback on that context it only requests stop. Finish shutdown from the owner. Callbacks must return cooperatively.
- `on_spawn` runs on the worker before capture. `process_callback` receives a borrowed `ProcessView` on a separate thread. The view is valid only for that call. `on_stdout` and `on_stderr` receive raw bytes alongside the buffered result. Synchronize shared state and keep captured objects alive until completion.
- The first accepted cancellation, overflow or callback failure determines the outcome. Callback exceptions propagate unchanged. A failing sink receives no further chunks.
- Windows terminates the Git job and its descendants. POSIX starts Git in a separate session without a controlling terminal. Cancellation normally sends SIGTERM to the group and escalates to SIGKILL after 500 ms. For terminal prompts use `TerminalAccess::inherit` on POSIX. Cancellation then targets only Git itself. The terminal setting has no effect on Windows.
- `Process::valid()` indicates ownership and remains true after completion. A moved-from process reports ID zero, ignores close, returns false from termination and rejects writes and waits. Moving and destroying require exclusive access. A single waiter may run alongside serialized writes, close and termination.

</details>

<details>
<summary>Encodings, input capacity and environment overrides</summary>

- `Options::encoding` and `stdin_encoding` default to `Encoding::utf8`. Use `Encoding::buffer` for exact bytes, including NUL-delimited Git output. Other choices are `utf16le`, `ascii`, `latin1`, `hex`, `base64` and `base64url`. Text in the application is UTF-8.
- `max_buffer` limits each output pipe separately in bytes before decoding. Capture is unlimited by default. Buffer mode preserves the exact byte prefix. Text overflow follows Node's UTF-16 code-unit slicing for the overflowing chunk.
- Set `options.input` to send data and close stdin. An empty string sends immediate EOF. Absent input keeps the pipe open for interactive writes. Supplied input is sent in chunks of up to 64 KiB or the configured capacity, whichever is smaller.
- `Options::input_capacity` and the fourth argument of `spawn` default to 1 MiB of queued and in-flight stdin. Captured output and caller payloads are separate. `write` throws `std::length_error` before copying data that exceeds free space. Late writes to a closed pipe are ignored.
- For a larger interactive stream, drain output concurrently with `wait`. On the producer thread, consume the prefix returned by `try_write` and wait for capacity only when necessary. Never block a drain callback waiting for space.

```cpp
while (!remaining.empty()) {  // remaining is a std::string_view
  auto part = child.try_write(remaining);
  remaining.remove_prefix(part.accepted);
  auto state = part.status;
  if (state == dugite::WriteStatus::would_block) state = child.wait_writable();
  if (state != dugite::WriteStatus::writable) break;
}
child.close_input();
```

- The working directory and child environment are captured at submission. `options.env` overrides inherited values. A null optional removes a variable. For `LOCAL_GIT_DIRECTORY` and `GIT_EXEC_PATH`, discovery then falls back to the parent's value. An empty string explicitly selects the bundle or recalculates the helper path.
- Windows variable lookup ignores ASCII case and preserves the first spelling. Unsupported signals, zero input capacity and embedded NULs in working directories throw `std::invalid_argument`.

</details>

## Tests and coverage

The [test map](tests/README.md) traces **93 upstream cases** to the original TypeScript suite. Native tests extend that coverage to process cleanup, simultaneous reads and writes, cancellation races, terminal handling, large diffs, malformed input and installation into an independent CMake project. The parser has direct test references for all **60 error categories**.

The Windows and Ubuntu builds exercise both bundled and external Git. The [boundary tests](tests/native/boundaries.cpp) compare raw callback bytes with decoded output when Git splits a UTF-16LE surrogate pair across writes. Other tests verify the index and working tree after failed Git commands, check stdout and stderr separately, and validate a 268 MB patch as it streams.

| Platform | Compiler | Debug passed | Release passed | Skipped per build | Failed |
| --- | --- | ---: | ---: | ---: | ---: |
| Windows Server 2025 x64 | MSVC 19.52 | 168 | 168 | 1 | 0 |
| Ubuntu 26.04 x64 | GCC 15.2 | 173 | 173 | 2 | 0 |

macOS ARM64 CI is paused. The [last verified macOS suite](https://github.com/crea7or/dugite-cpp/actions/runs/52542746468) passed 142 tests and skipped two in each configuration, before the boundary tests were added.

Windows skips the system configuration origin check. Ubuntu and macOS skip the two Windows-specific SSL checks. The [CI workflow](.github/workflows/ci.yml) also checks the C++ Core Guidelines on Windows and Ubuntu and runs the Clang fork/exec fallback, AddressSanitizer with UndefinedBehaviorSanitizer, and ThreadSanitizer on Ubuntu.

### Library code coverage

GitHub Actions measured LLVM source-based coverage with the full Debug suite and an external Git installation. Each cell shows the percentage and the number covered out of the total. Concurrent execution can cause small differences between runs.

| Platform | Lines | Functions | Branches |
| --- | ---: | ---: | ---: |
| Windows x64 · ClangCL 22 | **97.82%** (1,213/1,240) | 100.00% (136/136) | 91.19% (704/772) |
| Ubuntu x64 · Clang 21 | **98.27%** (1,309/1,332) | 100.00% (142/142) | 91.14% (761/835) |

The reports count executable code in `src/` and `include/dugite/`. Each build includes its own process backend. Tests, examples, system headers and Git itself are excluded. macOS ARM64 coverage is currently paused.

For current results, open a [Native library run](https://github.com/crea7or/dugite-cpp/actions/workflows/ci.yml). Each coverage job posts a summary and uploads a `coverage-*` artifact. Extract it and open `html/index.html` to inspect uncovered lines and branches.

To reproduce the report, set `DUGITE_TEST_EXTERNAL_ROOT` as shown below. Put matching `llvm-cov` and `llvm-profdata` executables on `PATH`. Use Visual Studio with the ClangCL toolset on Windows or Clang++ with its profiling runtime and Make on Linux.

```sh
cmake -P cmake/coverage.cmake
```

The command builds and tests in a separate directory, then writes `build/coverage/coverage.txt` and `build/coverage/html/index.html`. Use `-Dbuild=/path/to/coverage` before `-P` to choose another directory.

### Run the suite locally

Use the default bundled build and unset any existing `LOCAL_GIT_DIRECTORY` override. To include the native external-Git test, set `DUGITE_TEST_EXTERNAL_ROOT` to another Git installation before running CTest. Without it, that test reports a skip.

```powershell
# Windows PowerShell
$env:DUGITE_TEST_EXTERNAL_ROOT = 'C:\Program Files\Git'
```

```sh
# Linux
export DUGITE_TEST_EXTERNAL_ROOT=/usr
```

```sh
# macOS with Apple developer tools
export DUGITE_TEST_EXTERNAL_ROOT="$(xcode-select -p)/usr"
```

Run these commands from the repository root. The first runs all tests. The others select a suite or repeat the concurrency checks.

```sh
ctest --preset release -j 2
ctest --preset release -L fast
ctest --preset release -R "native\.(context_|input_|process_)" --repeat until-fail:5
```

The four CTest labels are `fast`, `slow`, `external` and `native`. The slow suite includes a 268 MB diff. Tests create temporary repositories and use a loopback server for HTTP authentication scenarios.

## Versioning

Dugite C++ follows [Semantic Versioning](https://semver.org/) for its public C++ API. Patch releases fix bugs, minor releases add compatible features, and major releases may break source compatibility. Rebuild and relink your application when upgrading the static library.

The C++ library version is independent of upstream Dugite and the embedded Git version. CMake accepts a requested minimum version within the same major series. Use `find_package(dugite 1.0.0 EXACT CONFIG REQUIRED)` to select a specific numeric version.

```cpp
#include <dugite/version.hpp>
#include <iostream>

int main() {
  static_assert(dugite::version_major == 1);
  std::cout << dugite::version << '\n';  // 1.0.0
}
```

The generated header also exposes `dugite::version_minor` and `dugite::version_patch`. Release candidates include a suffix such as `-rc.1` in the version string. CMake compares the numeric part only.

<details>
<summary>Publishing a release</summary>

Windows and Linux x64 run by default. Set the GitHub Actions repository variable `ENABLE_MACOS_ARM64` to `true` to enable macOS ARM64 tests and require its release archive as well.

1. Set the project version in [CMakeLists.txt](CMakeLists.txt). Leave `DUGITE_PRERELEASE` empty for a stable release or set it to `rc.1` for a candidate.
2. Add a dated section such as `## [1.0.0] - 2026-12-29` to [CHANGELOG.md](CHANGELOG.md). Commit and push the changes.
3. After CI passes, create and push an annotated tag matching the full version.

```sh
git tag -a v1.0.0 -m "Dugite C++ 1.0.0"
git push origin v1.0.0
```

The [release workflow](.github/workflows/release.yml) validates the tag and changelog, runs the full CI matrix, verifies the archives and publishes the release notes, binaries and checksums. Candidate tags publish as prereleases.

</details>

## Development rules

Use the [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/) when changing the library, examples or tests. The project keeps the following rules explicit in code review.

- **Ownership (R.1, C.21).** Manage pipes, handles and process state with RAII. Make ownership transfers explicit and keep borrowed callback views within their documented lifetimes.
- **Concurrency (CP.20, CP.22, CP.42).** Use scoped locks, wait on predicates and invoke application callbacks outside internal locks. Keep both output pipes draining while writing stdin.
- **Bounds and conversions (ES.20, ES.46, SL.con.1).** Initialize state, use sized containers and check conversions at OS boundaries. Preserve native error codes.
- **Portability (SF.11).** Keep public headers self-contained. Isolate Win32 and POSIX details in their respective backends. Keep the runtime dependency set small.
- **Regression testing.** Add a case that reproduces each bug. Exercise the affected backend, run Debug and Release, and update the case map when porting upstream tests.

Run the checks from the repository root with `clang-tidy` on `PATH`. Pass `-DTIDY=/absolute/path/to/clang-tidy` before `-P` to select a specific executable.

```sh
cmake -P cmake/analyze.cmake
cmake -DTESTS_ONLY=ON -P cmake/analyze.cmake
```

The [configuration](.clang-tidy) enables `cppcoreguidelines-*`. The driver treats project warnings as errors and scans the library, headers, example and individual test sources. Document any unavoidable native API exception at the call site. Review lifetimes and failure paths manually as well. CI also exercises the POSIX fork/exec fallback, AddressSanitizer with UndefinedBehaviorSanitizer, and ThreadSanitizer in a separate job.

<details>
<summary>Maintaining the Git bundle</summary>

Check for a newer distribution without modifying the manifest.

```sh
cmake -DCHECK_ONLY=ON -P cmake/update-git.cmake
```

To update, remove `-DCHECK_ONLY=ON`. Select a release with `-DRELEASE_TAG=v2.56.1-1`, supply a local API response with `-DRELEASE_JSON=/path/to/release.json`, or use a reviewed source checkout with `-DUPSTREAM=/path/to/desktop/dugite`. Place each option before `-P`. Review the manifest, checksums and expected versions together, then rebuild and rerun all suites.

The installer locks the archive cache and verifies each downloaded archive. It checks staged files for missing components on later builds. It does not rehash every installed file.

</details>

## License and credits

The C++ port is available under the [MIT License](LICENSE). The [upstream MIT notice](tests/LICENSE) covers material adapted from [Dugite](https://github.com/desktop/dugite), including the translated tests. Git and the other programs in the optional bundle carry their own licenses and redistribution requirements.
