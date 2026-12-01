#!/usr/bin/env bash
set -euo pipefail
repo_dir="$(cd -- "$(dirname -- "$0")/.." && pwd)"
test_bin="$(mktemp /tmp/m45-board-profile-test.XXXXXX)"
trap 'rm -f "$test_bin"' EXIT
for board in 0.11 2.2 102 201 202 203 204 205 207 302 303 400 401 402 403 600 601 602 603 650 701 702 801 1201 1300; do
    cc -std=c11 -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined \
        "-DM45_FIRMWARE_BOARD_VERSION=\"$board\"" \
        -I"$repo_dir/main" "$repo_dir/tests/board_profile_test.c" \
        "$repo_dir/main/m45_board_profile.c" -o "$test_bin"
    "$test_bin"
done
