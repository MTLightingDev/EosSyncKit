#!/bin/bash
# Builds and tests on this Mac and on Linux, and compiles for Windows. "--newest" uses the newest code of EosSyncLib.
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

# Linux runs in a virtual machine (Lima), at the same time as the rest. It gets a copy of exactly the files identified above.
# It is started if needed, and then shut down once everything has passed. After a failure it stays on for the next try.
# To make one: limactl start --name=eossynckit template:ubuntu-24.04
#              limactl shell eossynckit sudo apt-get install -y g++ cmake git rsync
linux=${EOSSYNCKIT_LINUX_VM:-eossynckit}
linux_job=
linux_checked=
linux_log=$(mktemp)
trap '[ -z "$linux_job" ] || kill "$linux_job" 2> /dev/null || true; rm -f "$linux_log"' EXIT
# Notes inside the virtual machine that a check started it. In memory there, so shutting down removes the note.
started_note=/dev/shm/started-by-eossynckit-check
start_linux() {
  local stopped=
  trap 'stopped=1' TERM   # finish starting and leave the note, even if the check fails meanwhile
  limactl start --tty=false "$linux" < /dev/null
  limactl shell --workdir / "$linux" touch "$started_note" < /dev/null
  trap - TERM
  [ -z "$stopped" ] || exit 1
}
# Only if a check started it, and no other check is using it.
stop_linux() {
  limactl shell --workdir / "$linux" bash -c '[ -e "$1" ] && flock -n ~/eossynckit-check/lock true' bash "$started_note" \
    < /dev/null 2> /dev/null || return 0
  echo; echo "Shutting down Linux"
  limactl stop "$linux" > /dev/null 2>&1 < /dev/null || echo "It didn't shut down. To do it: limactl stop $linux"
}
on_linux() {
  git archive "$before" | limactl shell --workdir / "$linux" bash -c '
    set -euo pipefail
    mkdir -p ~/eossynckit-check && cd ~/eossynckit-check
    exec 9> lock && flock 9   # one check at a time
    rm -rf new && mkdir -p new source && tar -x -C new
    rsync -rc --delete new/ source/   # leaves unchanged files alone, so that only the rest is built again
    cmake -S source -B build -DCMAKE_BUILD_TYPE=Release "$@" > /dev/null
    cmake --build build --parallel 8
    ctest --test-dir build --parallel 4 --output-on-failure --no-tests=error
  ' bash "${tag[@]}"
}
case "$(limactl list --format '{{.Status}}' "$linux" 2> /dev/null < /dev/null || true)" in
  Running) on_linux > "$linux_log" 2>&1 & linux_job=$! ;;
  Stopped) { start_linux; on_linux; } > "$linux_log" 2>&1 & linux_job=$! ;;
esac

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

if [ -n "$linux_job" ]; then
  step "Building and testing on Linux"
  result=0
  wait "$linux_job" || result=$?
  linux_job=
  cat "$linux_log"
  [ "$result" = 0 ] || { echo "The check on Linux failed." >&2; exit 1; }
  linux_checked=1
else
  echo; echo "Not tested on Linux: there is no virtual machine \"$linux\". This script says how to make one."
fi

[ "$(files)" = "$before" ] || { echo "Files changed during the check. Run it again." >&2; exit 1; }
echo "$before" > "$(git rev-parse --absolute-git-dir)/check-passed"   # read by hooks/pre-push
[ -z "$linux_checked" ] || stop_linux
echo; echo "All checks passed."
