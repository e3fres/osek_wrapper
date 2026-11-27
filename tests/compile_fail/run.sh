#!/usr/bin/env bash
# Compile-time configuration checks: every case under tests/compile_fail/<case>/
# must FAIL to compile os_config.c, with expect.txt found in the compiler output.
# The valid scenario configurations must compile (control).
set -uo pipefail
CC="${CC:-cc}"
OSEK=components/osek
fail=0

compile() { # cfg_dir
    "$CC" -std=c11 -fsyntax-only -I"$1" -I"$OSEK/include" -I"$OSEK/src" "$OSEK/src/os_config.c" 2>&1
}

for dir in tests/scenarios/cfg_empty tests/scenarios/cfg_tasks; do
    if out=$(compile "$dir"); then
        echo "ok    control $dir compiles"
    else
        echo "FAIL  control $dir does not compile:"; echo "$out"; fail=1
    fi
done

for dir in tests/compile_fail/*/; do
    name=$(basename "$dir")
    expect=$(cat "$dir/expect.txt")
    if out=$(compile "$dir"); then
        echo "FAIL  $name compiled, expected an error"; fail=1
    elif grep -qF -- "$expect" <<<"$out"; then
        echo "ok    $name: $expect"
    else
        echo "FAIL  $name failed with an unexpected message:"; echo "$out"; fail=1
    fi
done
exit $fail
