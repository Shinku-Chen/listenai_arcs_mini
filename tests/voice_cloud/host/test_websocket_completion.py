#!/usr/bin/env python3
"""验证实际 WebSocket 队列、完成回调及 LSChat 同步发送逻辑。"""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

from test_audio_uplink import ROOT, function


HARNESS = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
typedef int lisa_ws_err_e;
typedef int lisa_err_t;
typedef int noPollConn;
typedef int lisa_mutex_t;
typedef void (*lisa_ws_send_complete_t)(int, void *);
#define LISA_WS_OK 0
#define LISA_WS_COMMON_ERR (-1)
#define LISA_OK 0
#define LSC_OK 0
#define LSC_ERR (-1)
#define LSC_INVALID_STATE (-2)
#define LSC_NO_MEM (-3)
#define LISA_WAIT_FOREVER UINT32_MAX
#define LISA_WS_BIN 1
#define WS_SEND_RETRY_COUNT 3
#define WS_SEND_RETRY_DELAY 1
#define AUDIO_SEND_DATA_MAX_SIZE 2560
#define LISA_NLOGE(...) ((void)0)
typedef int lisa_ws_data_type_e;
PRODUCTION_MSG
typedef struct { lisa_ws_msg_t msgs[4]; unsigned count; } lisa_queue_t;
typedef struct { bool ws_conn; lisa_queue_t *tx_msg_queue; lisa_mutex_t *tx_lock; bool tx_accepting; } lisa_ws_t;
static unsigned allocations, callbacks;
static int locked, result, socket_result;
static bool drop_while_waiting, core_locked;
static void *lisa_mem_alloc(size_t n) { void *p = malloc(n); if (p) allocations++; return p; }
static void lisa_mem_free(void *p) { if (p) allocations--; free(p); }
static int lisa_mutex_lock(lisa_mutex_t *m, unsigned timeout) {
    (void)m; (void)timeout; assert(!locked); locked++; return 0;
}
static void lisa_mutex_unlock(lisa_mutex_t *m) { (void)m; assert(locked); locked--; }
static int lisa_queue_push(lisa_queue_t *q, const void *p, size_t n, unsigned timeout) {
    (void)timeout; assert(locked && n == sizeof(lisa_ws_msg_t));
    if (q->count == 4) return -1;
    memcpy(&q->msgs[q->count++], p, n); return 0;
}
static int lisa_queue_pop(lisa_queue_t *q, void *p, size_t n, unsigned timeout) {
    (void)timeout; assert(n == sizeof(lisa_ws_msg_t));
    if (!q->count) return -1;
    memcpy(p, q->msgs, n); q->count--;
    memmove(q->msgs, q->msgs + 1, q->count * n); return 0;
}
static int nopoll_conn_pending_write_bytes(noPollConn *c) { (void)c; return 0; }
static void nopoll_conn_complete_pending_write(noPollConn *c) { (void)c; }
static void nopoll_sleep(unsigned ms) { (void)ms; }
static int lisa_websocket_msg_send(noPollConn *c, lisa_ws_msg_t *msg) {
    (void)c; assert(msg->m_size == 40 && msg->m_type == LISA_WS_BIN);
    return socket_result;
}
PRODUCTION_WS
static lisa_queue_t queue;
static lisa_mutex_t mutex;
static lisa_ws_t ws = {true, &queue, &mutex, true};
typedef struct { bool given; } lisa_semaphore_t;
typedef struct { void *ss; } session_voice_t;
static session_voice_t session;
static session_voice_t *g_session_voice_obj = &session;
static bool started = true;
static bool session_voice_is_started(void) { return started; }
static lisa_semaphore_t *lisa_semaphore_create(unsigned n) { (void)n; return calloc(1, sizeof(lisa_semaphore_t)); }
static void lisa_semaphore_reset(lisa_semaphore_t *s) { s->given = false; }
static void lisa_semaphore_give(lisa_semaphore_t *s) { s->given = true; }
static void lisa_semaphore_delete(lisa_semaphore_t *s) { free(s); }
static int lisa_semaphore_take(lisa_semaphore_t *s, unsigned timeout) {
    assert(!core_locked && timeout == LISA_WAIT_FOREVER);
    if (drop_while_waiting) lisa_websocket_tx_discard(&ws);
    else lisa_websocket_msg_send_proc(&ws, NULL);
    assert(s->given); return 0;
}
static int session_send_bin_with_callback(void *ss, const uint8_t *data, unsigned size,
                                         lisa_ws_send_complete_t cb, void *user) {
    (void)ss; core_locked = true;
    int ret = lisa_ws_send_binary_with_callback(&ws, data, size, cb, user);
    core_locked = false; return ret;
}
PRODUCTION_SYNC
static void completed(int r, void *user) {
    assert(user == &callbacks && !locked); callbacks++; result = r;
}
int main(void) {
    uint8_t frame[40] = {0};
    assert(lisa_ws_send_binary_with_callback(&ws, frame, 40, completed, &callbacks) == 0);
    assert(callbacks == 0 && allocations == 1); /* 入队成功不代表发送完成。 */
    lisa_websocket_msg_send_proc(&ws, NULL);
    assert(callbacks == 1 && result == 0 && allocations == 0);
    socket_result = -1;
    assert(lisa_ws_send_binary_with_callback(&ws, frame, 40, completed, &callbacks) == 0);
    lisa_websocket_msg_send_proc(&ws, NULL);
    assert(callbacks == 2 && result != 0 && allocations == 0);
    for (int i = 0; i < 4; i++)
        assert(lisa_ws_send_binary_with_callback(&ws, frame, 40, completed, &callbacks) == 0);
    assert(lisa_ws_send_binary_with_callback(&ws, frame, 40, completed, &callbacks) != 0);
    assert(callbacks == 2 && allocations == 4);
    lisa_websocket_tx_discard(&ws);
    assert(callbacks == 6 && result != 0 && allocations == 0 && !ws.tx_accepting);
    assert(lisa_ws_send_binary_with_callback(&ws, frame, 40, completed, &callbacks) != 0);
    assert(callbacks == 6 && allocations == 0);
    ws.ws_conn = true; ws.tx_accepting = true; socket_result = 0;
    assert(session_voice_send_audio_sync(frame, 40) == 0 && allocations == 0);
    socket_result = -1;
    assert(session_voice_send_audio_sync(frame, 40) == LSC_ERR && allocations == 0);
    socket_result = 0; drop_while_waiting = true;
    assert(session_voice_send_audio_sync(frame, 40) == LSC_ERR && allocations == 0);
    started = false;
    assert(session_voice_send_audio_sync(frame, 40) == LSC_INVALID_STATE);
    puts("PASS: WebSocket completion, queue failure, disconnect, LSChat wait outside core lock");
}
'''


def main():
    ws = (ROOT / "arcs-sdk/components/lisa_websocket/lisa_websocket.c").read_text(encoding="utf-8")
    voice = (ROOT / "modules/lschat/src/sessions/session_voice.c").read_text(encoding="utf-8")
    msg = ws[ws.index("typedef struct {"):ws.index("} lisa_ws_msg_t;") + len("} lisa_ws_msg_t;")]
    ws_code = "\n".join(function(ws, s) for s in [
        "static void lisa_websocket_msg_complete(", "static void lisa_websocket_tx_discard(",
        "static int lisa_websocket_msg_enqueue(", "static int lisa_websocket_msg_send_proc(",
        "lisa_ws_err_e lisa_ws_send_binary_with_callback(",
    ])
    struct_end = voice.index("} session_voice_audio_write_t;") + len("} session_voice_audio_write_t;")
    struct_start = voice.rfind("typedef struct {", 0, struct_end)
    sync = voice[struct_start:struct_end] + "\n" + "\n".join(function(voice, s) for s in [
        "static void session_voice_audio_written(", "int session_voice_send_audio_sync(",
    ])
    code = HARNESS.replace("PRODUCTION_MSG", msg).replace("PRODUCTION_WS", ws_code).replace("PRODUCTION_SYNC", sync)
    compiler = shlex.split(os.environ.get("CC", "clang" if shutil.which("clang") else "cc"))
    if os.name == "nt" and "CC" not in os.environ:
        compiler += ["--target=x86_64-pc-windows-msvc"]
    with tempfile.TemporaryDirectory(prefix="ws-completion-") as temp:
        path = Path(temp)
        (path / "test.c").write_text(code, encoding="utf-8")
        exe = path / ("test.exe" if os.name == "nt" else "test")
        subprocess.run(compiler + ["-std=c11", "-Wall", "-Wextra", "-Werror",
                                  str(path / "test.c"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True, timeout=10)


if __name__ == "__main__":
    main()
