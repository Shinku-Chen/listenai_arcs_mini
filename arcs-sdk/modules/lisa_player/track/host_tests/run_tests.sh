#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
build_dir=${TMPDIR:-/tmp}/arcs-track-fade-host-tests
cc=${CC:-cc}

mkdir -p "$build_dir"
"$cc" -std=c11 -Wall -Wextra -Werror \
	-I"$script_dir/.." \
	"$script_dir/test_arcs_track_fade.c" \
	-o "$build_dir/test_arcs_track_fade"
"$build_dir/test_arcs_track_fade"

"$cc" -std=c11 -Wall -Wextra -Werror \
	-I"$script_dir/.." \
	"$script_dir/test_arcs_track_start.c" \
	-o "$build_dir/test_arcs_track_start"
"$build_dir/test_arcs_track_start"
