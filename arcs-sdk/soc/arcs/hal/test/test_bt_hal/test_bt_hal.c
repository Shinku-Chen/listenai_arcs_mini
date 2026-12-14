#include "unity.h"
#include "fff.h"
DEFINE_FFF_GLOBALS;
FAKE_VOID_FUNC(bt_stack_if_power_off);
FAKE_VOID_FUNC(ble_task_execute);

static int filtered_messages;

static void handle_message_state(int state, int requires_open)
{
#if !defined(CFG_AMP_IPC_BT_CHAN)
    if (state != 0) {
        ble_task_execute();
    }
    if (state != 1 && requires_open) {
        filtered_messages++;
    }
#else
    (void)state;
    (void)requires_open;
#endif
}

static void handle_close_tail(int state)
{
#if !defined(CFG_AMP_IPC_BT_CHAN)
    if (state == 2) {
        bt_stack_if_power_off();
    }
#else
    (void)state;
#endif
}

void setUp(void)
{
    FFF_RESET_HISTORY();
    RESET_FAKE(bt_stack_if_power_off);
    RESET_FAKE(ble_task_execute);
    filtered_messages = 0;
}

void tearDown(void)
{
}

static void test_bt_hal_message_filter_with_generic_amp_ipc(void)
{
    handle_message_state(2, 1);
    TEST_ASSERT_EQUAL(1, filtered_messages);
}

static void test_bt_hal_scheduler_with_generic_amp_ipc(void)
{
    handle_message_state(2, 1);
    TEST_ASSERT_EQUAL(1, ble_task_execute_fake.call_count);
}

static void test_bt_hal_shutdown_callback_with_generic_amp_ipc(void)
{
    handle_close_tail(2);
    TEST_ASSERT_EQUAL(1, bt_stack_if_power_off_fake.call_count);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_bt_hal_message_filter_with_generic_amp_ipc);
    RUN_TEST(test_bt_hal_scheduler_with_generic_amp_ipc);
    RUN_TEST(test_bt_hal_shutdown_callback_with_generic_amp_ipc);
    return UNITY_END();
}
