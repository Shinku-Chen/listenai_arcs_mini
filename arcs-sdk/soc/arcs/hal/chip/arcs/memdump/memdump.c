/**
 ****************************************************************************************
 * @file memdump.c
 *
 * @brief  Memory dump
 *
 * Copyright (C) Listenai 2024
 *
 ****************************************************************************************
 */

/**
 ****************************************************************************************
 * @addtogroup MEMDUMP
 * @{
 ****************************************************************************************
 */

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include "memdump.h"
#include "Driver_UART.h"
#include "spiflash.h"
#include "log_print.h"
#include "dma.h"
#include "uart.h"
#ifdef CFG_FLASH_IF_AUTO_PROTECT
#include "flash_if_protect.h"
#endif
/*
 * MACROS
 ****************************************************************************************
 */
//#define hal_SendByte(uart, byte_to_send)      uart->REG_RXTX_BUFFER.all = byte_to_send;
//#define hal_GetByte(uart)                     uart->REG_RXTX_BUFFER.all
#define CHECK_RESOURCES(res)  do {\
        if ((res != UART0()) && (res != UART1())) {\
            return CSK_DRIVER_ERROR_PARAMETER;\
        }\
} while(0)
/*
 * DEFINES
 ****************************************************************************************
 */

/*
 * TYPE DEFINITIONS
 ****************************************************************************************
 */

/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */

/*
 * LOCAL VARIABLES
 ****************************************************************************************
 */
static uint8_t msg_buf[16];

/* Crash-context CRC32 (IEEE 802.3, reflected). Marked _EXT_RAM so it stays in
 * ILM and remains callable while the flash driver is erasing/writing. */
_EXT_RAM static uint32_t mdump_crc32(const uint8_t *buf, uint32_t len, uint32_t seed)
{
    uint32_t crc = ~seed;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (uint32_t b = 0; b < 8; b++) {
            uint32_t mask = -(crc & 1U);
            crc = (crc >> 1) ^ (0xEDB88320U & mask);
        }
    }
    return ~crc;
}

const MDUMP_ENTRY mdump_table[] = {
        // cp ram  (dst skips the header at FLASH_MDUMP_BASE)
        {CMN_RAM0_REGION, FLASH_MDUMP_BASE + sizeof(mdump_header_t), CMN_RAM0_REGION_SIZE},
        // ap ram
        {CMN_RAM1_REGION, FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE, CMN_RAM1_REGION_SIZE},
        // wifi shared ram
        {WIFI_RAM_REGION, FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE, WIFI_RAM_REGION_SIZE},
        // register
        {WIFI_MAC_CORE_BASE,
         FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE+WIFI_RAM_REGION_SIZE,
         WIFI_MAC_CORE_SIZE},
        {WIFI_MAC_PL_BASE,
         FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE+WIFI_RAM_REGION_SIZE+WIFI_MAC_CORE_SIZE,
         WIFI_MAC_PL_SIZE},
        {NEW_DFE_BASE,
         FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE+WIFI_RAM_REGION_SIZE+WIFI_MAC_CORE_SIZE
         +WIFI_MAC_PL_SIZE,
         NEW_DFE_SIZE},
        {WIFI_MDMCFG_BASE,
         FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE+WIFI_RAM_REGION_SIZE+WIFI_MAC_CORE_SIZE
         +WIFI_MAC_PL_SIZE+NEW_DFE_SIZE,
         WIFI_MDMCFG_SIZE},
        {RF_IF_BASE,
         FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE+WIFI_RAM_REGION_SIZE+WIFI_MAC_CORE_SIZE
         +WIFI_MAC_PL_SIZE+NEW_DFE_SIZE+WIFI_MDMCFG_SIZE,
         RF_IF_SIZE},
        {WIFI_MACBYPASS_BASE,
         FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE+WIFI_RAM_REGION_SIZE+WIFI_MAC_CORE_SIZE
         +WIFI_MAC_PL_SIZE+NEW_DFE_SIZE+WIFI_MDMCFG_SIZE+RF_IF_SIZE,
         WIFI_MACBYPASS_SIZE},
        {WF_CTRL_BASE,
         FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE+WIFI_RAM_REGION_SIZE+WIFI_MAC_CORE_SIZE
         +WIFI_MAC_PL_SIZE+NEW_DFE_SIZE+WIFI_MDMCFG_SIZE+RF_IF_SIZE+WIFI_MACBYPASS_SIZE,
         WF_CTRL_SIZE},
        {WIFI_CRM_BASE,
         FLASH_MDUMP_BASE+sizeof(mdump_header_t)+CMN_RAM0_REGION_SIZE+CMN_RAM1_REGION_SIZE+WIFI_RAM_REGION_SIZE+WIFI_MAC_CORE_SIZE
         +WIFI_MAC_PL_SIZE+NEW_DFE_SIZE+WIFI_MDMCFG_SIZE+RF_IF_SIZE+WIFI_MACBYPASS_SIZE+WF_CTRL_SIZE,
         WIFI_CRM_SIZE}
};

static FLASH_DEV mdump_flash = {
    .base_addr = CMN_FLASHC_BASE,
    .d_width = 2,
    .sclk_div = 0, // 0 means divider=2 //0xff,  //0xff means divider=1
    .run_mod = RUN_WITHOUT_INT,
    .timeout = 0x180000
};
/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */

/*
 * LOCAL FUNCTIONS
 ****************************************************************************************
 */

static void uart_read_msg_poll(UART_RESOURCES *uart, void *data, uint32_t num)
{
    uint32_t val;
    uint32_t i;
    if ((data == NULL) || (num == 0U)) {
        // Invalid parameters
        return;
    }

    // Save number of data to be received
    uart->info->xfer.rx_num = num;

    // Clear RX statuses
    uart->info->rx_status.rx_break = 0U;
    uart->info->rx_status.rx_framing_error = 0U;
    uart->info->rx_status.rx_overflow = 0U;
    uart->info->rx_status.rx_parity_error = 0U;

    // Save receive buffer info
    uart->info->xfer.rx_buf = (uint8_t *) data;
    uart->info->xfer.rx_cnt = 0U;

    while(uart->info->xfer.rx_cnt !=
            uart->info->xfer.rx_num) {
        val = uart->reg->REG_STATUS.bit.RX_FIFO_LEVEL;
        if(val) {
            if(val + uart->info->xfer.rx_cnt < uart->info->xfer.rx_num) {
                val += uart->info->xfer.rx_cnt;
            } else {
                val = uart->info->xfer.rx_num;
            }
            for (i = uart->info->xfer.rx_cnt; i < val; i++) {
                uart->info->xfer.rx_buf[i] = (uint8_t)hal_GetByte(uart->reg);
            }
            uart->info->xfer.rx_cnt = i;
        }
    }
}

static void uart_send_msg_poll(UART_RESOURCES *uart, void *data, uint32_t num)
{
    uint32_t val;
    if ((data == NULL) || (num == 0U)) {
        // Invalid parameters
        return;
    }
    // Save transmit buffer info
    uart->info->xfer.tx_buf = (uint8_t *) data;
    uart->info->xfer.tx_num = num;
    uart->info->xfer.tx_cnt = 0U;
    while (uart->reg->REG_STATUS.bit.TX_FIFO_SPACE < num);
    // Fill TX FIFO
    val = uart->reg->REG_STATUS.bit.TX_FIFO_SPACE;
    if (val) {
        while ((val--)&& (uart->info->xfer.tx_cnt != uart->info->xfer.tx_num)) {
            hal_SendByte(uart->reg, uart->info->xfer.tx_buf[uart->info->xfer.tx_cnt]);
            uart->info->xfer.tx_cnt++;
        }
    }
}

static uint16_t calculate_checksum(uint16_t *data, uint16_t byte_length)
{
    uint32_t sum = 0;
    for (uint16_t i = 0; i < byte_length; i++) {
        sum += data[i];
    }
    return (uint16_t)(sum & 0xFFFF);
}

static bool verify_command_checksum(uint8_t *data, uint16_t length, uint16_t checksum)
{
    uint16_t calculated_checksum = calculate_checksum((uint16_t *)data, length);
    return calculated_checksum == checksum;
}

static int32_t memory_dump_daemon(void *res)
{
    CHECK_RESOURCES(res);

    UART_RESOURCES* uart = (UART_RESOURCES*)res;
    uint32_t val;
    uint32_t start_address;
    uint16_t length, checksum;
    uint8_t *dump_data;

    while (1) {
        uart_read_msg_poll(uart, msg_buf, 12);  // Get msg from host by polling

        val = *(uint32_t *)&uart->info->xfer.rx_buf[0];
        if (val == MAGIC_PATTERN) {
            // Parse start addr, length and checksum
            start_address = *(uint32_t *)&uart->info->xfer.rx_buf[4];
            checksum = (*(uint32_t *)&uart->info->xfer.rx_buf[8]) >> 16;
            length = (*(uint32_t *)&uart->info->xfer.rx_buf[8]) & 0xFFFF;

            if (verify_command_checksum((uint8_t *)&uart->info->xfer.rx_buf[0], (10 >> 1), checksum)) {
                dump_data = (uint8_t *)start_address;

                uint16_t bundle =  1 << BUNDLE_SIZE_IN_LOG2;
                for (uint32_t i = 0; i < length; i += bundle) {
                    /* Last partial bundle: send only the remaining bytes so we
                     * never read past `length` (avoids an out-of-bounds read
                     * when length is not a multiple of bundle, e.g. the 132-byte
                     * mdump_table). The host expects exactly `length` data bytes
                     * followed by the 2-byte checksum. */
                    uint16_t n = (length - i < bundle) ? (uint16_t)(length - i) : bundle;
                    uart_send_msg_poll(uart, &dump_data[i], n);
                }

                uint16_t calculated_checksum = calculate_checksum((uint16_t *)dump_data, (length >> 1));
                uart_send_msg_poll(uart, &calculated_checksum, 2);
            }
        }
    }
    return 0;
}

_EXT_RAM static int flash_write_mem_dump(MDUMP_ENTRY *entry)
{
    int ret = -1;
#ifdef CFG_FLASH_IF_AUTO_PROTECT
    if (flash_if_write_protection_set_no_halt(
            &mdump_flash, false, entry->dst, entry->len) != 0) {
        CLOGD("Failed to unlock flash for mem dump\n");
        return -1;
    }
#else
    flash_write_protection_set(&mdump_flash, false);
#endif
    ret = flash_erase(&mdump_flash, entry->dst, entry->len);
    if(ret != 0)
        CLOGD("Failed to erase flash, ret = %d\n", ret);
    ret = flash_write(&mdump_flash, entry->dst, (const void *)entry->src, entry->len);
    if(ret != 0)
        CLOGD("Failed to write flash, ret = %d\n", ret);
#ifdef CFG_FLASH_IF_AUTO_PROTECT
    if (flash_if_write_protection_set_no_halt(
            &mdump_flash, true, entry->dst, entry->len) != 0 && ret == 0)
        ret = -1;
#else
    flash_write_protection_set(&mdump_flash, true);
#endif
    CLOGD("dump %d bytes from 0x%x to 0x%x done\n", entry->len, entry->src, entry->dst);

    return ret;
}

/* Context for the crash that triggered this dump. Filled in by
 * memdump_process() before flash_mem_dump_all() runs. */
static uint32_t mdump_crash_mcause;
static uint32_t mdump_crash_mepc;
static uint32_t mdump_crash_sp;
static uint32_t mdump_crash_mstatus;
static uint32_t mdump_crash_msubm;
static uint32_t mdump_crash_mstratch;
static uint32_t mdump_crash_mdcause;
static uint32_t mdump_crash_mtval;

_EXT_RAM static void flash_mem_dump_all(void)
{
    int i;
    int num = sizeof(mdump_table)/sizeof(MDUMP_ENTRY);
    mdump_header_t hdr;
    uint32_t crc = 0;

    CLOGD("flash memdump %d sections, please wait...\n", num);

    /* Write all segments first, accumulating CRC over the live RAM/register
     * data (avoids reading the flash back during a crash). The header (with
     * its crc field zeroed) participates in the CRC, so seed it here. Every
     * field is assigned explicitly below (no memset, to avoid pulling libc
     * into the crash/ramcode path). */
    hdr.magic        = MDUMP_MAGIC;
    hdr.version      = MDUMP_VERSION;
    hdr.hartid       = (uint16_t)(__RV_CSR_READ(CSR_MHARTID) & 0xFF);
    hdr.mcause       = mdump_crash_mcause;
    hdr.mepc         = mdump_crash_mepc;
    hdr.sp           = mdump_crash_sp;
    hdr.mstatus      = mdump_crash_mstatus;
    hdr.msubm        = mdump_crash_msubm;
    hdr.mstratch     = mdump_crash_mstratch;
    hdr.mdcause      = mdump_crash_mdcause;
    hdr.mtval        = mdump_crash_mtval;
    hdr.entry_count  = (uint32_t)num;
    hdr.total_size   = MEM_DUMP_SIZE;  /* header + all segments */
    hdr.crc32        = 0;

    crc = mdump_crc32((const uint8_t *)&hdr, sizeof(hdr), crc);

    for(i = 0; i < num; i++) {
        flash_write_mem_dump(&mdump_table[i]);
        crc = mdump_crc32((const uint8_t *)mdump_table[i].src, mdump_table[i].len, crc);
    }

    /* Write the header last, in one shot with the final CRC. Flash can only
     * flip bits 1->0, so the header (erased to all-0xFF) is written exactly
     * once with the real value — no in-place rewrite of the crc field. */
    hdr.crc32 = crc;
    {
        MDUMP_ENTRY hdr_entry;
        hdr_entry.src = (uint32_t)&hdr;
        hdr_entry.dst = FLASH_MDUMP_BASE;
        hdr_entry.len = sizeof(mdump_header_t);
        flash_write_mem_dump(&hdr_entry);
    }

    CLOGD("flash memdump done, crc=0x%08x\n", crc);
}

/*
 * GLOBAL FUNCTIONS
 ****************************************************************************************
 */

int32_t memdump_process(MDUMP_PATH path, uint32_t mcause, uint32_t mepc,
                        uint32_t sp, uint32_t mstatus, uint32_t msubm,
                        uint32_t mstratch, uint32_t mdcause, uint32_t mtval)
{
    switch (path)
    {
        case MDUMP_PATH_FLASH:
             /* Persist crash context for flash_mem_dump_all(), then write the
              * dump to flash. After that, fall through to the UART daemon so
              * the host can read the dump back immediately (flash is
              * memory-mapped, so the daemon serves both RAM and flash
              * addresses) without waiting for a reset. */
             mdump_crash_mcause   = mcause;
             mdump_crash_mepc     = mepc;
             mdump_crash_sp       = sp;
             mdump_crash_mstatus  = mstatus;
             mdump_crash_msubm    = msubm;
             mdump_crash_mstratch = mstratch;
             mdump_crash_mdcause  = mdcause;
             mdump_crash_mtval    = mtval;
             flash_mem_dump_all();
             /* remove the break intentionally */
        case MDUMP_PATH_UART:
             disable_GINT();
             /* Delay several ticks before we increase the baudrate */
             volatile uint32_t delay = 100000;
             while(delay-- > 0);
             logInit(0, 1000000);
             memory_dump_daemon(UART0());
             break;
        case MDUMP_PATH_SDIO:

             break;
        case MDUMP_PATH_USB:

             break;
        default:
             break;
    }
    return 0;
}

/// @} MEMDUMP



