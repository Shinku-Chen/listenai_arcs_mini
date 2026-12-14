#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
player_dir=$(CDPATH= cd -- "$script_dir/../.." && pwd)
build_dir=${TMPDIR:-/tmp}/lisa-player-http-host-tests
cc=${CC:-cc}

mkdir -p "$build_dir"
"$cc" -std=c11 -Wall -Wextra -Werror \
	-I"$player_dir/stream" \
	"$script_dir/test_http_recv_control.c" \
	-o "$build_dir/test_http_recv_control"
"$build_dir/test_http_recv_control"
