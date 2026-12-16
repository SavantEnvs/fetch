#!/usr/bin/env bash
#
# mayhem/test.sh — RUN fetch's own test suite (built by mayhem/build.sh with normal flags):
#   tests/shared    — C unit tests (bounds of the info block, logo point cloud, UTF-8, sanitising)
#   tests/posix.py  — end-to-end tests of ./fetch (config, logo.txt, fastfetch stub, CLI, mouse input),
#                     each asserting on fetch's rendered output.
# Counts come from each suite's own summary lines; a missing line is a failure.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
cd "$SRC"

emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

passed=0 failed=0 skipped=0

# 1) C unit tests: one case, passes only on its own "passed" summary line.
if [ ! -x tests/shared ]; then
  echo "tests/shared missing — build.sh did not build it" >&2
  failed=$((failed + 1))
else
  out=$(./tests/shared 2>&1); echo "$out"
  if grep -qx 'Shared unit tests: passed' <<<"$out"; then passed=$((passed + 1)); else failed=$((failed + 1)); fi
fi

# 2) End-to-end unittest suite against ./fetch. Parse "Ran N tests" and the OK/FAILED line.
if [ ! -x ./fetch ]; then
  echo "./fetch missing — build.sh did not build it" >&2
  failed=$((failed + 1))
else
  out=$(python3 tests/posix.py -v 2>&1); echo "$out"
  ran=$(sed -n 's/^Ran \([0-9]\+\) tests\?.*/\1/p' <<<"$out" | tail -1)
  if [ -z "$ran" ] || [ "$ran" -eq 0 ]; then
    echo "posix.py: no 'Ran N tests' summary" >&2
    failed=$((failed + 1))
  else
    f=$(grep -oE 'failures=[0-9]+' <<<"$out" | tail -1 | cut -d= -f2); f=${f:-0}
    e=$(grep -oE 'errors=[0-9]+' <<<"$out" | tail -1 | cut -d= -f2); e=${e:-0}
    s=$(grep -oE 'skipped=[0-9]+' <<<"$out" | tail -1 | cut -d= -f2); s=${s:-0}
    if ! grep -qE '^OK( |$)' <<<"$out" && [ $((f + e)) -eq 0 ]; then f=1; fi
    failed=$((failed + f + e)); skipped=$((skipped + s))
    passed=$((passed + ran - f - e - s))
  fi
fi

emit_ctrf "fetch-shared+posix-unittest" "$passed" "$failed" "$skipped"
