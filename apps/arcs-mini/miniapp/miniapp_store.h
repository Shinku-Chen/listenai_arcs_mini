#ifndef MINIAPP_STORE_H
#define MINIAPP_STORE_H

#include "miniapp.h"

int miniapp_store_init(void);
int miniapp_store_save(const miniapp_package_t *package, const char *source);
/* Returns an owned source buffer, or NULL for an empty/invalid store. */
char *miniapp_store_load(miniapp_package_t *package);
/* Fence late downloads until reboot, then erase both copies. */
int miniapp_store_clear(void);

/* A small Flash record handle, not a resident copy of the Lua source.
 * Reads fail if a subsequent installation overwrites the selected slot. */
typedef struct miniapp_source miniapp_source_t;
miniapp_source_t *miniapp_source_acquire(void);
void miniapp_source_release(miniapp_source_t *source);
size_t miniapp_source_size(const miniapp_source_t *source);
int miniapp_source_read(const miniapp_source_t *source, size_t offset, void *data, size_t size);

#endif
