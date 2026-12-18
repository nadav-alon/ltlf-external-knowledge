#!/usr/bin/env bash
# run-sweep.sh refuses an OUT_DIR outside the clone, under /tmp, or under
# $TMPDIR, naming the constraint and the path, before it configures or builds
# anything. The /tmp case needs a writable /tmp and is skipped otherwise. It
# also checks that a clone with no build/ gets past configuring.
# Run by ctest.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
work="$(mktemp -d "${TMPDIR:-/tmp}/ek_run_sweep.XXXXXX")"
fake=""
fakeroot="$(cd "$here/.." && pwd -P)/build/ek-run-sweep-fresh-$$"
trap 'rm -rf "$work" ${fake:+"$fake"} "$fakeroot"' EXIT

# A cmake stub that records being run: every refusal must come before it.
mkdir "$work/bin"
printf '#!/bin/sh\ntouch "%s/cmake-ran"\n' "$work" > "$work/bin/cmake"
chmod +x "$work/bin/cmake"

# expect_refused LOG CONSTRAINT PATH: the run that wrote LOG was refused with
# a message naming CONSTRAINT and PATH, PATH was not created, cmake never ran.
expect_refused() {
  local log="$1" constraint="$2" path="$3"
  [[ "$rc" -ne 0 ]] || { echo "an OUT_DIR was accepted: $constraint"; exit 1; }
  grep -qF "$constraint" "$log" || { echo "error does not name the constraint: $constraint"; cat "$log"; exit 1; }
  grep -qF "$path" "$log" || { echo "error does not name the path"; cat "$log"; exit 1; }
  [[ ! -e "$path" ]] || { echo "the refused OUT_DIR was created"; exit 1; }
  [[ ! -e "$work/cmake-ran" ]] || { echo "refusal came after configuring"; exit 1; }
}

# Never created, and independent of TMPDIR (ctest points it inside the clone).
outside="/nonexistent/ek-run-sweep-$$/sweep-dry"
rc=0
PATH="$work/bin:$PATH" bash "$here/run-sweep.sh" "$outside" > "$work/out.log" 2>&1 || rc=$?
expect_refused "$work/out.log" "inside the repository" "$outside"

# An OUT_DIR under /tmp passes the inside-the-repo check only when the clone
# itself is under /tmp, so run a copy of the script from a fake clone there.
# The copy relies on every check before the /tmp refusal needing nothing else
# from a clone; a check that reads the tree must not move above it.
if fake="$(mktemp -d /tmp/ek_run_sweep_clone.XXXXXX 2>/dev/null)"; then
  mkdir "$fake/scripts"
  cp "$here/run-sweep.sh" "$fake/scripts/"
  rc=0
  PATH="$work/bin:$PATH" bash "$fake/scripts/run-sweep.sh" "$fake/sweep" > "$work/tmp.log" 2>&1 || rc=$?
  expect_refused "$work/tmp.log" "must not resolve under /tmp" "$(realpath -m "$fake/sweep")"
else
  fake=""
  echo "skip: /tmp not writable"
fi

# An OUT_DIR inside the clone but under $TMPDIR is refused as well.
repo="$(cd "$here/.." && pwd -P)"
tmpd="$repo/build/ek-run-sweep-tmpdir-$$"
rc=0
TMPDIR="$tmpd" PATH="$work/bin:$PATH" bash "$here/run-sweep.sh" "$tmpd/sweep" > "$work/tmpdir.log" 2>&1 || rc=$?
expect_refused "$work/tmpdir.log" 'must not resolve under $TMPDIR' "$tmpd/sweep"

# A clone with no build/ gets past configuring: the cmake log is written. The
# fake clone sits under the repo's build/ (not /tmp, not $TMPDIR) so its OUT_DIR
# passes the checks; the stub cmake builds nothing, so the run ends at the
# missing bench, after the point where the log is written.
mkdir -p "$fakeroot/scripts" "$fakeroot/spot/bin"
cp "$here/run-sweep.sh" "$fakeroot/scripts/"
printf '#!/bin/sh\n' > "$fakeroot/spot/bin/ltlfsynt"
chmod +x "$fakeroot/spot/bin/ltlfsynt"
rc=0
env -u TMPDIR SPOT_ROOT="$fakeroot/spot" PATH="$work/bin:$PATH" \
  bash "$fakeroot/scripts/run-sweep.sh" > "$work/fresh.log" 2>&1 || rc=$?
[[ $rc -ne 0 ]] || { echo "fresh-clone run unexpectedly succeeded"; exit 1; }
[[ -f "$fakeroot/build/release.cmake.log" ]] || { echo "no cmake log in a clone without build/"; cat "$work/fresh.log"; exit 1; }

# A bench that exits non-zero: with sweep.json written (a finished sweep with a
# finding, exit 3, or a fail-kind cell, exit 4) the report is still built and the script exits with the
# bench's status; any other status, a truncated file, or no sweep.json aborts
# before the report and leaves an earlier sweep.json untouched.
mkdir -p "$fakeroot/build/release"
# stub_bench RC WRITE: a bench that exits RC, writing --out first when WRITE=1.
stub_bench() {
  printf '#!/bin/bash\nfor a; do case $a in --out=*) o=${a#--out=};; esac; done\n[[ %s == 1 ]] && echo "{}" > "$o"\nexit %s\n' "$2" "$1" \
    > "$fakeroot/build/release/ltlf-ek-bench"
  chmod +x "$fakeroot/build/release/ltlf-ek-bench"
}
printf 'import sys\nprint("REPORT")\n' > "$fakeroot/scripts/sweep_report.py"
run_fake() {
  rc=0
  rm -f "$fakeroot/build/benchout/sweep/report.md"
  env -u TMPDIR SPOT_ROOT="$fakeroot/spot" PATH="$work/bin:$PATH" \
    bash "$fakeroot/scripts/run-sweep.sh" > "$work/fake.log" 2>&1 || rc=$?
}
report="$fakeroot/build/benchout/sweep/report.md"
for code in 3 4; do
  stub_bench "$code" 1; run_fake
  [[ $rc -eq $code ]] || { echo "finished sweep, bench $code: exit $rc"; cat "$work/fake.log"; exit 1; }
  [[ -s "$report" ]] || { echo "no report.md after bench exit $code"; exit 1; }
done
mkdir -p "$(dirname "$report")"
echo '{"earlier":1}' > "$fakeroot/build/benchout/sweep/sweep.json"
for code in 1; do
  stub_bench "$code" 1; run_fake
  [[ $rc -eq $code ]] || { echo "bench $code: exit $rc"; cat "$work/fake.log"; exit 1; }
  [[ ! -e "$report" ]] || { echo "report built after bench exit $code"; exit 1; }
done
stub_bench 1 0; run_fake
[[ $rc -eq 1 ]] || { echo "unfinished sweep: exit $rc, want 1"; exit 1; }
[[ ! -e "$report" ]] || { echo "report built for a sweep that did not finish"; exit 1; }
grep -q earlier "$fakeroot/build/benchout/sweep/sweep.json" || { echo "an aborted run lost the earlier sweep.json"; exit 1; }
# A truncated JSON with exit 3 or 4 is not a finished sweep.
printf '#!/bin/bash\nfor a; do case $a in --out=*) o=${a#--out=};; esac; done\necho "{" > "$o"\nexit 3\n' \
  > "$fakeroot/build/release/ltlf-ek-bench"
run_fake
[[ $rc -eq 3 && ! -e "$report" ]] || { echo "truncated sweep: rc=$rc"; exit 1; }
printf '#!/bin/bash\nfor a; do case $a in --out=*) o=${a#--out=};; esac; done\necho "{" > "$o"\nexit 4\n' \
  > "$fakeroot/build/release/ltlf-ek-bench"
run_fake
[[ $rc -eq 4 && ! -e "$report" ]] || { echo "truncated sweep, bench 4: rc=$rc"; exit 1; }
stub_bench 0 1; run_fake
[[ $rc -eq 0 && -s "$report" ]] || { echo "clean sweep: exit $rc"; cat "$work/fake.log"; exit 1; }
