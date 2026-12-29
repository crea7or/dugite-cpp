#!/usr/bin/env bash
# Make the atomic reference counts for exceptions and copied messages visible.
# Used only by the Ubuntu ThreadSanitizer job. No system libraries are replaced.
set -euo pipefail

cxx=${CXX:-g++}
version=$("$cxx" -dumpfullversion)
major=${version%%.*}
source_dir=${GCC_SOURCE_DIR:-/usr/src/gcc-$major}
out=${1:?Pass an output directory}
shopt -s nullglob
archives=("$source_dir"/gcc-"$version"*.tar.*)
if (( ${#archives[@]} != 1 )); then
  echo "Expected one GCC $version source archive in $source_dir (gcc-$major-source)" >&2
  exit 1
fi

mkdir -p "$out"
work=$(mktemp -d "$out/runtime.XXXXXXXX")
tar -xf "${archives[0]}" -C "$work" --strip-components=3 --wildcards \
  '*/libstdc++-v3/libsupc++/eh_ptr.cc' '*/libstdc++-v3/libsupc++/*.h' \
  '*/libstdc++-v3/src/c++98/stdexcept.cc' '*/libstdc++-v3/src/c++11/cow-stdexcept.cc'

compile() {
  local source=$1 standard=$2 object=$3
  "$cxx" -std="$standard" -O2 -g -fsanitize=thread -c "$work/$source" -o "$work/$object"
  nm -u "$work/$object" | grep -E '__tsan_atomic(32|64)_fetch_(add|sub)'
}
compile eh_ptr.cc gnu++17 eh_ptr.o
compile c++98/stdexcept.cc gnu++98 stdexcept.o
compile c++11/cow-stdexcept.cc gnu++11 cow-stdexcept.o
"$cxx" -r "$work/eh_ptr.o" "$work/stdexcept.o" "$work/cow-stdexcept.o" -o "$out/tsan-runtime.o"
