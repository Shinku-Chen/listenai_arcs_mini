#!/usr/bin/env python3
"""Exercise production BT dispatch/callback bodies without target radio headers."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def function(source, name):
    masked = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"',
                    lambda m: ' ' * len(m.group()), source, flags=re.S)
    match = re.search(r'^(?:static )?(?:void|bool) ' + name +
                      r'\([^;]*?\)\s*\{', masked, re.M)
    if match is None:
        raise RuntimeError(f'production function missing: {name}')
    end, depth = match.end(), 1
    while depth:
        depth += (masked[end] == '{') - (masked[end] == '}')
        end += 1
    return source[match.start():end]


def main():
    hal = (HERE.parent / 'bt_gap_event_adapter.c').read_text()
    music = (HERE.parent / 'bt_classic_media_api.c').read_text()
    bodies = ['#if BT_MUSIC_PRESENT']
    # Allow the original implementation to compile and fail on missing wakeup.
    if re.search(r'^void bt_stack_a2dp_exit_sniff\(', music, re.M):
        bodies.append(function(music, 'bt_stack_a2dp_exit_sniff'))
    bodies.append(function(music, 'bt_stack_a2dp_send_media_handle'))
    bodies.append('#endif')
    table = hal.split('const bt_gap_cb_t bt_stack_classic_gap_cb =', 1)[1].split('};', 1)[0]
    for event in ('conn_ind', 'disc_ind', 'sniff_change_ind', 'event_cmp'):
        name = re.search(r'\.cb_bt_' + event + r'\s*=\s*(\w+)', table)[1]
        if name.endswith('_handle'):
            bodies.append(function(hal, name))
        bodies.append(f'#define notify_{event} {name}')
    task = (HERE.parent / 'bt_task_classic.c').read_text()
    block = task.split('case BT_OS_A2DP_START_EVT:', 1)[1].split('case BT_OS_A2DP_DISCONNECT_EVT:', 1)[0]
    bodies.append('#if BT_MUSIC_PRESENT\n'
                  'static void dispatch_start(btos_event_t *event) {\n'
                  'switch(0) { case 0:\n' + block + '\n}\n}\n#endif')
    with tempfile.TemporaryDirectory(prefix='a2dp-sniff-') as tmp:
        out = Path(tmp)
        (out / 'production.inc').write_text('\n\n'.join(bodies))
        for music_present in (1, 0):
            binary = out / f'test_a2dp_sniff_{music_present}'
            subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra',
                            '-Werror', '-Wno-unused-function', '-Wno-unused-const-variable',
                            f'-DBT_MUSIC_PRESENT={music_present}', '-I', str(out),
                            str(HERE / 'test_a2dp_sniff.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    main()
