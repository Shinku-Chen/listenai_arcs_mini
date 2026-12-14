#!/bin/sh
set -eu

test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
sdk_root=$(CDPATH= cd -- "$test_dir/../../../.." && pwd)
tmp_bin=$(mktemp "${TMPDIR:-/tmp}/lisa-dns-test.XXXXXX")
trap 'rm -f "$tmp_bin"' EXIT

cc -std=c11 -Wall -Wextra -Werror -Wno-unused-parameter \
    -I "$sdk_root/system/os/inc" -I "$sdk_root/system" \
    -I "$sdk_root/modules/lisa_player/utils" \
    "$test_dir/test_dns_cache.c" -o "$tmp_bin"
"$tmp_bin"
