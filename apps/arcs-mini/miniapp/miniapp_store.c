#include "miniapp_store.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "lisa_flash.h"
#include "lisa_mem.h"
#include "mbedtls/md5.h"

/* All three board partition tables reserve [0xfc0000, 0x1000000). */
#define STORE_BASE 0xfc0000u
#define SLOT_SIZE 0x20000u
#define SOURCE_OFFSET 512u
#define STORE_MAGIC 0x3143414du

typedef struct {
    uint32_t magic;
    uint32_t generation;
    miniapp_package_t package;
    uint8_t digest[16];
} store_header_t;

/* Format written before api_version was added to miniapp_package_t. Keep the
 * exact wire layout so upgraded firmware can validate and restore it. */
typedef struct {
    char id[MINIAPP_ID_MAX + 1];
    char version[MINIAPP_VERSION_MAX + 1];
    char name[MINIAPP_NAME_MAX + 1];
    char hash[33];
    uint32_t size;
} store_package_v1_t;

typedef struct {
    uint32_t magic;
    uint32_t generation;
    store_package_v1_t package;
    uint8_t digest[16];
} store_header_v1_t;

_Static_assert(sizeof(store_header_t) <= SOURCE_OFFSET, "store header too large");
_Static_assert(SOURCE_OFFSET + MINIAPP_SOURCE_MAX <= SLOT_SIZE, "store slot too small");
static SemaphoreHandle_t s_lock;
static bool s_reset;

int miniapp_store_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    return s_lock ? 0 : -1;
}

static lisa_device_t *store_flash(void)
{
    lisa_device_t *flash = lisa_device_get("flash0");
    return flash && lisa_device_ready(flash) ? flash : NULL;
}

static void digest_record(const store_header_t *header, const char *source, uint8_t digest[16])
{
    mbedtls_md5_context ctx;
    mbedtls_md5_init(&ctx);
    mbedtls_md5_starts(&ctx);
    mbedtls_md5_update(&ctx, (const uint8_t *)header, offsetof(store_header_t, digest));
    mbedtls_md5_update(&ctx, (const uint8_t *)source, header->package.size);
    mbedtls_md5_finish(&ctx, digest);
    mbedtls_md5_free(&ctx);
}

static void digest_record_v1(const store_header_v1_t *header, const char *source, uint8_t digest[16])
{
    mbedtls_md5_context ctx;
    mbedtls_md5_init(&ctx);
    mbedtls_md5_starts(&ctx);
    mbedtls_md5_update(&ctx, (const uint8_t *)header, offsetof(store_header_v1_t, digest));
    mbedtls_md5_update(&ctx, (const uint8_t *)source, header->package.size);
    mbedtls_md5_finish(&ctx, digest);
    mbedtls_md5_free(&ctx);
}

/* Caller holds s_lock. Check bounds before allocating or reading source. */
static char *read_slot(lisa_device_t *flash, unsigned slot, store_header_t *header, bool *failed,
                       bool *legacy)
{
    uint32_t base = STORE_BASE + slot * SLOT_SIZE;
    if (lisa_flash_read(flash, base, header, sizeof(*header)) < 0) {
        *failed = true;
        return NULL;
    }
    if (legacy) *legacy = false;
    bool valid_new = header->magic == STORE_MAGIC && header->package.size &&
        header->package.size <= MINIAPP_SOURCE_MAX && header->package.id[0] &&
        memchr(header->package.id, 0, sizeof(header->package.id)) &&
        memchr(header->package.version, 0, sizeof(header->package.version)) &&
        memchr(header->package.name, 0, sizeof(header->package.name)) &&
        memchr(header->package.hash, 0, sizeof(header->package.hash));
    char *source = NULL;
    uint8_t digest[16];
    if (valid_new) {
        source = lisa_mem_alloc(header->package.size + 1);
        if (!source) { *failed = true; return NULL; }
        if (lisa_flash_read(flash, base + SOURCE_OFFSET, source, header->package.size) < 0) {
            *failed = true;
            lisa_mem_free(source);
            return NULL;
        }
        digest_record(header, source, digest);
        if (!memcmp(digest, header->digest, sizeof(digest)) && !memchr(source, 0, header->package.size)) {
            source[header->package.size] = 0;
            return source;
        }
        lisa_mem_free(source);
    }

    /* Retry using the pre-api_version header layout. The source offset is
     * unchanged, so old records can be validated without rewriting Flash. */
    store_header_v1_t old;
    if (lisa_flash_read(flash, base, &old, sizeof(old)) < 0 || old.magic != STORE_MAGIC ||
        !old.package.size || old.package.size > MINIAPP_SOURCE_MAX ||
        !memchr(old.package.id, 0, sizeof(old.package.id)) ||
        !memchr(old.package.version, 0, sizeof(old.package.version)) ||
        !memchr(old.package.name, 0, sizeof(old.package.name)) ||
        !memchr(old.package.hash, 0, sizeof(old.package.hash))) {
        return NULL;
    }
    source = lisa_mem_alloc(old.package.size + 1);
    if (!source) { *failed = true; return NULL; }
    if (lisa_flash_read(flash, base + SOURCE_OFFSET, source, old.package.size) < 0) {
        *failed = true;
        lisa_mem_free(source);
        return NULL;
    }
    digest_record_v1(&old, source, digest);
    if (memcmp(digest, old.digest, sizeof(digest)) || memchr(source, 0, old.package.size)) {
        lisa_mem_free(source);
        return NULL;
    }
    header->magic = old.magic;
    header->generation = old.generation;
    memcpy(&header->package, &old.package, sizeof(old.package));
    header->package.api_version = MINIAPP_LEGACY_API_VERSION;
    if (legacy) *legacy = true;
    source[header->package.size] = 0;
    return source;
}

static int newest_slot(store_header_t headers[2], char *sources[2])
{
    if (!sources[0]) return sources[1] ? 1 : -1;
    if (!sources[1]) return 0;
    return (int32_t)(headers[1].generation - headers[0].generation) > 0 ? 1 : 0;
}

char *miniapp_store_load(miniapp_package_t *package)
{
    lisa_device_t *flash = store_flash();
    if (!s_lock || !flash) return NULL;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool failed = false;
    store_header_t headers[2];
    char *sources[2] = {NULL, NULL};
    if (!s_reset) {
        sources[0] = read_slot(flash, 0, &headers[0], &failed, NULL);
        sources[1] = read_slot(flash, 1, &headers[1], &failed, NULL);
    }
    /* An unreadable copy may be newer. Only corrupt/empty records can be
     * skipped; transient I/O or allocation failures must not roll back apps. */
    int slot = failed ? -1 : newest_slot(headers, sources);
    char *source = slot < 0 ? NULL : sources[slot];
    if (slot >= 0) *package = headers[slot].package;
    for (int i = 0; i < 2; ++i) if (i != slot) lisa_mem_free(sources[i]);
    xSemaphoreGive(s_lock);
    return source;
}

int miniapp_store_save(const miniapp_package_t *package, const char *source)
{
    lisa_device_t *flash = store_flash();
    if (!s_lock || !flash || !package || !source || !package->size ||
        package->size > MINIAPP_SOURCE_MAX) return -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int result = -1;
    if (s_reset) goto done;
    bool failed = false;
    store_header_t headers[2];
    char *sources[2];
    sources[0] = read_slot(flash, 0, &headers[0], &failed, NULL);
    sources[1] = read_slot(flash, 1, &headers[1], &failed, NULL);
    int previous = newest_slot(headers, sources);
    bool same = previous >= 0 && !memcmp(&headers[previous].package, package, sizeof(*package)) &&
                !memcmp(sources[previous], source, package->size);
    lisa_mem_free(sources[0]);
    lisa_mem_free(sources[1]);
    if (failed) goto done;
    if (same) { result = 0; goto done; }
    unsigned target = previous == 0 ? 1 : 0;
    store_header_t header = {0};
    header.magic = STORE_MAGIC;
    header.generation = previous < 0 ? 1 : headers[previous].generation + 1;
    header.package = *package;
    digest_record(&header, source, header.digest);
    uint32_t base = STORE_BASE + target * SLOT_SIZE;
    if (lisa_flash_erase(flash, base, SLOT_SIZE) < 0) goto done;
    /* Commit metadata last: interrupted writes leave the previous slot usable. */
    for (uint32_t pos = 0; pos < package->size; pos += 256) {
        uint32_t size = package->size - pos;
        if (size > 256) size = 256;
        if (lisa_flash_write(flash, base + SOURCE_OFFSET + pos, source + pos, size) < 0) goto done;
    }
    if (lisa_flash_write(flash, base, &header, sizeof(header)) < 0) goto done;
    char *verify = read_slot(flash, target, &headers[target], &failed, NULL);
    if (verify) { result = 0; lisa_mem_free(verify); }
done:
    xSemaphoreGive(s_lock);
    return result;
}

int miniapp_store_clear(void)
{
    lisa_device_t *flash = store_flash();
    if (!s_lock || !flash) return -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_reset = true;
    int first = lisa_flash_erase(flash, STORE_BASE, SLOT_SIZE);
    int second = lisa_flash_erase(flash, STORE_BASE + SLOT_SIZE, SLOT_SIZE);
    xSemaphoreGive(s_lock);
    return first < 0 || second < 0 ? -1 : 0;
}

struct miniapp_source {
    unsigned slot;
    store_header_t header;
    bool legacy;
    store_header_v1_t legacy_header;
};

miniapp_source_t *miniapp_source_acquire(void)
{
    lisa_device_t *flash = store_flash();
    if (!s_lock || !flash) return NULL;
    miniapp_source_t *record = lisa_mem_alloc(sizeof(*record));
    if (!record) return NULL;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool failed = false;
    store_header_t headers[2];
    bool legacy[2] = {false, false};
    char *sources[2] = {NULL, NULL};
    if (!s_reset) {
        sources[0] = read_slot(flash, 0, &headers[0], &failed, &legacy[0]);
        sources[1] = read_slot(flash, 1, &headers[1], &failed, &legacy[1]);
    }
    int slot = failed ? -1 : newest_slot(headers, sources);
    if (slot >= 0) {
        record->slot = slot;
        record->header = headers[slot];
        record->legacy = legacy[slot];
        if (record->legacy) {
            uint32_t base = STORE_BASE + slot * SLOT_SIZE;
            (void)lisa_flash_read(flash, base, &record->legacy_header, sizeof(record->legacy_header));
        }
    }
    lisa_mem_free(sources[0]);
    lisa_mem_free(sources[1]);
    xSemaphoreGive(s_lock);
    if (slot < 0) { lisa_mem_free(record); return NULL; }
    return record;
}

void miniapp_source_release(miniapp_source_t *source)
{
    lisa_mem_free(source);
}

size_t miniapp_source_size(const miniapp_source_t *source)
{
    return source->header.package.size;
}

int miniapp_source_read(const miniapp_source_t *source, size_t offset, void *data, size_t size)
{
    lisa_device_t *flash = store_flash();
    if (!s_lock || !flash || !source || offset > source->header.package.size ||
        size > source->header.package.size - offset) return -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    store_header_t header;
    uint32_t base = STORE_BASE + source->slot * SLOT_SIZE;
    int result = -1;
    /* Check identity even for the final zero-byte read before SYNC_DONE.
     * Never report success for a transfer interrupted by replacement/reset. */
    bool identity_ok = false;
    if (!s_reset && source->legacy) {
        store_header_v1_t old;
        identity_ok = lisa_flash_read(flash, base, &old, sizeof(old)) >= 0 &&
                      !memcmp(&old, &source->legacy_header, sizeof(old));
    } else if (!s_reset && lisa_flash_read(flash, base, &header, sizeof(header)) >= 0) {
        identity_ok = !memcmp(&header, &source->header, sizeof(header));
    }
    if (identity_ok) {
        result = size ? lisa_flash_read(flash, base + SOURCE_OFFSET + offset, data, size) : 0;
    }
    xSemaphoreGive(s_lock);
    return result < 0 ? -1 : 0;
}
