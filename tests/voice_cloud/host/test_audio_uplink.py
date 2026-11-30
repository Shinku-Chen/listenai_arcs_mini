#!/usr/bin/env python3
"""使用确定性的麦克风和网络模拟运行实际 FIFO 与上传代码。

需要本机 C 编译器，可通过 CC 指定编译器及目标参数。无需开发板或网络；
本测试验证音频顺序和会话生命周期，不验证声学回声或 RTOS 调度时序。
"""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "src/server/lschat_server/voice_cloud.c"


def function(source, signature):
    start = source.index(signature)
    brace = source.index("{", start)
    depth, end = 1, brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


HARNESS = r'''
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include "voice_audio_fifo.h"
typedef unsigned TickType_t;
typedef void *TimerHandle_t;
typedef struct {
    bool vad_enable;
    const char *aue;
    unsigned inter_mode, words_cnt;
    char **words;
} session_voice_config_t;
#define SESSION_VOICE_INTER_MODE_CONTINUE 1
#define VOICE_MSG_CLOUD_SESSION_STARTING 1
#define VOICE_MSG_CLOUD_SESSION_STARTED 2
#define VOICE_MSG_CLOUD_SESSION_FINISHED 3
#define VOICE_MSG_PLAYER_TONE_COMPLETED 4
#define VOICE_PLAYER_TONE_SOURCE_DEFAULT 0
#define VOICE_PLAYER_TONE_SOURCE_WAKEUP 1
typedef struct { unsigned source; } voice_player_tone_completed_t;
#define TONE_ID_65 65
#define LSC_INVALID_STATE (-10)
#define __psram_bss__
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define pdMS_TO_TICKS(ms) (ms)
#define LOGE(...) ((void)0)
#define LOGW(...) ((void)0)
#define lisa_mem_alloc malloc
#define lisa_mem_free free
static uint8_t cloud_init_done = 1, pcm_send_en, g_voice_session_active, full_duplex;
PRODUCTION_STATE
static unsigned now, ack_delay, send_delay, duration, next_mic, produced, sent;
static unsigned tones, finished, starts, cancels, ended, peak, release_at;
static unsigned tone_complete_at, resume_at, first_send;
static bool wait_tone;
static bool wire_started, send_error, replace_during_send, replaced, vad_on_send;
static jmp_buf done;
static int voice_cloud_chat_send_audio(uint8_t *, int);
static int voice_cloud_audio_recognition_stop(void);
static void voice_audio_start_timeout(TimerHandle_t);
static int voice_audio_start(voice_start_request_t *);
static void advance(unsigned ms);
static TickType_t xTaskGetTickCount(void) { return now; }
static bool session_voice_is_started(void) { return wire_started && now >= ack_delay; }
static int voice_msg_pub(unsigned evt, void *data, unsigned len) {
    (void)data; (void)len;
    if (evt == VOICE_MSG_CLOUD_SESSION_FINISHED) finished++;
    return 0;
}
static int voice_invoke(void (*fn)(void *, uint32_t), void *data, uint32_t size) {
    fn(data, size); return 0;
}
static void voice_player_tone_stop(void) {}
static const char *app_tone_get_url(unsigned id) { assert(id == 65); return "unstable"; }
static void voice_player_play_prompt_tone_url(const char *url) { assert(url); tones++; }
static void vTaskDelay(unsigned ms) { advance(ms); }
static int ico_encode_init(void) { return 0; }
static void ico_codec_reset(void) {}
static int ico_codec_encode(int16_t *pcm, uint8_t *out, short *size) {
    memcpy(out, pcm, 640); *size = 320; return 0;
}
static int session_voice_set_config(session_voice_config_t *cfg) {
    if (cfg->words_cnt) assert(strcmp(cfg->words[0], "wake") == 0);
    return 0;
}
static int session_voice_start_async_ex(bool preserve) {
    (void)preserve; wire_started = true; starts++; return 0;
}
static int session_voice_cancel(void) { wire_started = false; cancels++; return 0; }
static int session_voice_end_audio(void) {
    assert(g_record_fifo.used == 0); ended++; return 0;
}
static int session_voice_send_audio_sync(uint8_t *data, unsigned size);
PRODUCTION_CODE

static uint8_t g_record_fifo_storage[VOICE_AUDIO_FIFO_CAPACITY];

static void start(void) {
    char word[] = "wake";
    char *words[] = {word};
    session_voice_config_t cfg = {.words = words, .words_cnt = 1};
    voice_start_request_t *request = voice_start_request_create(&cfg, false);
    assert(request);
    request->wait_wakeup_tone = wait_tone;
    memset(word, 'x', sizeof(word) - 1); /* 请求必须持有独立副本，不依赖调用方存储。 */
    assert(voice_audio_start(request) == 0);
}

static void complete_tone(unsigned source) {
    voice_player_tone_completed_t completed = {.source = source};
    voice_cloud_wakeup_tone_completed(NULL, VOICE_MSG_PLAYER_TONE_COMPLETED,
                                     &completed, sizeof(completed), NULL);
}

static void advance(unsigned ms) {
    for (unsigned i = 0; i < ms; i++) {
        now++;
        if (now >= next_mic) {
            int16_t pcm[320];
            /* 应答语期间的音频标记绝不能出现在上传数据中。 */
            for (unsigned j = 0; j < 320; j++) pcm[j] = g_wait_wakeup_tone ? -12345 : (int16_t)produced;
            if (pcm_send_en && g_voice_session_active && !g_wait_wakeup_tone) produced++;
            voice_cloud_chat_send_audio((uint8_t *)pcm, sizeof(pcm));
            if (g_wait_wakeup_tone) assert(g_record_fifo.used == 0);
            if (g_record_fifo.used > peak) peak = g_record_fifo.used;
            next_mic += 20;
        }
        if (release_at && now == release_at) voice_cloud_audio_recognition_stop();
        if (tone_complete_at && now == tone_complete_at) complete_tone(VOICE_PLAYER_TONE_SOURCE_WAKEUP);
        if (wait_tone && now == 100) complete_tone(VOICE_PLAYER_TONE_SOURCE_DEFAULT);
        if (resume_at && now == resume_at) voice_cloud_upload_audio_resume();
        if (now % 20 == 0) voice_audio_start_timeout(NULL);
        if (now >= duration) longjmp(done, 1);
    }
}

static int session_voice_send_audio_sync(uint8_t *data, unsigned size) {
    assert(session_voice_is_started());
    assert(!g_wait_wakeup_tone);
    if (sent == 0) first_send = now;
    assert(size == 640);
    int16_t frame[320]; memcpy(frame, data, size);
    unsigned samples = g_end_audio_pending && g_record_fifo.used < 640 ?
                       (unsigned)g_record_fifo.used / 2 : 320;
    for (unsigned i = 0; i < samples; i++) assert(frame[i] == (int16_t)sent);
    for (unsigned i = samples; i < 320; i++) assert(frame[i] == 0);
    sent++;
    if (vad_on_send) {
        wire_started = false;
        voice_pcm_send_disable();
        return LSC_INVALID_STATE;
    }
    if (replace_during_send && !replaced) {
        replaced = true;
        voice_cloud_chat_stop();
        start();
        produced = sent = 0;
        advance(20); /* 旧帧发送完成后的提交不能消耗这帧新数据。 */
    } else {
        advance(send_delay);
    }
    return send_error ? -1 : 0;
}

static void reset(unsigned ack, unsigned latency, unsigned run) {
    if (g_start_pending) free(g_start_pending);
    g_start_pending = NULL;
    voice_audio_fifo_init(&g_record_fifo, g_record_fifo_storage);
    g_audio_generation = g_transport_generation = 0;
    g_cloud_started = g_cancel_pending = g_end_audio_pending = g_audio_failed = false;
    g_wait_wakeup_tone = wait_tone = false;
    tone_complete_at = resume_at = first_send = 0;
    g_voice_session_active = pcm_send_en = 0;
    now = produced = sent = tones = finished = starts = cancels = ended = peak = 0;
    release_at = 0; next_mic = 20;
    wire_started = send_error = replace_during_send = replaced = vad_on_send = false;
    ack_delay = ack; send_delay = latency; duration = run;
}

static void run(void) {
    if (!setjmp(done)) voice_audio_send_task(NULL);
}

static void fifo_checks(void) {
    voice_audio_fifo_t fifo = {0};
    uint8_t fifo_storage[VOICE_AUDIO_FIFO_CAPACITY];
    voice_audio_fifo_init(&fifo, fifo_storage);
    uint8_t input[1000], out[1000], reference[32000];
    size_t used = 0;
    unsigned random = 42;
    for (unsigned step = 0; step < 5000; step++) {
        random = random * 1664525U + 1013904223U;
        size_t n = random % sizeof(input) + 1;
        memset(input, step & 255, n);
        if (random & 0x80000000U) {
            bool ok = voice_audio_fifo_write(&fifo, input, n);
            assert(ok == (n <= sizeof(reference) - used));
            if (ok) { memcpy(reference + used, input, n); used += n; }
        } else {
            if (n > used) n = used;
            assert(voice_audio_fifo_peek(&fifo, out, n) == n);
            assert(memcmp(out, reference, n) == 0);
            assert(fifo.used == used); /* 读取待发送数据后仍保留其容量占用。 */
            assert(voice_audio_fifo_commit(&fifo, fifo.epoch, n));
            used -= n; memmove(reference, reference + n, used);
        }
        assert(fifo.used == used);
    }
    uint32_t epoch = fifo.epoch;
    voice_audio_fifo_reset(&fifo);
    assert(voice_audio_fifo_write(&fifo, input, sizeof(input)));
    assert(!voice_audio_fifo_commit(&fifo, epoch, sizeof(input)));
    assert(fifo.used == sizeof(input));
}

int main(void) {
    fifo_checks();
    reset(500, 1, 1800); start(); run();
    assert(sent > 60 && tones == 0 && starts == 1 && peak >= 15360);
    reset(2000, 1, 1600); start(); run();
    assert(sent == 0 && tones == 1 && finished == 1 && cancels == 1);
    reset(0, 30, 4000); start(); run();
    assert(sent > 10 && tones == 1 && finished == 1 && peak <= 32000);
    reset(0, 1100, 1800); start(); run();
    assert(sent == 1 && tones == 1 && finished == 1); /* 网络写入阻塞。 */
    reset(500, 1, 1200); release_at = 100; start(); run();
    assert(sent == 5 && ended == 1 && tones == 0); /* 按键录音需先排空缓存，再发送结束帧。 */
    reset(2000, 1, 1600); release_at = 100; start(); run();
    assert(sent == 0 && ended == 0 && tones == 1); /* 按键松开后不再接收音频采样。 */
    reset(0, 1, 600); replace_during_send = true; start(); run();
    assert(starts == 2 && cancels == 1 && sent > 10 && tones == 0);
    reset(0, 1, 600); send_error = true; start(); run();
    assert(sent == 1 && tones == 1 && finished == 1);
    reset(0, 1, 600); vad_on_send = true; start(); run();
    assert(sent == 1 && tones == 0 && finished == 0);
    reset(500, 1, 1200); start();
    uint8_t partial[320] = {0};
    voice_cloud_chat_send_audio(partial, sizeof(partial));
    voice_cloud_audio_recognition_stop(); run();
    assert(sent == 1 && ended == 1 && tones == 0);
    reset(100, 1, 1400); wait_tone = true; tone_complete_at = 500; resume_at = 200;
    start(); run();
    assert(first_send >= 520 && sent > 40 && tones == 0 && peak <= 640);
    reset(500, 1, 1400); wait_tone = true; tone_complete_at = 100;
    start(); run();
    assert(first_send >= 500 && sent > 40 && tones == 0 && peak >= 12800);
    reset(100, 1, 1400); wait_tone = true; start(); run();
    assert(sent == 0 && tones == 0 && finished == 0 && g_record_fifo.used == 0);
    reset(100, 1, 1800); wait_tone = true; tone_complete_at = 1200;
    start(); run();
    assert(first_send >= 1220 && sent > 20 && tones == 0); /* 应答语较长，云端应答提前到达。 */
    reset(1200, 1, 1800); wait_tone = true; tone_complete_at = 500;
    start(); run();
    assert(first_send >= 1200 && sent > 20 && tones == 0); /* 从应答语结束后开始计算 1 秒等待超时。 */
    reset(3000, 1, 1800); wait_tone = true; tone_complete_at = 500;
    start(); run();
    assert(sent == 0 && tones == 1 && finished == 1 && now >= 1500);
    reset(100, 1, 600); wait_tone = true; start();
    voice_cloud_upload_audio_pause();
    complete_tone(VOICE_PLAYER_TONE_SOURCE_WAKEUP);
    assert(!pcm_send_en && !g_wait_wakeup_tone && g_record_fifo.used == 0);
    voice_cloud_upload_audio_resume(); run();
    assert(sent > 10 && tones == 0);
    reset(0, 1, 600); start();
    uint8_t pcm[640] = {0};
    voice_cloud_chat_send_audio(pcm, sizeof(pcm));
    voice_cloud_upload_audio_resume();
    assert(g_record_fifo.used == 640);
    voice_cloud_upload_audio_pause();
    voice_cloud_chat_send_audio(pcm, sizeof(pcm));
    assert(g_record_fifo.used == 0);
    voice_cloud_chat_stop_local();
    voice_cloud_upload_audio_resume();
    assert(!pcm_send_en);
    if (g_start_pending) free(g_start_pending);
    puts("PASS: FIFO randomized model + 18 uplink lifecycle/fault scenarios");
    return 0;
}
'''


def main():
    source = SOURCE.read_text(encoding="utf-8")
    state = source[source.index("static voice_audio_fifo_t g_record_fifo"):
                   source.index("static TaskHandle_t g_audio_send_task")]
    signatures = [
        "static void voice_pcm_send_disable(", "int voice_cloud_upload_audio_pause(",
        "int voice_cloud_upload_audio_resume(", "static void voice_audio_failure_notify(",
        "static void voice_cloud_wakeup_tone_completed(",
        "static bool voice_audio_fail_locked(", "static void voice_audio_fail(",
        "static void voice_audio_start_timeout(",
        "static voice_start_request_t *voice_start_request_create(",
        "static int voice_audio_start(", "static void voice_audio_send_task(",
        "int voice_cloud_chat_stop(", "int voice_cloud_chat_stop_local(",
        "int voice_cloud_chat_send_audio(", "int voice_cloud_audio_recognition_stop(",
    ]
    code = "\n".join(function(source, signature) for signature in signatures)
    harness = HARNESS.replace("PRODUCTION_STATE", state).replace("PRODUCTION_CODE", code)
    compiler = shlex.split(os.environ.get("CC", "clang" if shutil.which("clang") else "cc"))
    if os.name == "nt" and "CC" not in os.environ:
        compiler += ["--target=x86_64-pc-windows-msvc"]
    with tempfile.TemporaryDirectory(prefix="voice-uplink-") as temp:
        path = Path(temp)
        (path / "test.c").write_text(harness, encoding="utf-8")
        executable = path / ("test.exe" if os.name == "nt" else "test")
        subprocess.run(compiler + ["-std=c11", "-Wall", "-Wextra", "-Werror",
                       "-Wno-unused-parameter", "-Wno-unused-variable",
                       "-I", str(SOURCE.parent), str(path / "test.c"),
                       "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True, timeout=10)


if __name__ == "__main__":
    main()
