#!/usr/bin/env python3
"""Compile the actual close-path LWIP_SO_LINGER block with host mocks.

Usage: python3 run_host_test.py [path/to/api_msg.c]
Defaults to lwip-2.2.0/src/api/api_msg.c relative to this script, not cwd.
This is only a branch-level host test, NOT device/network/firmware validation.
Requires Python 3 and a host C compiler named cc; all artifacts are temporary.
"""

import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


PREFIX = r'''
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#define LWIP_SO_LINGER 1
#define ERR_OK 0
#define ERR_WOULDBLOCK -7
typedef int32_t s32_t;
struct tcp_pcb { void *unsent; void *unacked; };
struct api_msg { struct { struct { uint32_t time_started; } sd; } msg; };
struct netconn {
  int linger;
  struct { struct tcp_pcb *tcp; } pcb;
  struct api_msg *current_msg;
};
static int abort_calls, close_calls;
static uint32_t sys_now(void) { return 0; }
static int netconn_is_nonblocking(struct netconn *conn) { (void)conn; return 0; }
static void tcp_abort(struct tcp_pcb *pcb) { (void)pcb; abort_calls++; }
static int tcp_close(struct tcp_pcb *pcb) { (void)pcb; close_calls++; return ERR_OK; }
static int check(int linger, int pending, int expect_abort, int expect_close, int expect_wait) {
  int data;
  struct tcp_pcb pcb = {pending == 1 ? &data : NULL, pending == 2 ? &data : NULL};
  struct api_msg msg = {0};
  struct netconn storage = {.linger = linger, .pcb.tcp = &pcb, .current_msg = &msg};
  struct netconn *conn = &storage;
  struct tcp_pcb *tpcb = &pcb;
  int err = ERR_OK;
  int linger_wait_required = 0;
  abort_calls = close_calls = 0;
'''

# The extracted block ends with the condition guarding this real close call.
SUFFIX = r'''
  { err = tcp_close(tpcb); }
  int ok = abort_calls == expect_abort && close_calls == expect_close &&
           err == ERR_OK && linger_wait_required == expect_wait;
  printf("%s linger=%d pending=%s: abort=%d close=%d err=%d wait=%d "
         "(expected abort=%d close=%d err=0 wait=%d)\n",
         ok ? "PASS" : "FAIL", linger,
         pending == 1 ? "unsent" : pending == 2 ? "unacked" : "none",
         abort_calls, close_calls, err, linger_wait_required,
         expect_abort, expect_close, expect_wait);
  return !ok;
}
int main(void) {
  int failures = 0;
  failures += check(0, 0, 1, 0, 0);
  failures += check(0, 1, 1, 0, 0);
  failures += check(0, 2, 1, 0, 0);
  failures += check(-1, 0, 0, 1, 0);
  failures += check(-1, 1, 0, 1, 0);
  failures += check(-1, 2, 0, 1, 0);
  failures += check(1, 0, 0, 1, 0);
  failures += check(1, 1, 0, 1, 1);
  failures += check(1, 2, 0, 1, 1);
  printf("%d/9 cases passed\n", 9 - failures);
  return failures ? 1 : 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "source", nargs="?", type=Path,
        default=Path(__file__).resolve().parents[2] / "lwip-2.2.0/src/api/api_msg.c",
        help="actual api_msg.c to test (accepts an unmodified baseline)",
    )
    source = parser.parse_args().source.resolve()
    text = source.read_text()
    anchor = text.index("/* Try to close the connection */")
    start = text.index("#if LWIP_SO_LINGER", anchor)
    marker = "#endif /* LWIP_SO_LINGER */"
    end = text.index(marker, start) + len(marker)
    block = text[start:end]
    print(f"Source: {source}", flush=True)
    print("Scope: branch-level host mocks only; NOT device validation.", flush=True)
    with TemporaryDirectory(prefix="lwip-linger-host-") as directory:
        temp = Path(directory)
        harness = temp / "linger.c"
        binary = temp / "linger-test"
        harness.write_text(PREFIX + block + "\n" + SUFFIX)
        subprocess.run(
            ["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
             str(harness), "-o", str(binary)],
            cwd=temp, check=True,
        )
        return subprocess.run([str(binary)], cwd=temp).returncode


if __name__ == "__main__":
    raise SystemExit(main())
