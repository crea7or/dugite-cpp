# Changelog

This project follows [Semantic Versioning](https://semver.org/) and the
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) format.

## [Unreleased]

## [1.0.0] - 2026-12-29

### Fixed

- `parse_error` recognizes Git 2.56.1 diagnostics for an existing lock file, a revert conflict and renaming a missing branch. It also reports unresolved hosts for clone, fetch, push and `ls-remote`.
- UTF-16LE output now respects the buffer limit when a read ends partway through a surrogate pair.

### Added

- Regression tests cover real Git diagnostics, child process cleanup, stderr encoding and installer safety.

- Run Git asynchronously from C++20, stream output and errors, supply standard input and cancel running commands.
- Classify Git diagnostics into 60 error categories and control encoding, buffer limits and the child environment.
- Use bundled Git 2.56.1 or select an external Git installation. The C++ API is based on desktop/dugite 3.3.4.
- Link the static library with `find_package(dugite 1.0 CONFIG REQUIRED)` and read its version from `<dugite/version.hpp>`.
- Download Release builds for Windows x64 and Linux x64 with SHA-256 checksums. Each archive includes the CMake package, headers, Git bundle and license notices. macOS users can build from source.
