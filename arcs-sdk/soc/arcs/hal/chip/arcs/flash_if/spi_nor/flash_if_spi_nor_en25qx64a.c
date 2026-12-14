/*
 * EN25QX64A (8 MB) — same protection model as its 16 MB sibling EN25QX128A,
 * verified against the EN25QX64A (2CC) datasheet rev 1.1 (2022/08/04):
 *   Table 6  Status Register:   SRP(7) 4KBL(6) TB(5) BP2(4) BP1(3) BP0(2) WEL(1) WIP(0)
 *   Table 7  Status Register 2: CMP(6)
 *   Table 3  Protected Area Sizes: with BP2..BP0 = 111 the protected range is
 *            "Block 0 to 127, 000000h-7FFFFFh, All" for every CMP/4KBL/TB
 *            combination, and BP = 000 protects nothing.
 * Only the JEDEC id and the array size differ from the 128A, and this driver
 * uses neither the size nor any density-dependent BP encoding, so the register
 * programming below is identical to flash_if_spi_nor_en25qx128a.c by design.
 */
#include "flash_if_spi_nor_ops.h"

#define FLASH_IF_JEDEC_ID_EN25QX64A 0x1c7117U

/* Status Register-1: SRP(7) 4KBL(6) TB(5) BP2(4) BP1(3) BP0(2) WEL(1) WIP(0) */
#define FLASH_IF_SR1_BP_MASK 0x1CU /* BP2..BP0 */
#define FLASH_IF_SR1_TB      0x20U
#define FLASH_IF_SR1_4KBL    0x40U
#define FLASH_IF_SR1_SRP     0x80U
/* Status Register-2: CMP(6) */
#define FLASH_IF_SR2_CMP     0x40U

/* BP=111 protects the whole array (regardless of TB/4KBL); BP=000 protects nothing. */
#define FLASH_IF_SR1_BP_ALL  0x1CU
#define FLASH_IF_SR1_BP_NONE 0x00U

static _EXT_RAM bool flash_if_en25qx64a_match(uint32_t jedec_id)
{
    return jedec_id == FLASH_IF_JEDEC_ID_EN25QX64A;
}

static _EXT_RAM int32_t flash_if_en25qx64a_init(uint8_t idx)
{
    int32_t ret;

    /* Establish the non-volatile full-array baseline once. Persistent writes
     * are skipped when the selected bits already match. */
    ret = flash_if_spi_nor_sr_update_bits_persistent(idx, 2, FLASH_IF_SR2_CMP, 0);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_update_bits_persistent(
        idx, 1, FLASH_IF_SR1_SRP | FLASH_IF_SR1_4KBL | FLASH_IF_SR1_TB | FLASH_IF_SR1_BP_MASK,
        FLASH_IF_SR1_BP_ALL);
    if (ret != 0) {
        return ret;
    }

    /* Activate a volatile copy for runtime unlock/relock operations. */
    ret = flash_if_spi_nor_sr_activate_volatile(idx, 2);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_activate_volatile(idx, 1);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_update_bits_volatile(idx, 2, FLASH_IF_SR2_CMP, 0);
    if (ret != 0) {
        return ret;
    }

    return flash_if_spi_nor_sr_update_bits_volatile(
        idx, 1, FLASH_IF_SR1_SRP | FLASH_IF_SR1_4KBL | FLASH_IF_SR1_TB | FLASH_IF_SR1_BP_MASK,
        FLASH_IF_SR1_BP_ALL);
}

/*
 * EN25QX64A has no individual block lock; protection is a single contiguous
 * range selected by BP/TB/CMP. An arbitrary (offset, len) cannot be isolated,
 * so unlock/lock toggle whole-chip protection: while any region is being
 * written the entire array is unlocked, and it is re-locked afterwards.
 */
static _EXT_RAM int32_t flash_if_en25qx64a_unlock(uint8_t idx, size_t offset, size_t len)
{
    (void)offset;
    (void)len;

    return flash_if_spi_nor_sr_update_bits_volatile(
        idx, 1, FLASH_IF_SR1_BP_MASK, FLASH_IF_SR1_BP_NONE);
}

static _EXT_RAM int32_t flash_if_en25qx64a_lock(uint8_t idx, size_t offset, size_t len)
{
    (void)offset;
    (void)len;

    return flash_if_spi_nor_sr_update_bits_volatile(
        idx, 1, FLASH_IF_SR1_BP_MASK, FLASH_IF_SR1_BP_ALL);
}

const struct flash_if_spi_nor_ops flash_if_spi_nor_en25qx64a_ops = {
    .name = "EN25QX64A",
    .match = flash_if_en25qx64a_match,
    .init = flash_if_en25qx64a_init,
    .unlock = flash_if_en25qx64a_unlock,
    .lock = flash_if_en25qx64a_lock,
};
