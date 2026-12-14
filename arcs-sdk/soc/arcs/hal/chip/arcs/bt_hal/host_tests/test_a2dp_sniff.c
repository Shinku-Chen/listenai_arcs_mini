#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BT_STACK_PRESENT 1
#define BT_STATE_OPENED 2
#define BT_STACK_CLASSIC_SOURCE 1
#define BT_STACK_CLASSIC_SINK 0
#define BT_ACTIVE_MODE 0
#define BT_SNIFF_MODE 2
#define BT_GAP_ERR_COMMAND_DISALLOWED 0x0c
#define CLOGD(...) ((void)0)
#define CLOGI(...) ((void)0)
#define CLOGW(...) ((void)0)
enum bt_gapc_operation { BT_GAPC_SET_EXIT_SNIFF = 0x48, BT_GAPC_DISCONNECT = 0x40 };
typedef struct { uint8_t addr[6]; } gap_bdaddr_t;
typedef struct {
    uint8_t bt_open, bt_role, bt_classic_connected, bt_classic_conidx;
    uint8_t bt_classic_sniff_mode;
#if BT_MUSIC_PRESENT
    uint8_t bt_music_sniff_exit_pending;
#endif
} bt_stack_if_env_tag_t;
typedef struct { uint8_t conidx; } bt_a2dp_start_info_t;
typedef struct { uint8_t param[1]; } btos_msg_t;
typedef struct { btos_msg_t *msg_body; } btos_event_t;

static bt_stack_if_env_tag_t env;
static uint32_t btos_protect(void) { return 0; }
static void btos_unprotect(uint32_t state) { (void)state; }
static unsigned exits, sends, returns, starts, callbacks;
static uint8_t media[16];
static char order[64];
static unsigned order_len;
static bt_stack_if_env_tag_t *bt_stack_if_get_env(void) { return &env; }
static void record(char action) { order[order_len++] = action; }
static void bt_gap_exit_sniff(uint8_t conidx)
{
    assert(conidx == env.bt_classic_conidx);
    exits++;
    record('W');
}
static void app_a2dp_send_media_to_peer(uint8_t conidx, uint8_t frames,
                                        uint16_t len, uint8_t *data)
{
    assert(conidx == 3 || conidx == 4);
    assert(frames == 1 && len == sizeof(media) && data == media);
    sends++;
    record('M');
}
static void media_rsp(uint8_t conidx, uint8_t *data, uint16_t status)
{
    assert(conidx == 3 && data == media && status == BT_GAP_ERR_COMMAND_DISALLOWED);
    returns++;
}
static const struct { void (*cb_a2dp_media_rsp)(uint8_t, uint8_t *, uint16_t); }
    bt_a2dp_cb = {media_rsp};
static void app_a2dp_start(uint8_t conidx)
{
    assert(conidx == 3);
    starts++;
    record('S');
}
static void bt_stack_classic_conn_ind(uint8_t idx, uint16_t hdl, gap_bdaddr_t *addr)
{
    (void)hdl; (void)addr;
    callbacks++;
    env.bt_classic_connected = 1;
    env.bt_classic_conidx = idx;
}
static void bt_stack_classic_disc_ind(uint8_t idx, uint16_t hdl, uint16_t reason)
{
    (void)idx; (void)hdl; (void)reason;
    callbacks++;
    env.bt_classic_connected = 0;
}
static void bt_stack_sniff_change_ind(uint8_t idx, uint8_t status, uint8_t mode,
                                       uint16_t interval)
{
    (void)idx; (void)interval;
    callbacks++;
    if(env.bt_classic_connected && env.bt_open == BT_STATE_OPENED && status == 0)
        env.bt_classic_sniff_mode = mode;
}
static void bt_stack_classic_gap_event_cmp(enum bt_gapc_operation op, uint16_t status)
{
    (void)op; (void)status;
    callbacks++;
}

#include "production.inc"

static void reset(void)
{
    memset(&env, 0, sizeof(env));
    env.bt_open = BT_STATE_OPENED;
    env.bt_role = BT_STACK_CLASSIC_SOURCE;
    env.bt_classic_connected = 1;
    env.bt_classic_conidx = 3;
    env.bt_classic_sniff_mode = BT_SNIFF_MODE;
    exits = sends = returns = starts = callbacks = order_len = 0;
    memset(order, 0, sizeof(order));
}
static void send_packet(uint8_t idx)
{
#if BT_MUSIC_PRESENT
    assert(bt_stack_a2dp_send_media_handle(idx, 1, sizeof(media), media));
#else
    (void)idx;
#endif
}

int main(void)
{
#if BT_MUSIC_PRESENT
    reset();
    /* Retained stream resumes without another A2DP START: wake before data. */
    send_packet(3);
    assert(exits == 1 && sends == 1 && starts == 0);
    assert(strcmp(order, "WM") == 0);
    for(unsigned i = 0; i < 4; i++) send_packet(3);
    assert(exits == 1 && sends == 5); /* Async wake still pending. */
    notify_event_cmp(BT_GAPC_SET_EXIT_SNIFF, 3 << 8);
    send_packet(3);
    assert(exits == 1); /* Command acceptance does not mean Active yet. */
    notify_sniff_change_ind(3, 0, BT_ACTIVE_MODE, 0);
    send_packet(3);
    assert(exits == 1);
    notify_sniff_change_ind(3, 0, BT_SNIFF_MODE, 800);
    send_packet(3);
    assert(exits == 2); /* Later track switch/idle must wake again. */

    reset();
    send_packet(3);
    notify_event_cmp(BT_GAPC_SET_EXIT_SNIFF, (4 << 8) | 0x0c);
    send_packet(3);
    assert(exits == 1); /* A different link's error cannot clear the latch. */
    notify_event_cmp(BT_GAPC_DISCONNECT, (3 << 8) | 0x0c);
    send_packet(3);
    assert(exits == 1);
    notify_sniff_change_ind(4, 0x0c, BT_SNIFF_MODE, 800);
    send_packet(3);
    assert(exits == 1);
    notify_event_cmp(BT_GAPC_SET_EXIT_SNIFF, (3 << 8) | 0x0c);
    send_packet(3);
    assert(exits == 2); /* Rejected requests allow retry on subsequent data. */
    notify_sniff_change_ind(3, 0x0c, BT_SNIFF_MODE, 800);
    send_packet(3);
    assert(exits == 3); /* Failed mode change also releases the latch. */

    reset();
    btos_msg_t msg = {{3}};
    btos_event_t event = {&msg};
    dispatch_start(&event);
    send_packet(3);
    assert(exits == 1 && starts == 1 && strcmp(order, "WSM") == 0);

    reset();
    send_packet(3);
    notify_disc_ind(3, 0, 0);
    assert(env.bt_music_sniff_exit_pending == 0);
    notify_conn_ind(3, 0, NULL); /* Including reuse of the same connection index. */
    assert(env.bt_classic_sniff_mode == BT_ACTIVE_MODE);
    notify_sniff_change_ind(3, 0, BT_SNIFF_MODE, 800);
    send_packet(3);
    assert(exits == 2 && callbacks == 3);

    reset(); env.bt_classic_sniff_mode = BT_ACTIVE_MODE; send_packet(3); assert(exits == 0);
    reset(); env.bt_role = BT_STACK_CLASSIC_SINK; send_packet(3); assert(exits == 0);
    reset(); env.bt_classic_connected = 0; send_packet(3); assert(exits == 0);
    reset(); send_packet(4); assert(exits == 0);
    reset(); env.bt_open = 0;
    assert(!bt_stack_a2dp_send_media_handle(3, 1, sizeof(media), media));
    assert(exits == 0 && sends == 0 && returns == 1);
    puts("PASS: A2DP resume wake, async deduplication, retry, lifecycle and guards");
#else
    reset();
    notify_conn_ind(3, 0, NULL);
    notify_sniff_change_ind(3, 0, BT_SNIFF_MODE, 800);
    notify_event_cmp(BT_GAPC_SET_EXIT_SNIFF, (3 << 8) | 0x0c);
    notify_disc_ind(3, 0, 0);
    assert(callbacks == 4 && exits == 0);
    puts("PASS: GAP callback forwarding with BT_MUSIC_PRESENT=0");
#endif
    return 0;
}
