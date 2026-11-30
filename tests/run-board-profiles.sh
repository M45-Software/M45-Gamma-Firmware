#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd -- "$(dirname -- "$0")/.." && pwd)"
test_bin="$(mktemp /tmp/m45-board-profile-test.XXXXXX)"
trap 'rm -f "$test_bin"' EXIT
cc -std=c11 -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined \
    -I"$repo_dir/main" "$repo_dir/tests/board_profile_test.c" \
    "$repo_dir/main/m45_board_profile.c" -o "$test_bin"
"$test_bin"
