#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "platform.h"
#include "spiflash.h"

struct flash_if_spi_nor_ops {
    const char *name;
    bool (*match)(uint32_t jedec_id);
    int32_t (*init)(uint8_t idx);
    int32_t (*unlock)(uint8_t idx, size_t offset, size_t len);
    int32_t (*lock)(uint8_t idx, size_t offset, size_t len);
};

extern const struct flash_if_spi_nor_ops flash_if_spi_nor_en25qx64a_ops;
extern const struct flash_if_spi_nor_ops flash_if_spi_nor_en25qx128a_ops;
extern const struct flash_if_spi_nor_ops flash_if_spi_nor_py25q128ha_ops;
extern const struct flash_if_spi_nor_ops flash_if_spi_nor_zb25vq128d_ops;

_EXT_RAM int32_t flash_if_spi_nor_cmd(uint8_t idx, unsigned int cmd, unsigned int addr,
                                      unsigned int bytes, unsigned int *pdata, unsigned int *retdata);
_EXT_RAM int32_t flash_if_spi_nor_write_enable(uint8_t idx);
_EXT_RAM int32_t flash_if_spi_nor_wait_write_done(uint8_t idx);
_EXT_RAM int32_t flash_if_spi_nor_sr_activate_volatile(uint8_t idx, uint8_t id);
_EXT_RAM int32_t flash_if_spi_nor_sr_update_bits_volatile(uint8_t idx, uint8_t id,
                                                          uint32_t mask, uint32_t value);
_EXT_RAM int32_t flash_if_spi_nor_sr_update_bits_persistent(uint8_t idx, uint8_t id,
                                                            uint32_t mask, uint32_t value);
