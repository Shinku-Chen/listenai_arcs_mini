#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "platform.h"
#include "spiflash.h"

#ifdef CONFIG_DUAL_FLASH
#define FLASH_IF_PROTECT_FULL_SIZE (32U * 1024U * 1024U)
#else
#define FLASH_IF_PROTECT_FULL_SIZE (16U * 1024U * 1024U)
#endif

_EXT_RAM int32_t flash_if_protect_init(FLASH_DEV *dev);
/* HAL-private crash-path helper. It changes volatile NOR protection without
 * coordinating the peer core; normal clients must use
 * flash_if_write_protection_set(). */
_EXT_RAM int32_t flash_if_write_protection_set_no_halt(FLASH_DEV *dev, bool enable,
                                                        size_t offset, size_t len);
