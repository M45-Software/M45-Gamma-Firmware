#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

ota_test_dir="$(mktemp -d)"
trap 'rm -rf "$ota_test_dir"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
    -Itests/stubs -Imain main/m45_ota_image.c tests/ota_image_test.c \
    -o "$ota_test_dir/ota-image-test"
"$ota_test_dir/ota-image-test" "$@"
