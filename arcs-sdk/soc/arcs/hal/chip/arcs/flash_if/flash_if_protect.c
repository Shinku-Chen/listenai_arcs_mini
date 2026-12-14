#include <string.h>
#include "flash_if_protect.h"
#include "spi_nor/flash_if_spi_nor_ops.h"
#include "platform.h"
#include "arcs_ap.h"
#include "log_print.h"

#ifndef CFG_FLASH_IF_AUTO_PROTECT
#error "flash_if_protect.c requires CFG_FLASH_IF_AUTO_PROTECT"
#endif

#define FLASH_IF_OP_VSR_WREN    0x50U
#define FLASH_IF_OP_RESET_EN    0x66U
#define FLASH_IF_OP_RESET       0x99U

static FLASH_DEV flash_if_protect_dev;
static bool flash_if_protect_initialized;
#define flash_dev flash_if_protect_dev

struct flash_if_protect_state {
    uint32_t jedec_id;
    const struct flash_if_spi_nor_ops *ops;
    bool ready;
};

#ifdef CONFIG_DUAL_FLASH
#define FLASH_IF_FLASH_COUNT 2U
/* flash 0 occupies one configured window; flash 1 may appear on either side. */
#define FLASH_IF_PROTECT_MAX_SEGMENTS 3U
#else
#define FLASH_IF_FLASH_COUNT 1U
#define FLASH_IF_PROTECT_MAX_SEGMENTS 1U
#endif

struct flash_if_protect_segment {
    uint8_t idx;
    size_t offset;
    size_t len;
    const struct flash_if_spi_nor_ops *ops;
    bool active;
};

struct flash_if_protect_context {
    uint8_t count;
    struct flash_if_protect_segment segments[FLASH_IF_PROTECT_MAX_SEGMENTS];
};

static struct flash_if_protect_state flash_if_protect_states[FLASH_IF_FLASH_COUNT];

static _EXT_RAM int32_t flash_if_protect_end(struct flash_if_protect_context *ctx);
static _EXT_RAM int32_t flash_if_protect_build_range(size_t offset, size_t len, struct flash_if_protect_context *ctx);

static const struct flash_if_spi_nor_ops * const flash_if_spi_nor_ops_list[] = {
    &flash_if_spi_nor_zb25vq128d_ops,
    &flash_if_spi_nor_en25qx64a_ops,
    &flash_if_spi_nor_en25qx128a_ops,
    &flash_if_spi_nor_py25q128ha_ops,
    NULL,
};

static _EXT_RAM uint8_t flash_if_idx_from_offset(size_t offset)
{
#ifdef CONFIG_DUAL_FLASH
    uint32_t page = (uint32_t)offset >> 12;
    uint32_t config = inw(0x47600054);
    uint32_t config_low = config & 0xFFFF;
    uint32_t config_high = (config >> 16) & 0xFFFF;

    if (page >= config_low && page < config_high) {
        return 0;
    }

    return 1;
#else
    (void)offset;
    return 0;
#endif
}

static _EXT_RAM size_t flash_if_next_boundary(size_t offset)
{
#ifdef CONFIG_DUAL_FLASH
    uint32_t config = inw(0x47600054);
    size_t flash0_low = (size_t)(config & 0xFFFFU) << 12;
    size_t flash0_high = (size_t)((config >> 16) & 0xFFFFU) << 12;

    if (offset < flash0_low) {
        return flash0_low;
    }
    if (offset < flash0_high) {
        return flash0_high;
    }
#else
    (void)offset;
#endif

    return SIZE_MAX;
}

static _EXT_RAM void flash_if_select_idx(uint8_t idx)
{
#ifdef CONFIG_DUAL_FLASH
    if (idx == 1) {
        outw(0x47600058, 0xffff0006);
    } else {
        outw(0x47600058, 0xffff0009);
    }
#else
    (void)idx;
#endif
}

static _EXT_RAM void flash_if_select_all(void)
{
#ifdef CONFIG_DUAL_FLASH
    outw(0x47600058, 0xffff0000);
#endif
}

static _EXT_RAM const struct flash_if_spi_nor_ops *flash_if_spi_nor_ops_find(uint32_t jedec_id)
{
    for (uint32_t i = 0; flash_if_spi_nor_ops_list[i] != NULL; i++) {
        const struct flash_if_spi_nor_ops *ops = flash_if_spi_nor_ops_list[i];

        if (ops->match != NULL && ops->match(jedec_id)) {
            return ops;
        }
    }

    return NULL;
}

_EXT_RAM int32_t flash_if_spi_nor_cmd(uint8_t idx, unsigned int cmd, unsigned int addr,
                                      unsigned int bytes, unsigned int *pdata, unsigned int *retdata)
{
    int32_t ret;

    flash_if_select_idx(idx);
    ret = spirom_cmd_send(&flash_dev, cmd, addr, bytes, pdata, retdata);
    flash_if_select_all();

    return ret;
}

static _EXT_RAM int32_t flash_if_wait_wel_set(uint8_t idx)
{
    uint32_t sr1 = 0;

    for (uint32_t i = 1; i < flash_dev.timeout; i++) {
        if (flash_status_register_get_by_idx(idx, &flash_dev, 1, &sr1) != 0) {
            return -1;
        }
        if ((sr1 & SPIROM_SR_WEL_MASK) != 0) {
            return 0;
        }
    }

    return -1;
}

_EXT_RAM int32_t flash_if_spi_nor_wait_write_done(uint8_t idx)
{
    uint32_t sr1 = 0;

    for (uint32_t i = 1; i < flash_dev.timeout; i++) {
        if (flash_status_register_get_by_idx(idx, &flash_dev, 1, &sr1) != 0) {
            return -1;
        }
        if ((sr1 & (SPIROM_SR_WIP_MASK | SPIROM_SR_WEL_MASK)) == 0) {
            return 0;
        }
    }

    return -1;
}

_EXT_RAM int32_t flash_if_spi_nor_write_enable(uint8_t idx)
{
    unsigned int out = 0;

    if (flash_if_spi_nor_cmd(idx, SPIROM_CMD_WREN, 0, 0, NULL, &out) != 0) {
        return -1;
    }

    return flash_if_wait_wel_set(idx);
}

static _EXT_RAM int32_t flash_if_spi_nor_reset(uint8_t idx)
{
    unsigned long base = flash_dev.base_addr;
    unsigned int dctrl;
    int32_t ret;

    flash_if_select_idx(idx);
    dctrl = spib_prepare_dctrl2(0x1, 0x0, SPIB_TM_NONE, 0, 0, 0, 0, 0, 0);

    spib_exe_cmmd2(base, FLASH_IF_OP_RESET_EN, 0, dctrl);
    ret = spib_wait_spi(base);
    if (ret == 0) {
        spib_exe_cmmd2(base, FLASH_IF_OP_RESET, 0, dctrl);
        ret = spib_wait_spi(base);
    }
    flash_if_select_all();
    if (ret != 0) {
        return ret;
    }

    /* A status read succeeds only after reset recovery and also confirms that
     * volatile status has been discarded in favor of the NV baseline. */
    for (uint32_t i = 1; i < flash_dev.timeout; i++) {
        uint32_t sr1 = 0;

        if (flash_status_register_get_by_idx(idx, &flash_dev, 1, &sr1) == 0 &&
            (sr1 & SPIROM_SR_WIP_MASK) == 0) {
            return 0;
        }
    }

    return -1;
}

static _EXT_RAM int32_t flash_if_vsr_write_by_idx(uint8_t idx, uint8_t id, uint32_t value)
{
    unsigned long base = flash_dev.base_addr;
    unsigned int cmd;
    unsigned int dctrl;
    unsigned int out = 0;
    int ret;

    if (id == 1) {
        cmd = SPIROM_CMD_WRSR;
    } else if (id == 2) {
        cmd = SPIROM_CMD_WRSR2;
    } else if (id == 3) {
        cmd = SPIROM_CMD_WRSR3;
    } else {
        return -1;
    }

    flash_if_select_idx(idx);

    ret = spib_wait_spi(base);
    if (ret != 0) {
        flash_if_select_all();
        return -1;
    }

    spib_clr_fifo(base);
    dctrl = spib_prepare_dctrl2(0x1, 0x0, SPIB_TM_NONE, 0, 0, 0, 0, 0, 0);
    spib_exe_cmmd2(base, FLASH_IF_OP_VSR_WREN, 0, dctrl);
    ret = spib_wait_spi(base);
    if (ret != 0) {
        flash_if_select_all();
        return -1;
    }

    ret = spirom_cmd_send(&flash_dev, cmd, value & 0xFFU, 0, NULL, &out);
    flash_if_select_all();
    if (ret != 0) {
        return -1;
    }

    return flash_if_spi_nor_wait_write_done(idx);
}

static _EXT_RAM int32_t flash_if_spi_nor_sr_verify(uint8_t idx, uint8_t id,
                                                    uint32_t mask, uint32_t value)
{
    uint32_t sr = 0;
    int32_t ret = flash_status_register_get_by_idx(idx, &flash_dev, id, &sr);

    if (ret != 0) {
        return ret;
    }

    if ((sr & mask) != (value & mask)) {
        CLOGW("flash auto protect: SR%d verify failed, idx=%d, mask=0x%x, target=0x%x, read=0x%x\n",
              id, idx, mask, value & mask, sr & mask);
        return -1;
    }

    return 0;
}

_EXT_RAM int32_t flash_if_spi_nor_sr_activate_volatile(uint8_t idx, uint8_t id)
{
    uint32_t sr = 0;
    int32_t ret;

    if (idx >= FLASH_IF_FLASH_COUNT || id < 1 || id > 3) {
        return -1;
    }

    ret = flash_status_register_get_by_idx(idx, &flash_dev, id, &sr);
    if (ret != 0) {
        return ret;
    }

    return flash_if_vsr_write_by_idx(idx, id, sr);
}

_EXT_RAM int32_t flash_if_spi_nor_sr_update_bits_volatile(uint8_t idx, uint8_t id,
                                                          uint32_t mask, uint32_t value)
{
    uint32_t sr = 0;
    uint32_t new_sr;
    int32_t ret;

    if (idx >= FLASH_IF_FLASH_COUNT) {
        return -1;
    }

    ret = flash_status_register_get_by_idx(idx, &flash_dev, id, &sr);
    if (ret != 0) {
        return ret;
    }

    new_sr = (sr & ~mask) | (value & mask);
    if (new_sr == sr) {
        return 0;
    }

    ret = flash_if_vsr_write_by_idx(idx, id, new_sr);
    if (ret != 0) {
        CLOGW("flash auto protect: volatile SR%d update failed, idx=%d, ret=%d\n", id, idx, ret);
        return ret;
    }

    return flash_if_spi_nor_sr_verify(idx, id, mask, new_sr);
}

_EXT_RAM int32_t flash_if_spi_nor_sr_update_bits_persistent(uint8_t idx, uint8_t id,
                                                            uint32_t mask, uint32_t value)
{
    uint32_t sr = 0;
    uint32_t new_sr;
    uint32_t out = 0;
    int32_t ret;
    bool old_w_protect;

    if (idx >= FLASH_IF_FLASH_COUNT) {
        return -1;
    }

    ret = flash_status_register_get_by_idx(idx, &flash_dev, id, &sr);
    if (ret != 0) {
        return ret;
    }

    new_sr = (sr & ~mask) | (value & mask);
    if (new_sr == sr) {
        return 0;
    }

    old_w_protect = flash_dev.w_protect;
    flash_write_protection_set(&flash_dev, false);
    ret = flash_status_register_set_by_idx(idx, &flash_dev, id, new_sr & 0xFFU, &out);
    flash_write_protection_set(&flash_dev, old_w_protect);
    if (ret != 0) {
        CLOGW("flash auto protect: persistent SR%d update failed, idx=%d, ret=%d\n", id, idx, ret);
        return ret;
    }

    return flash_if_spi_nor_sr_verify(idx, id, mask, new_sr);
}

static _EXT_RAM int32_t flash_if_protect_init_one(uint8_t idx)
{
    uint32_t jedec_id = 0;
    uint32_t sr1 = 0;
    const struct flash_if_spi_nor_ops *ops;
    int32_t ret;

    flash_if_protect_states[idx].ready = false;
    flash_if_protect_states[idx].ops = NULL;

#ifdef CONFIG_DUAL_FLASH
    ret = flash_read_jedec_id_by_idx(&flash_dev, &jedec_id, idx);
#else
    (void)idx;
    ret = flash_read_jedec_id(&flash_dev, &jedec_id);
#endif
    if (ret != 0) {
        CLOGW("flash auto protect: read JEDEC failed, idx=%d, ret=%d\n", idx, ret);
        return ret;
    }

    ops = flash_if_spi_nor_ops_find(jedec_id);
    flash_if_protect_states[idx].jedec_id = jedec_id;
    flash_if_protect_states[idx].ops = ops;

    if (ops == NULL) {
        CLOGW("flash auto protect: persistent baseline unsupported, JEDEC=0x%x, idx=%d\n",
              jedec_id, idx);
        return -1;
    }

    /* Discard a stale volatile override first, so init always inspects and
     * establishes the actual non-volatile baseline. */
    ret = flash_if_spi_nor_reset(idx);
    if (ret != 0) {
        CLOGW("flash auto protect: reset failed, idx=%d, ret=%d\n", idx, ret);
        return ret;
    }

    if (flash_status_register_get_by_idx(idx, &flash_dev, 1, &sr1) == 0) {
        CLOGI("flash auto protect: idx=%d persistent SR1 at init 0x%x\n", idx, sr1 & 0xFFU);
    }

    ret = ops->init != NULL ? ops->init(idx) : 0;
    if (ret == 0) {
        flash_if_protect_states[idx].ready = true;
        CLOGI("flash auto protect: %s ready, idx=%d, JEDEC=0x%x\n", ops->name, idx, jedec_id);
    }

    return ret;
}

_EXT_RAM int32_t flash_if_protect_init(FLASH_DEV *dev)
{
    if (dev == NULL) {
        return -1;
    }

    /* flash_if, OTA and crash memdump can initialize through different
     * FLASH_DEV objects. Keep one stable internal copy instead of retaining
     * or rebinding a caller-owned pointer. All clients address the same
     * physical controller and share the same hardware protection state. */
    if (flash_if_protect_initialized) {
        return 0;
    }
    flash_if_protect_dev = *dev;

    for (uint8_t idx = 0; idx < FLASH_IF_FLASH_COUNT; idx++) {
        int32_t ret = flash_if_protect_init_one(idx);

        if (ret != 0) {
            return ret;
        }
    }

    flash_if_protect_initialized = true;
    return 0;
}

static _EXT_RAM int32_t flash_if_protect_build_range(size_t offset, size_t len, struct flash_if_protect_context *ctx)
{
    size_t current = offset;
    size_t remaining = len;
    if (ctx == NULL || (len != 0 && offset > SIZE_MAX - len)) return -1;
    memset(ctx, 0, sizeof(*ctx));
    while (remaining != 0) {
        struct flash_if_protect_segment *segment;
        struct flash_if_protect_state *state;
        size_t boundary;
        size_t segment_len = remaining;
        if (ctx->count >= FLASH_IF_PROTECT_MAX_SEGMENTS) return -1;
        segment = &ctx->segments[ctx->count++];
        segment->idx = flash_if_idx_from_offset(current);
        if (segment->idx >= FLASH_IF_FLASH_COUNT) return -1;
        boundary = flash_if_next_boundary(current);
        if (boundary != SIZE_MAX && segment_len > boundary - current) segment_len = boundary - current;
        if (segment_len == 0) return -1;
        state = &flash_if_protect_states[segment->idx];
        if (!state->ready || state->ops == NULL) return -1;
        segment->ops = state->ops;
        segment->offset = current;
        segment->len = segment_len;
        segment->active = true;
        current += segment_len;
        remaining -= segment_len;
    }
    return 0;
}

static _EXT_RAM int32_t flash_if_protect_begin(size_t offset, size_t len, struct flash_if_protect_context *ctx)
{
    int32_t ret = flash_if_protect_build_range(offset, len, ctx);
    uint8_t i;
    if (ret != 0) return ret;
    for (i = 0; i < ctx->count; i++) {
        struct flash_if_protect_segment *segment = &ctx->segments[i];
        if (segment->ops->unlock != NULL && segment->ops->unlock(segment->idx, segment->offset, segment->len) != 0) {
            (void)flash_if_protect_end(ctx);
            return -1;
        }
    }
    return 0;
}

_EXT_RAM int32_t flash_if_write_protection_set_no_halt(FLASH_DEV *dev, bool enable, size_t offset, size_t len)
{
    struct flash_if_protect_context ctx;
    int32_t ret = flash_if_protect_build_range(offset, len, &ctx);
    if (dev == NULL || ret != 0) return -1;
    if (!enable) {
        for (uint8_t i = 0; i < ctx.count; i++) {
            struct flash_if_protect_segment *segment = &ctx.segments[i];
            if (segment->ops->unlock != NULL && segment->ops->unlock(segment->idx, segment->offset, segment->len) != 0) {
                (void)flash_if_protect_end(&ctx);
                return -1;
            }
        }
        return flash_write_protection_set(dev, false);
    }
    ret = flash_write_protection_set(dev, true);
    if (flash_if_protect_end(&ctx) != 0) ret = -1;
    return ret;
}

static _EXT_RAM int32_t flash_if_protect_end(struct flash_if_protect_context *ctx)
{
    int32_t ret = 0;

    if (ctx == NULL) {
        return 0;
    }

    while (ctx->count != 0) {
        struct flash_if_protect_segment *segment = &ctx->segments[--ctx->count];

        if (!segment->active || segment->ops == NULL || segment->ops->lock == NULL) {
            continue;
        }

        if (segment->ops->lock(segment->idx, segment->offset, segment->len) != 0) {
            ret = -1;
        }
        segment->active = false;
    }

    return ret;
}

#undef flash_dev
