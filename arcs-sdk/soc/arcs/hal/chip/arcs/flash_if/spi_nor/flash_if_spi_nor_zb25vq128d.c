#include "flash_if_spi_nor_ops.h"

#define FLASH_IF_JEDEC_ID_ZB25VQ128D    0x5e8018U
#define FLASH_IF_JEDEC_ID_ZB25VQ128D_40 0x5e4018U
#define FLASH_IF_SR1_LOCK_MASK          0x7cU
#define FLASH_IF_SR1_BP_ALL             0x1cU
#define FLASH_IF_SR2_CMP                0x40U
#define FLASH_IF_SR3_ZB_WPS             0x04U
#define FLASH_IF_128MBIT_SIZE           (16U * 1024U * 1024U)
#define FLASH_IF_128MBIT_MASK           (FLASH_IF_128MBIT_SIZE - 1U)
#define FLASH_IF_BLOCK64_SIZE           (64U * 1024U)
#define FLASH_IF_SECTOR4_SIZE           (4U * 1024U)
#ifdef CONFIG_DUAL_FLASH
#define FLASH_IF_TOTAL_SIZE             (FLASH_IF_128MBIT_SIZE * 2U)
#else
#define FLASH_IF_TOTAL_SIZE             FLASH_IF_128MBIT_SIZE
#endif

static _EXT_RAM bool flash_if_zb25vq128d_match(uint32_t jedec_id)
{
    return jedec_id == FLASH_IF_JEDEC_ID_ZB25VQ128D ||
           jedec_id == FLASH_IF_JEDEC_ID_ZB25VQ128D_40;
}

static _EXT_RAM uint32_t flash_if_zb25vq128d_unit_size(uint32_t addr)
{
    if (addr < FLASH_IF_BLOCK64_SIZE ||
        addr >= (FLASH_IF_128MBIT_SIZE - FLASH_IF_BLOCK64_SIZE)) {
        return FLASH_IF_SECTOR4_SIZE;
    }

    return FLASH_IF_BLOCK64_SIZE;
}

static _EXT_RAM uint32_t flash_if_zb25vq128d_unit_start(uint32_t addr)
{
    uint32_t unit_size = flash_if_zb25vq128d_unit_size(addr);

    return addr & ~(unit_size - 1U);
}

static _EXT_RAM int32_t flash_if_zb25vq128d_lock_cmd(uint8_t idx, unsigned int cmd, uint32_t addr)
{
    unsigned int out = 0;
    int32_t ret;

    ret = flash_if_spi_nor_write_enable(idx);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_cmd(idx, cmd, addr, 0, NULL, &out);
    if (ret != 0) {
        return ret;
    }

    return flash_if_spi_nor_cmd(idx, SPIROM_CMD_WRDI, 0, 0, NULL, &out);
}

static _EXT_RAM int32_t flash_if_zb25vq128d_range_cmd(uint8_t idx, unsigned int cmd, size_t offset, size_t len)
{
    size_t local_offset;
    uint32_t addr;
    uint32_t end;

    if (len == 0) {
        return 0;
    }

    if (offset >= FLASH_IF_TOTAL_SIZE || len > FLASH_IF_128MBIT_SIZE) {
        return -1;
    }

    local_offset = offset & FLASH_IF_128MBIT_MASK;
    if (local_offset > FLASH_IF_128MBIT_SIZE - len) {
        return -1;
    }

    addr = (uint32_t)local_offset;
    end = addr + (uint32_t)len;

    while (addr < end) {
        uint32_t unit_start = flash_if_zb25vq128d_unit_start(addr);
        uint32_t unit_size = flash_if_zb25vq128d_unit_size(unit_start);

        if (flash_if_zb25vq128d_lock_cmd(idx, cmd, unit_start) != 0) {
            return -1;
        }

        addr = unit_start + unit_size;
    }

    return 0;
}

static _EXT_RAM int32_t flash_if_zb25vq128d_lock_all(uint8_t idx)
{
    uint32_t addr;

    for (addr = 0; addr < FLASH_IF_BLOCK64_SIZE; addr += FLASH_IF_SECTOR4_SIZE) {
        if (flash_if_zb25vq128d_lock_cmd(idx, SPIROM_CMD_LOCK, addr) != 0) {
            return -1;
        }
    }

    for (addr = FLASH_IF_BLOCK64_SIZE;
         addr < (FLASH_IF_128MBIT_SIZE - FLASH_IF_BLOCK64_SIZE);
         addr += FLASH_IF_BLOCK64_SIZE) {
        if (flash_if_zb25vq128d_lock_cmd(idx, SPIROM_CMD_LOCK, addr) != 0) {
            return -1;
        }
    }

    for (addr = FLASH_IF_128MBIT_SIZE - FLASH_IF_BLOCK64_SIZE;
         addr < FLASH_IF_128MBIT_SIZE;
         addr += FLASH_IF_SECTOR4_SIZE) {
        if (flash_if_zb25vq128d_lock_cmd(idx, SPIROM_CMD_LOCK, addr) != 0) {
            return -1;
        }
    }

    return 0;
}

static _EXT_RAM int32_t flash_if_zb25vq128d_init(uint8_t idx)
{
    int32_t ret;

    /* Non-volatile baseline: BP protects the whole array while WPS=0. */
    ret = flash_if_spi_nor_sr_update_bits_persistent(
        idx, 1, FLASH_IF_SR1_LOCK_MASK, FLASH_IF_SR1_BP_ALL);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_update_bits_persistent(idx, 2, FLASH_IF_SR2_CMP, 0);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_update_bits_persistent(idx, 3, FLASH_IF_SR3_ZB_WPS, 0);
    if (ret != 0) {
        return ret;
    }

    /* Runtime override: activate volatile status copies, clear BP/CMP,
     * select volatile Individual Block Locks, then lock every block. */
    ret = flash_if_spi_nor_sr_activate_volatile(idx, 1);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_activate_volatile(idx, 2);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_activate_volatile(idx, 3);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_update_bits_volatile(idx, 1, FLASH_IF_SR1_LOCK_MASK, 0);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_update_bits_volatile(idx, 2, FLASH_IF_SR2_CMP, 0);
    if (ret != 0) {
        return ret;
    }

    ret = flash_if_spi_nor_sr_update_bits_volatile(
        idx, 3, FLASH_IF_SR3_ZB_WPS, FLASH_IF_SR3_ZB_WPS);
    if (ret != 0) {
        return ret;
    }

    return flash_if_zb25vq128d_lock_all(idx);
}

static _EXT_RAM int32_t flash_if_zb25vq128d_unlock(uint8_t idx, size_t offset, size_t len)
{
    return flash_if_zb25vq128d_range_cmd(idx, SPIROM_CMD_UNLOCK, offset, len);
}

static _EXT_RAM int32_t flash_if_zb25vq128d_lock(uint8_t idx, size_t offset, size_t len)
{
    return flash_if_zb25vq128d_range_cmd(idx, SPIROM_CMD_LOCK, offset, len);
}

const struct flash_if_spi_nor_ops flash_if_spi_nor_zb25vq128d_ops = {
    .name = "ZB25VQ128D",
    .match = flash_if_zb25vq128d_match,
    .init = flash_if_zb25vq128d_init,
    .unlock = flash_if_zb25vq128d_unlock,
    .lock = flash_if_zb25vq128d_lock,
};
