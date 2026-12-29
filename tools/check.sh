#!/bin/bash
# Builds and tests on this Mac and compiles for Windows. "--newest" uses the newest code of EosSyncLib.
# In CLion, choose "Check before pushing". GitHub only repeats this for pull requests with the label "release".
set -euo pipefail
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"   # CLion doesn't have it when started from the Dock
cd "$(dirname "$0")/.."
step() { echo; echo "== $*"; }

# Identifies the files in the folder, committed or not. Uses its own index, so nothing is staged.
files() {
  local folder; folder=$(mktemp -d)
  GIT_INDEX_FILE="$folder/index" git read-tree HEAD
  GIT_INDEX_FILE="$folder/index" git add -u
  # new files too, except CLion's own settings
  git ls-files -z --others --exclude-standard --exclude=.idea/ | GIT_INDEX_FILE="$folder/index" git update-index -z --add --stdin
  GIT_INDEX_FILE="$folder/index" git write-tree
  rm -rf "$folder"
}
before=$(files)

tag=()
[ "${1:-}" = --newest ] && tag=(-DEOSSYNCKIT_EOSSYNCLIB_TAG=master) || tag=(-UEOSSYNCKIT_EOSSYNCLIB_TAG)

step "Building"
cmake -S . -B build-check/release -DCMAKE_BUILD_TYPE=Release "${tag[@]}" > /dev/null
cmake --build build-check/release --parallel 8
if command -v x86_64-w64-mingw32-g++ > /dev/null; then
  step "Compiling for Windows (the tests can't run here)"
  cmake -S . -B build-check/windows -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc \
    -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ "${tag[@]}" > /dev/null
  cmake --build build-check/windows --parallel 8
else
  echo "Not compiled for Windows: install mingw-w64 for that."
fi

step "Testing"
ctest --test-dir build-check/release --parallel 4 --output-on-failure --no-tests=error
build-check/release/eossynckit-compat

[ "$(files)" = "$before" ] || { echo "Files changed during the check. Run it again." >&2; exit 1; }
echo "$before" > "$(git rev-parse --absolute-git-dir)/check-passed"   # read by hooks/pre-push
echo; echo "All checks passed."
