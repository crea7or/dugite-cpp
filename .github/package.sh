#!/usr/bin/env bash
set -euo pipefail

version=$(tr -d '\r\n' < build/release/dugite-version.txt)
case "$RUNNER_OS-$RUNNER_ARCH" in
  Windows-X64) platform=windows-x64 ;;
  Linux-X64) platform=linux-x64 ;;
  macOS-ARM64) platform=macos-arm64 ;;
  *) echo "Unsupported package target $RUNNER_OS-$RUNNER_ARCH" >&2; exit 1 ;;
esac

name="dugite-$version-$platform"
cmake --install build/release --config Release --prefix "build/package/$name"
mkdir -p dist
cd build/package
test -f "$name/include/dugite/version.hpp"
test -f "$name/share/licenses/dugite/LICENSE-upstream"
if [[ "$platform" == windows-x64 ]]; then
  test -f "$name/git/cmd/git.exe"
  cmake -E tar cf "../../dist/$name.zip" --format=zip "$name"
else
  test -x "$name/git/bin/git"
  cmake -E tar czf "../../dist/$name.tar.gz" "$name"
fi
