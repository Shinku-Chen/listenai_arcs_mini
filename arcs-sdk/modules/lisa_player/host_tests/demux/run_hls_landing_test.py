#!/usr/bin/env python3
"""Replay production HLS seek with deterministic playlist IO, no network."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess

p = argparse.ArgumentParser()
p.add_argument('--output-dir', type=Path, required=True)
a = p.parse_args()
out = a.output_dir.resolve()
out.mkdir(parents=True, exist_ok=True)
tests = Path(__file__).resolve().parent
player = tests.parents[1]
sdk = player.parents[1]
source = player / 'avformat/source'
text = (source / 'avformat/demux/hls_demux.c').read_text()
start = text.index('int32_t demux_hls_seek(')
end = text.index('\n}\n', start) + 3
(out / 'hls_seek_under_test.inc').write_text(text[start:end])
cmd = shlex.split(os.environ.get('CC', 'cc')) + [
    '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
    '-fno-omit-frame-pointer']
for inc in (out, tests / 'include', source, source / 'avformat', source / 'avformat/demux',
            player, player / 'include', player / 'utils', sdk / 'system/os/inc',
            sdk / 'modules/mempool/include'):
    cmd += ['-I', str(inc)]
exe = out / 'hls_landing_test'
subprocess.run(cmd + [str(tests / 'test_hls_seek_landing.c'), '-o', str(exe)], check=True)
subprocess.run([str(exe)], check=True)
