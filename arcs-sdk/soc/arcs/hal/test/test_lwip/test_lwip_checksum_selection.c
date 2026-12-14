#include "unity.h"

#include <stdint.h>
#include <stddef.h>

#define CONFIG_WIFI 1
#include "net/lwipopts.h"

static int net_calls;
static int fhost_calls;

void setUp(void) {}
void tearDown(void) {}

uint16_t net_ip_chksum(const void *dataptr, int len)
{
    (void)dataptr;
    (void)len;
    net_calls++;
    return 0x1234;
}

uint16_t fhost_ip_chksum(const void *dataptr, int len)
{
    (void)dataptr;
    (void)len;
    fhost_calls++;
    return 0x5678;
}

static void test_wifi_uses_net_checksum(void)
{
    uint8_t data[4] = {0};

    net_calls = 0;
    fhost_calls = 0;

    TEST_ASSERT_EQUAL_UINT16(0x1234, LWIP_CHKSUM(data, sizeof(data)));
    TEST_ASSERT_EQUAL_INT(1, net_calls);
    TEST_ASSERT_EQUAL_INT(0, fhost_calls);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_wifi_uses_net_checksum);
    return UNITY_END();
}
