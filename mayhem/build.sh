#!/usr/bin/env bash
#
# mayhem/build.sh — build fetch's fuzz targets and its own test suite.
#
# fetch is one C file (fetch.c) built by a plain Makefile. Its functions are static and main() owns
# the flow, so every target is a file-input launcher (mayhem/fetch_launcher.c) that includes fetch.c
# with main renamed (as upstream's tests/shared.c does) and runs the real main once per input.
# Each launcher is the WHOLE program (fetch.c is in the same TU), compiled with ASan+UBSan (halting),
# SanCov (-fsanitize=fuzzer-no-link, so Mayhem sees edges) and DWARF 3.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH

: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
export SANITIZER_FLAGS DEBUG_FLAGS CC CXX MAYHEM_JOBS COVERAGE_FLAGS

cd "$SRC"

# 1) The project's own build + unit-test binary, with NORMAL flags (the oracle for mayhem/test.sh):
#    ./fetch (used by tests/posix.py) and tests/shared. Both paths are gitignored upstream.
make -j"$MAYHEM_JOBS" CC="$CC" CFLAGS="-O2 $COVERAGE_FLAGS" LDFLAGS="$COVERAGE_FLAGS" fetch tests/shared

# 2) Fuzz targets: one launcher binary per input surface. The trailing DEBUG_FLAGS make -gdwarf-3 win
#    over the -g in the base SANITIZER_FLAGS.
FUZZ_CFLAGS="$SANITIZER_FLAGS -fsanitize=fuzzer-no-link $DEBUG_FLAGS -O1"
LSAN_OFF=""
case " $SANITIZER_FLAGS " in
  *address*)
    $CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c mayhem/lsan_off.cc -o mayhem/lsan_off.o
    LSAN_OFF=mayhem/lsan_off.o ;;
esac
VERSION_STR="$(cat VERSION)"
mode=0
for t in config logo fastfetch cli mouse; do
  mode=$((mode + 1))
  # shellcheck disable=SC2086
  $CC $FUZZ_CFLAGS -DFETCH_FUZZ_MODE=$mode \
      -DFETCH_VERSION="\"$VERSION_STR\"" -DFETCH_CODENAME='"mayhem"' \
      -DFETCH_ARCH='"x86_64"' -DFETCH_OS='"Linux"' \
      mayhem/fetch_launcher.c $LSAN_OFF -lm -o "$SRC/fetch_fuzz_$t"
done
ls -l "$SRC"/fetch_fuzz_*
