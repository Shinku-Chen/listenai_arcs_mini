/**
 ****************************************************************************************
 *
 * @file memdump.h
 *
 * @brief Memory dump modules
 *
 * Copyright (C) Listenai.com 2023
 *
 *
 ****************************************************************************************
 */

#ifndef _MEM_DUMP_H_
#define _MEM_DUMP_H_

/**
 ****************************************************************************************
 * @addtogroup MEMDUMP
 * @{
 * @name mem dump api
 * @{
 ****************************************************************************************
 */

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include "arcs_ap.h"

/*
 * MACRO DEFINITIONS
 ****************************************************************************************
 */
#ifndef _EXT_RAM
#define _EXT_RAM __attribute__ ((section (".ramcode")))
#endif

//#define WIFI_MAC_CORE_BASE     0x4B700000
#define WIFI_MAC_CORE_SIZE       0x1000
//#define WIFI_MAC_PL_BASE       0x4B708000
#define WIFI_MAC_PL_SIZE         0x1000
//#define NEW_DFE_BASE           0x4BA00000
#define NEW_DFE_SIZE             0x1000
#define WIFI_MDMCFG_BASE         0x4B800000
#define WIFI_MDMCFG_SIZE         0x1000
//#define RF_IF_BASE             0x47A00000
#define RF_IF_SIZE               0x1000
//#define WIFI_MACBYPASS_BASE    0x4B900000
#define WIFI_MACBYPASS_SIZE      0x1000
//#define WF_CTRL_BASE           0x4BB00000
#define WF_CTRL_SIZE             0x1000
//#define WIFI_CRM_BASE          0x4B400008
#define WIFI_CRM_SIZE            0x1000

#define DEV_FLASH_SIZE             0x400000
/* Total flash footprint of a crash dump: the header plus all segments. The
 * header is reserved here so FLASH_MDUMP_BASE leaves room for it and the
 * segment data (which starts at FLASH_MDUMP_BASE + sizeof(mdump_header_t))
 * ends exactly at the DEV_FLASH_SIZE boundary, never past it. */
#define MEM_DUMP_SEGMENT_SIZE      (CMN_RAM0_REGION_SIZE + CMN_RAM1_REGION_SIZE + \
                                    WIFI_RAM_REGION_SIZE + \
                                    WIFI_MAC_CORE_SIZE + WIFI_MAC_PL_SIZE + NEW_DFE_SIZE + WIFI_MDMCFG_SIZE + \
                                    RF_IF_SIZE + WIFI_MACBYPASS_SIZE + WF_CTRL_SIZE + WIFI_CRM_SIZE)
#define MEM_DUMP_SIZE              (sizeof(mdump_header_t) + MEM_DUMP_SEGMENT_SIZE)

#define FLASH_MDUMP_BASE    (CMN_FLASH_REGION + DEV_FLASH_SIZE - MEM_DUMP_SIZE)

#define BUNDLE_SIZE_IN_LOG2 3
#define MAGIC_PATTERN (0xd47f2583)

/*
 * FLASH DUMP HEADER
 ****************************************************************************************
 * Written to FLASH_MDUMP_BASE before the segment data, so the host can verify
 * that a valid crash dump exists, identify which core produced it, and locate
 * the crash cause/PC. The crc32 field is computed over the whole dump (header
 * with its own crc field zeroed + all segments) and written back last.
 ****************************************************************************************
 */
#define MDUMP_MAGIC      0x4D44554DU  /* "MMUM" - Mem dump Universal Magic */
#define MDUMP_VERSION    2U

/* Crash register context captured in the dump header so the host can recover
 * the call stack offline. The trap entry (intexc_demosoc.S exc_entry) pushes a
 * full EXC_Frame_Type (ra/tp/t0-t6/a0-a7 + cause/epc/msubm) onto the stack at
 * the crash sp; that frame already lives inside the dumped RAM. These fields
 * give the host the pointers it needs to locate it and walk the stack:
 *   sp        - crash stack pointer (points at EXC_Frame_Type on the stack)
 *   mstatus   - MSTATUS.MPP tells the privilege mode at crash
 *   msubm     - MSUBM.PTYP tells whether the crash was in a task / interrupt /
 *               exception (selects which sp to walk: see rv_backtrace_fault)
 *   mstratch  - MSCRATCH holds the pre-interrupt sp when crashed in an ISR
 *   mdcause   - secondary cause code (Nuclei custom)
 *   mtval     - bad address / instruction value for access faults
 * For a manual UART dump (no crash) these are all 0. */
typedef struct {
    uint32_t magic;       /* MDUMP_MAGIC                              */
    uint16_t version;     /* MDUMP_VERSION                            */
    uint16_t hartid;      /* CSR_MHARTID, identifies AP/CP            */
    uint32_t mcause;      /* crash cause                              */
    uint32_t mepc;        /* crash PC                                 */
    uint32_t sp;          /* crash stack pointer (-> EXC_Frame_Type)  */
    uint32_t mstatus;     /* CSR_MSTATUS at crash                     */
    uint32_t msubm;       /* CSR_MSUBM at crash (PTYP selects sp)     */
    uint32_t mstratch;    /* CSR_MSCRATCH at crash (ISR pre-irq sp)   */
    uint32_t mdcause;     /* CSR_MDCAUSE at crash                     */
    uint32_t mtval;       /* CSR_MTVAL at crash (bad addr/insn)       */
    uint32_t entry_count; /* number of mdump_table segments           */
    uint32_t total_size;  /* total dump size in bytes (header+data)   */
    uint32_t crc32;       /* CRC32 over whole dump (crc field = 0)    */
} mdump_header_t;

/*
 * DEFINES
 ****************************************************************************************
 */
typedef enum {
    MDUMP_PATH_UART = 0,        // dump memory via UART
    MDUMP_PATH_FLASH,           // dump memory via FLASH
    MDUMP_PATH_SDIO,            // dump memory via SDIO
    MDUMP_PATH_USB,             // dump memory via USB
} MDUMP_PATH;

/*
 * TYPE DEFINITIONS
 ****************************************************************************************
 */

typedef struct {
    uint32_t src;
    uint32_t dst;
    uint32_t len;
} MDUMP_ENTRY;
/*@TRACE*/
/*
 * GLOBAL VARIABLE DEFINITIONS
 ****************************************************************************************
 */

/*
 * FUNCTION DEFINITIONS
 ****************************************************************************************
 */
int32_t memdump_process(MDUMP_PATH path, uint32_t mcause, uint32_t mepc,
                        uint32_t sp, uint32_t mstatus, uint32_t msubm,
                        uint32_t mstratch, uint32_t mdcause, uint32_t mtval);
/// @} mem dump api
/// @} MEMDUMP

#endif // _MEM_DUMP_H_
