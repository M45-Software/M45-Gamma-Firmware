#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd -- "$(dirname -- "$0")/.." && pwd)"
test_bin="$(mktemp /tmp/m45-aux-thermal-test.XXXXXX)"
trap 'rm -f "$test_bin"' EXIT
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DM45_FIRMWARE_BOARD_VERSION='"702"' \
    -I"$repo_dir/tests/hardware_read_stubs" -I"$repo_dir/tests/diagnostic_stubs" -I"$repo_dir/main" \
    "$repo_dir/tests/aux_thermal_test.c" "$repo_dir/main/m45_board_profile.c" -lm -o "$test_bin"
"$test_bin"
