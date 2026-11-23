#include "miniapp.h"
#include "miniapp_ai.h"
#include "lauxlib.h"
#include "lua.h"
#include "lsfs.h"
#include "lisa_mem.h"
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"

#define FS_MAX_HANDLES 4
#define FS_MAX_REQUESTS 4
#define FS_MAX_PATH MINIAPP_SANDBOX_PATH_MAX
#define FS_MAX_ENTRIES 64
#define FS_MAX_FILE_BYTES (512u * 1024u)
#define FS_IDLE_TIMEOUT_MS 30000u
#define FS_MAX_CHUNK_BYTES 4096u

typedef enum { FS_REQ_SPACE, FS_REQ_LIST, FS_REQ_STAT, FS_REQ_MKDIR, FS_REQ_REMOVE, FS_REQ_RMDIR, FS_REQ_WRITE_FILE } fs_req_kind_t;
typedef enum { FS_FILE_OPENING, FS_FILE_READY, FS_FILE_DRAINING } fs_file_state_t;
typedef struct {
    bool used, active, done, recursive, has_next;
    lua_State *owner;
    uint32_t id;
    fs_req_kind_t kind;
    bool overwrite;
    uint32_t blob_id;
    char path[FS_MAX_PATH], error[32];
    char *data;
    size_t data_len, offset, limit, next_offset, entry_count, bytes_written;
    struct lsfs_dirent *entries;
    struct lsfs_dirent stat;
    struct lsfs_statvfs space;
} fs_request_t;
typedef struct {
    bool used, active, event_pending, failed;
    lua_State *owner;
    uint32_t id;
    struct lsfs_file_t file;
    char path[FS_MAX_PATH], error[32];
    fs_file_state_t state;
    bool overwrite;
    TickType_t last_progress;
    size_t bytes_written, position;
} fs_handle_t;

static fs_request_t s_requests[FS_MAX_REQUESTS];
static fs_handle_t s_handles[FS_MAX_HANDLES];
static uint32_t s_next_request_id = 1, s_next_file_id = 1;

static const char *fs_error(int rc)
{
    if (rc == -ENOENT) return "not_found";
    if (rc == -EEXIST) return "already_exists";
    if (rc == -ENOSPC) return "storage_full";
    if (rc == -EINVAL || rc == -EISDIR || rc == -ENOTDIR) return "invalid_argument";
    if (rc == -ENOTEMPTY) return "invalid_state";
    if (rc == -EBUSY) return "busy";
    if (rc == -ELOOP) return "too_large";
    return "io_error";
}

/* The filesystem layer reports different errno values depending on whether
 * the card was removed before mount, during a probe, or after unmount. Keep
 * those hardware states visible to Lua as one actionable error. */
static bool fs_storage_missing(int rc)
{
    if (rc == -ENODEV || rc == -ENXIO) return true;
#ifdef ENOMEDIUM
    if (rc == -ENOMEDIUM) return true;
#endif
    return false;
}

static const char *fs_error_from_rc(int rc)
{
    return fs_storage_missing(rc) ? "storage_unavailable" : fs_error(rc);
}

static bool fs_storage_available(void)
{
    struct lsfs_statvfs st;
    return lsfs_statvfs("/SD:", &st) == 0;
}

static bool fs_app_dir(lua_State *L, char *out, size_t cap)
{
    const char *id = miniapp_vm_id(L);
    char app[MINIAPP_APP_DIR_MAX];
    if (!miniapp_app_dir_name(id, app, sizeof(app))) return false;
    return snprintf(out, cap, "/SD:/miniapp/%s", app) < (int)cap;
}

static bool fs_valid_relative(const char *name, size_t len, bool allow_root)
{
    if (!name || !len) return allow_root;
    if (allow_root && len == 1 && name[0] == '/') return true;
    if (len > 256 || name[0] == '/' || name[len - 1] == '/' || memchr(name, 0, len)) return false;
    size_t i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)name[i++];
        if (c < 0x80) continue;
        if (c < 0xC2) return false;
        unsigned need = c < 0xE0 ? 1u : c < 0xF0 ? 2u : c < 0xF5 ? 3u : 0u;
        if (!need || i + need > len) return false;
        if ((name[i] & 0xC0) != 0x80 ||
            (need > 1u && (name[i + 1u] & 0xC0) != 0x80) ||
            (need > 2u && (name[i + 2u] & 0xC0) != 0x80)) return false;
        if ((c == 0xE0 && (unsigned char)name[i] < 0xA0) ||
            (c == 0xED && (unsigned char)name[i] >= 0xA0) ||
            (c == 0xF0 && (unsigned char)name[i] < 0x90) ||
            (c == 0xF4 && (unsigned char)name[i] >= 0x90)) return false;
        i += need;
    }
    if (strchr(name, ':') || strchr(name, '\\')) return false;
    const char *p = name, *end = name + len;
    while (p < end) {
        const char *slash = memchr(p, '/', (size_t)(end - p));
        const char *part_end = slash ? slash : end;
        size_t part_len = (size_t)(part_end - p);
        if (!part_len || (part_len == 1 && p[0] == '.') || (part_len == 2 && p[0] == '.' && p[1] == '.')) return false;
        p = slash ? slash + 1 : end;
    }
    return true;
}

static bool fs_resolve(lua_State *L, const char *name, size_t len, bool allow_root, char *out, size_t cap)
{
    char root[FS_MAX_PATH];
    if (!fs_app_dir(L, root, sizeof(root)) || !fs_valid_relative(name, len, allow_root)) return false;
    if (allow_root && len == 1 && name[0] == '/') return snprintf(out, cap, "%s", root) < (int)cap;
    return snprintf(out, cap, "%s/%.*s", root, (int)len, name) < (int)cap;
}

static bool fs_paths_related(const char *a, const char *b)
{
    size_t a_len = strlen(a), b_len = strlen(b);
    if (!strcmp(a, b)) return true;
    if (a_len < b_len && !strncmp(a, b, a_len) && b[a_len] == '/') return true;
    if (b_len < a_len && !strncmp(a, b, b_len) && a[b_len] == '/') return true;
    return false;
}

static bool fs_kind_mutates(fs_req_kind_t kind)
{
    return kind == FS_REQ_MKDIR || kind == FS_REQ_REMOVE || kind == FS_REQ_RMDIR ||
           kind == FS_REQ_WRITE_FILE;
}

static bool fs_path_busy(lua_State *L, const char *path, fs_req_kind_t kind,
                         const fs_request_t *request, const fs_handle_t *handle)
{
    bool mutating = handle || fs_kind_mutates(kind);
    if (!mutating) return false;
    for (size_t i = 0; i < FS_MAX_REQUESTS; ++i) {
        const fs_request_t *other = &s_requests[i];
        if (other != request && other->used && other->owner == L && other->path[0] &&
            fs_kind_mutates(other->kind) &&
            fs_paths_related(path, other->path)) return true;
    }
    for (size_t i = 0; i < FS_MAX_HANDLES; ++i) {
        const fs_handle_t *other = &s_handles[i];
        if (other != handle && other->used && other->owner == L && other->path[0] &&
            fs_paths_related(path, other->path)) return true;
    }
    const char *relative = strstr(path, "/miniapp/");
    if (!relative) return false;
    relative += strlen("/miniapp/");
    relative = strchr(relative, '/');
    return relative && relative[1] && miniapp_ai_storage_path_busy(L, relative + 1);
}

static int fs_root(lua_State *L, char *path, size_t cap)
{
    if (!fs_app_dir(L, path, cap)) return -EINVAL;
    int rc = lsfs_mkdir("/SD:/miniapp");
    if (rc && rc != -EEXIST) return rc;
    rc = lsfs_mkdir(path);
    return rc == -EEXIST ? 0 : rc;
}

static fs_request_t *fs_request_new(lua_State *L, fs_req_kind_t kind)
{
    for (size_t i = 0; i < FS_MAX_REQUESTS; ++i) if (!s_requests[i].used) {
        fs_request_t *r = &s_requests[i]; memset(r, 0, sizeof(*r));
        r->used = true; r->owner = L; r->kind = kind; r->limit = FS_MAX_ENTRIES;
        r->id = s_next_request_id++; if (!r->id) r->id = s_next_request_id++;
        return r;
    }
    return NULL;
}

static int fs_return_request(lua_State *L, fs_request_t *r)
{
    if (!r) return luaL_error(L, "too many filesystem requests");
    r->active = !miniapp_vm_validating(L);
    lua_pushinteger(L, (lua_Integer)r->id); return 1;
}

static int fs_sync_error(lua_State *L, const char *error)
{
    lua_pushboolean(L, false); lua_newtable(L);
    lua_pushstring(L, error); lua_setfield(L, -2, "code");
    lua_pushstring(L, error); lua_setfield(L, -2, "message");
    return 2;
}

static int fs_lua_available(lua_State *L)
{
    lua_pushboolean(L, fs_storage_available()); return 1;
}

static int fs_lua_space(lua_State *L)
{
    return fs_return_request(L, fs_request_new(L, FS_REQ_SPACE));
}

static int fs_lua_list(lua_State *L)
{
    size_t len = 0; const char *name = lua_isnoneornil(L, 1) ? "/" : luaL_checklstring(L, 1, &len);
    if (lua_isnoneornil(L, 1)) len = 1;
    fs_request_t *r = fs_request_new(L, FS_REQ_LIST); if (!r) return luaL_error(L, "too many filesystem requests");
    if (!fs_resolve(L, name, len, true, r->path, sizeof(r->path))) { snprintf(r->error, sizeof(r->error), "invalid_argument"); r->done = true; }
    else if (fs_path_busy(L, r->path, FS_REQ_LIST, r, NULL)) { snprintf(r->error, sizeof(r->error), "busy"); r->done = true; }
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE); lua_getfield(L, 2, "offset");
        if (!lua_isnil(L, -1)) { lua_Integer v = luaL_checkinteger(L, -1); if (v < 0) { lua_pop(L, 1); snprintf(r->error, sizeof(r->error), "invalid_argument"); r->done = true; return fs_return_request(L, r); } r->offset = (size_t)v; } lua_pop(L, 1);
        lua_getfield(L, 2, "limit");
        if (!lua_isnil(L, -1)) { lua_Integer v = luaL_checkinteger(L, -1); if (v <= 0 || v > FS_MAX_ENTRIES) { lua_pop(L, 1); snprintf(r->error, sizeof(r->error), "invalid_argument"); r->done = true; return fs_return_request(L, r); } r->limit = (size_t)v; } lua_pop(L, 1);
    }
    return fs_return_request(L, r);
}

static int fs_lua_stat(lua_State *L)
{
    size_t len = 0; const char *name = luaL_checklstring(L, 1, &len); fs_request_t *r = fs_request_new(L, FS_REQ_STAT);
    if (!r) return luaL_error(L, "too many filesystem requests");
    if (!fs_resolve(L, name, len, true, r->path, sizeof(r->path))) { snprintf(r->error, sizeof(r->error), "invalid_argument"); r->done = true; }
    else if (fs_path_busy(L, r->path, FS_REQ_STAT, r, NULL)) { snprintf(r->error, sizeof(r->error), "busy"); r->done = true; }
    return fs_return_request(L, r);
}

static int fs_lua_path_op(lua_State *L, fs_req_kind_t kind)
{
    size_t len = 0; const char *name = luaL_checklstring(L, 1, &len); fs_request_t *r = fs_request_new(L, kind);
    if (!r) return luaL_error(L, "too many filesystem requests");
    if (!fs_resolve(L, name, len, false, r->path, sizeof(r->path))) { snprintf(r->error, sizeof(r->error), "invalid_argument"); r->done = true; }
    else if (fs_path_busy(L, r->path, kind, r, NULL)) { snprintf(r->error, sizeof(r->error), "busy"); r->done = true; }
    if (kind == FS_REQ_RMDIR && !lua_isnoneornil(L, 2)) { luaL_checktype(L, 2, LUA_TTABLE); lua_getfield(L, 2, "recursive"); r->recursive = lua_toboolean(L, -1); lua_pop(L, 1); }
    return fs_return_request(L, r);
}
static int fs_lua_mkdir(lua_State *L) { return fs_lua_path_op(L, FS_REQ_MKDIR); }
static int fs_lua_remove(lua_State *L) { return fs_lua_path_op(L, FS_REQ_REMOVE); }
static int fs_lua_rmdir(lua_State *L) { return fs_lua_path_op(L, FS_REQ_RMDIR); }

static int fs_lua_write_file(lua_State *L)
{
    size_t path_len = 0, data_len = 0; const char *name = luaL_checklstring(L, 1, &path_len);
    fs_request_t *r = fs_request_new(L, FS_REQ_WRITE_FILE); if (!r) return luaL_error(L, "too many filesystem requests");
    r->overwrite = true;
    if (!fs_resolve(L, name, path_len, false, r->path, sizeof(r->path))) { snprintf(r->error, sizeof(r->error), "invalid_argument"); r->done = true; return fs_return_request(L, r); }
    if (fs_path_busy(L, r->path, FS_REQ_WRITE_FILE, r, NULL)) { snprintf(r->error, sizeof(r->error), "busy"); r->done = true; return fs_return_request(L, r); }
    uint32_t blob_size = 0;
    uint32_t blob_id = lua_isinteger(L, 2) ? (uint32_t)lua_tointeger(L, 2) : 0;
    const char *data = lua_isinteger(L, 2) ? (const char *)miniapp_ai_blob_data(blob_id, &blob_size) : luaL_checklstring(L, 2, &data_len);
    if (lua_isinteger(L, 2)) data_len = blob_size;
    if (!data) { snprintf(r->error, sizeof(r->error), "invalid_handle"); r->done = true; return fs_return_request(L, r); }
    if (blob_id && !miniapp_ai_blob_consumer_acquire(blob_id)) {
        snprintf(r->error, sizeof(r->error), "busy"); r->done = true; return fs_return_request(L, r);
    }
    r->blob_id = blob_id;
    if (!lua_isnoneornil(L, 3)) {
        if (!lua_istable(L, 3)) { if (r->blob_id) miniapp_ai_blob_consumer_release(r->blob_id); r->blob_id = 0; snprintf(r->error, sizeof(r->error), "invalid_argument"); r->done = true; return fs_return_request(L, r); }
        lua_getfield(L, 3, "overwrite");
        if (!lua_isnil(L, -1)) {
            if (!lua_isboolean(L, -1)) { lua_pop(L, 1); if (r->blob_id) miniapp_ai_blob_consumer_release(r->blob_id); r->blob_id = 0; snprintf(r->error, sizeof(r->error), "invalid_argument"); r->done = true; return fs_return_request(L, r); }
            r->overwrite = lua_toboolean(L, -1);
        }
        lua_pop(L, 1);
    }
    if (data_len > FS_MAX_FILE_BYTES) { if (r->blob_id) miniapp_ai_blob_consumer_release(r->blob_id); r->blob_id = 0; snprintf(r->error, sizeof(r->error), "too_large"); r->done = true; return fs_return_request(L, r); }
    r->data = lisa_mem_alloc((uint32_t)(data_len ? data_len : 1));
    if (!r->data) { if (r->blob_id) miniapp_ai_blob_consumer_release(r->blob_id); r->blob_id = 0; snprintf(r->error, sizeof(r->error), "no_memory"); r->done = true; return fs_return_request(L, r); }
    if (data_len) memcpy(r->data, data, data_len); r->data_len = data_len;
    return fs_return_request(L, r);
}

static fs_handle_t *fs_handle_find(lua_State *L, uint32_t id)
{
    for (size_t i = 0; i < FS_MAX_HANDLES; ++i) if (s_handles[i].used && s_handles[i].owner == L && s_handles[i].id == id) return &s_handles[i];
    return NULL;
}

static int fs_lua_open(lua_State *L)
{
    size_t len = 0; const char *name = luaL_checklstring(L, 1, &len);
    lua_getglobal(L, "on_file_event");
    bool have_event = lua_isfunction(L, -1); lua_pop(L, 1);
    for (size_t i = 0; i < FS_MAX_HANDLES; ++i) if (!s_handles[i].used) {
        fs_handle_t *h = &s_handles[i]; memset(h, 0, sizeof(*h)); h->used = true; h->owner = L; h->active = !miniapp_vm_validating(L); h->state = FS_FILE_OPENING;
        h->id = s_next_file_id++; if (!h->id) h->id = s_next_file_id++;
        h->overwrite = true;
        if (!have_event) {
            h->failed = true;
            snprintf(h->error, sizeof(h->error), "invalid_argument");
        }
        if (!lua_isnoneornil(L, 2)) {
            if (!lua_istable(L, 2)) { memset(h, 0, sizeof(*h)); return fs_sync_error(L, "invalid_argument"); }
            lua_getfield(L, 2, "overwrite");
            if (!lua_isnil(L, -1)) {
                if (!lua_isboolean(L, -1)) { lua_pop(L, 1); memset(h, 0, sizeof(*h)); return fs_sync_error(L, "invalid_argument"); }
                h->overwrite = lua_toboolean(L, -1);
            }
            lua_pop(L, 1);
        }
        if (!fs_resolve(L, name, len, false, h->path, sizeof(h->path))) {
            h->failed = true;
            snprintf(h->error, sizeof(h->error), "invalid_argument");
        } else if (!h->failed && fs_path_busy(L, h->path, FS_REQ_WRITE_FILE, NULL, h)) {
            h->failed = true;
            snprintf(h->error, sizeof(h->error), "busy");
        }
        h->event_pending = true; lua_pushinteger(L, (lua_Integer)h->id); return 1;
    }
    return luaL_error(L, "too many open files");
}

static int fs_lua_write(lua_State *L)
{
    fs_handle_t *h = fs_handle_find(L, (uint32_t)luaL_checkinteger(L, 1)); size_t len = 0; const char *data = luaL_checklstring(L, 2, &len);
    if (!h) return fs_sync_error(L, "invalid_handle");
    if (!fs_storage_available()) {
        return fs_sync_error(L, "storage_unavailable");
    }
    if (h->state == FS_FILE_OPENING) return fs_sync_error(L, "not_ready");
    if (h->state != FS_FILE_READY) return fs_sync_error(L, "invalid_state");
    if (!len) return fs_sync_error(L, "invalid_argument");
    if (len > FS_MAX_CHUNK_BYTES || h->position + len > FS_MAX_FILE_BYTES) return fs_sync_error(L, "too_large");
    ssize_t written = lsfs_write(&h->file, data, len);
    if (written != (ssize_t)len) {
        if (!fs_storage_available()) {
            return fs_sync_error(L, "storage_unavailable");
        }
        return fs_sync_error(L, "io_error");
    }
    h->position += len;
    if (h->position > h->bytes_written) h->bytes_written = h->position;
    h->last_progress = xTaskGetTickCount();
    lua_pushboolean(L, true); return 1;
}

static int fs_lua_seek(lua_State *L)
{
    fs_handle_t *h = fs_handle_find(L, (uint32_t)luaL_checkinteger(L, 1));
    lua_Integer offset = luaL_checkinteger(L, 2);
    if (!h) return fs_sync_error(L, "invalid_handle");
    if (!fs_storage_available()) {
        return fs_sync_error(L, "storage_unavailable");
    }
    if (h->state == FS_FILE_OPENING) return fs_sync_error(L, "not_ready");
    if (h->state != FS_FILE_READY || offset < 0 || (uint64_t)offset > h->bytes_written) {
        return fs_sync_error(L, "invalid_argument");
    }
    int rc = lsfs_seek(&h->file, (off_t)offset, LSFS_SEEK_SET);
    if (rc) {
        if (!fs_storage_available()) {
            return fs_sync_error(L, "storage_unavailable");
        }
        return fs_sync_error(L, "io_error");
    }
    h->position = (size_t)offset;
    lua_pushboolean(L, true);
    return 1;
}

static int fs_lua_close(lua_State *L)
{
    fs_handle_t *h = fs_handle_find(L, (uint32_t)luaL_checkinteger(L, 1));
    if (!h) { lua_pushboolean(L, false); return 1; }
    if (h->state == FS_FILE_OPENING) return fs_sync_error(L, "not_ready");
    if (h->state == FS_FILE_DRAINING) { lua_pushboolean(L, true); return 1; }
    h->state = FS_FILE_DRAINING; h->event_pending = true; lua_pushboolean(L, true); return 1;
}

static int fs_lua_abort(lua_State *L)
{
    fs_handle_t *h = fs_handle_find(L, (uint32_t)luaL_checkinteger(L, 1));
    if (!h) { lua_pushboolean(L, false); return 1; }
    if (h->state != FS_FILE_OPENING) (void)lsfs_close(&h->file); memset(h, 0, sizeof(*h)); lua_pushboolean(L, true); return 1;
}

static int fs_name_cmp(const void *a, const void *b) { return strcmp(((const struct lsfs_dirent *)a)->name, ((const struct lsfs_dirent *)b)->name); }

static int fs_remove_recursive(const char *path, unsigned depth)
{
    if (depth > 8) return -ELOOP;
    struct lsfs_dirent st; int rc = lsfs_stat(path, &st); if (rc) return rc;
    if (st.type != LSFS_DIR_ENTRY_DIR) return -ENOTDIR;
    struct lsfs_dir_t dir; lsfs_dir_t_init(&dir); rc = lsfs_opendir(&dir, path); if (rc) return rc;
    struct lsfs_dirent e; char child[FS_MAX_PATH];
    while ((rc = lsfs_readdir(&dir, &e)) == 0 && e.name[0]) {
        if (snprintf(child, sizeof(child), "%s/%s", path, e.name) >= (int)sizeof(child)) { rc = -ENAMETOOLONG; break; }
        rc = e.type == LSFS_DIR_ENTRY_DIR ? fs_remove_recursive(child, depth + 1) : lsfs_unlink(child); if (rc) break;
    }
    lsfs_closedir(&dir); if (rc && rc != -ENOENT) return rc; return lsfs_unlink(path);
}

static void fs_execute(fs_request_t *r)
{
    if (r->error[0]) { r->done = true; return; }
    if (!fs_storage_available()) {
        snprintf(r->error, sizeof(r->error), "storage_unavailable");
        r->done = true;
        return;
    }
    int rc = 0;
    if (r->kind != FS_REQ_SPACE) {
        char root[FS_MAX_PATH];
        rc = fs_root(r->owner, root, sizeof(root));
        if (rc) { snprintf(r->error, sizeof(r->error), "%s", fs_error_from_rc(rc)); r->done = true; return; }
    }
    switch (r->kind) {
    case FS_REQ_SPACE: rc = lsfs_statvfs("/SD:", &r->space); break;
    case FS_REQ_LIST: {
        r->entries = lisa_mem_calloc(FS_MAX_ENTRIES, sizeof(r->entries[0]));
        if (!r->entries) { snprintf(r->error, sizeof(r->error), "no_memory"); r->done = true; return; }
        struct lsfs_dir_t dir; lsfs_dir_t_init(&dir); rc = lsfs_opendir(&dir, r->path);
        if (!rc) { size_t count = 0; struct lsfs_dirent e; while (count < FS_MAX_ENTRIES && lsfs_readdir(&dir, &e) == 0 && e.name[0]) r->entries[count++] = e; lsfs_closedir(&dir); qsort(r->entries, count, sizeof(r->entries[0]), fs_name_cmp); size_t start = r->offset < count ? r->offset : count; r->entry_count = 0; for (size_t i = start; i < count && r->entry_count < r->limit; ++i) r->entries[r->entry_count++] = r->entries[i]; r->has_next = start + r->entry_count < count; r->next_offset = start + r->entry_count; }
        break;
    }
    case FS_REQ_STAT: rc = lsfs_stat(r->path, &r->stat); if (rc == -ENOENT) { r->stat.type = (enum lsfs_dir_entry_type)-1; rc = 0; } break;
    case FS_REQ_MKDIR: rc = lsfs_mkdir(r->path); if (rc == -EEXIST) { struct lsfs_dirent st; rc = lsfs_stat(r->path, &st); if (!rc && st.type != LSFS_DIR_ENTRY_DIR) rc = -EEXIST; else if (!rc) rc = 0; } break;
    case FS_REQ_REMOVE: { struct lsfs_dirent st; rc = lsfs_stat(r->path, &st); if (!rc && st.type != LSFS_DIR_ENTRY_FILE) rc = -EISDIR; else if (!rc) rc = lsfs_unlink(r->path); break; }
    case FS_REQ_RMDIR: { struct lsfs_dirent st; rc = lsfs_stat(r->path, &st); if (!rc && st.type != LSFS_DIR_ENTRY_DIR) rc = -ENOTDIR; else if (!rc) rc = r->recursive ? fs_remove_recursive(r->path, 0) : lsfs_unlink(r->path); break; }
    case FS_REQ_WRITE_FILE: {
        struct lsfs_dirent existing;
        int stat_rc = lsfs_stat(r->path, &existing);
        if (!r->overwrite && stat_rc == 0) rc = -EEXIST;
        else if (stat_rc != 0 && stat_rc != -ENOENT) rc = stat_rc;
        else if (stat_rc == 0 && existing.type != LSFS_DIR_ENTRY_FILE) rc = -EISDIR;
        if (!rc) {
            struct lsfs_file_t f; lsfs_file_t_init(&f);
            lsfs_mode_t flags = LSFS_O_WRITE | LSFS_O_CREATE | (r->overwrite ? LSFS_O_TRUNC : 0);
            rc = lsfs_open(&f, r->path, flags);
            if (!rc) {
                ssize_t n = lsfs_write(&f, r->data, r->data_len);
                if (n != (ssize_t)r->data_len) rc = -ENOSPC; else r->bytes_written = r->data_len;
                int close_rc = lsfs_close(&f); if (!rc) rc = close_rc;
            }
        }
        break;
    }
    }
    if (rc) {
        snprintf(r->error, sizeof(r->error), "%s", fs_error_from_rc(rc));
    }
    r->done = true;
}

static void fs_push_result(lua_State *L, fs_request_t *r)
{
    const char *op = r->kind == FS_REQ_SPACE ? "space" : r->kind == FS_REQ_LIST ? "list" : r->kind == FS_REQ_STAT ? "stat" : r->kind == FS_REQ_MKDIR ? "mkdir" : r->kind == FS_REQ_REMOVE ? "remove" : r->kind == FS_REQ_RMDIR ? "rmdir" : "write_file";
    lua_pushinteger(L, (lua_Integer)r->id); lua_newtable(L); lua_pushstring(L, op); lua_setfield(L, -2, "op");
    if (r->error[0]) { lua_newtable(L); lua_pushstring(L, r->error); lua_setfield(L, -2, "code"); lua_pushstring(L, r->error); lua_setfield(L, -2, "message"); lua_setfield(L, -2, "error"); return; }
    if (r->kind == FS_REQ_SPACE) { unsigned long b = r->space.f_frsize ? r->space.f_frsize : r->space.f_bsize; lua_pushinteger(L, (lua_Integer)((uint64_t)r->space.f_blocks * b)); lua_setfield(L, -2, "total_bytes"); lua_pushinteger(L, (lua_Integer)((uint64_t)r->space.f_bfree * b)); lua_setfield(L, -2, "free_bytes"); }
    else if (r->kind == FS_REQ_LIST) { lua_newtable(L); for (size_t i = 0; i < r->entry_count; ++i) { lua_newtable(L); lua_pushstring(L, r->entries[i].name); lua_setfield(L, -2, "name"); lua_pushstring(L, r->entries[i].type == LSFS_DIR_ENTRY_DIR ? "directory" : "file"); lua_setfield(L, -2, "kind"); if (r->entries[i].type != LSFS_DIR_ENTRY_DIR) { lua_pushinteger(L, (lua_Integer)r->entries[i].size); lua_setfield(L, -2, "size"); } lua_rawseti(L, -2, (lua_Integer)i + 1); } lua_setfield(L, -2, "entries"); if (r->has_next) { lua_pushinteger(L, (lua_Integer)r->next_offset); lua_setfield(L, -2, "next_offset"); } }
    else if (r->kind == FS_REQ_STAT) { bool exists = r->stat.type == LSFS_DIR_ENTRY_DIR || r->stat.type == LSFS_DIR_ENTRY_FILE; lua_pushboolean(L, exists); lua_setfield(L, -2, "exists"); if (exists) { lua_pushstring(L, r->stat.type == LSFS_DIR_ENTRY_DIR ? "directory" : "file"); lua_setfield(L, -2, "kind"); if (r->stat.type != LSFS_DIR_ENTRY_DIR) { lua_pushinteger(L, (lua_Integer)r->stat.size); lua_setfield(L, -2, "size"); } } }
    else if (r->kind == FS_REQ_WRITE_FILE) { lua_pushboolean(L, true); lua_setfield(L, -2, "ok"); lua_pushinteger(L, (lua_Integer)r->bytes_written); lua_setfield(L, -2, "bytes_written"); }
    else { lua_pushboolean(L, true); lua_setfield(L, -2, "ok"); }
}

static int fs_deliver(lua_State *L, fs_request_t *r)
{
    lua_getglobal(L, "on_fs_result"); if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return 0; }
    fs_push_result(L, r); int rc = lua_pcall(L, 2, 0, 0); if (rc != LUA_OK) lua_pop(L, 1); return rc == LUA_OK ? 0 : -1;
}
static int fs_deliver_file(lua_State *L, fs_handle_t *h)
{
    lua_getglobal(L, "on_file_event"); if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return 0; }
    lua_pushinteger(L, (lua_Integer)h->id); lua_newtable(L);
    if (h->failed) { lua_pushliteral(L, "failed"); lua_setfield(L, -2, "state"); lua_newtable(L); lua_pushstring(L, h->error); lua_setfield(L, -2, "code"); lua_pushstring(L, h->error); lua_setfield(L, -2, "message"); lua_setfield(L, -2, "error"); }
    else if (h->state == FS_FILE_READY) { lua_pushliteral(L, "ready"); lua_setfield(L, -2, "state"); }
    else { lua_pushliteral(L, "completed"); lua_setfield(L, -2, "state"); lua_pushinteger(L, (lua_Integer)h->bytes_written); lua_setfield(L, -2, "bytes_written"); }
    int rc = lua_pcall(L, 2, 0, 0);
    if (rc != LUA_OK) lua_pop(L, 1);
    return rc == LUA_OK ? 0 : -1;
}

void miniapp_fs_poll(lua_State *L, bool frozen)
{
    if (frozen) return;
    for (size_t i = 0; i < FS_MAX_REQUESTS; ++i) if (s_requests[i].used && s_requests[i].owner == L && s_requests[i].active) { fs_request_t *r = &s_requests[i]; if (!r->done) fs_execute(r); if (r->done) { int rc = fs_deliver(L, r); if (r->data) lisa_mem_free(r->data); if (r->entries) lisa_mem_free(r->entries); if (r->blob_id) miniapp_ai_blob_consumer_release(r->blob_id); memset(r, 0, sizeof(*r)); if (rc) return; } }
    for (size_t i = 0; i < FS_MAX_HANDLES; ++i) if (s_handles[i].used && s_handles[i].owner == L && s_handles[i].active) {
        fs_handle_t *h = &s_handles[i];
        if (!h->event_pending && h->state == FS_FILE_READY && h->last_progress &&
            (uint32_t)((xTaskGetTickCount() - h->last_progress) * portTICK_PERIOD_MS) >= FS_IDLE_TIMEOUT_MS) {
            h->failed = true;
            snprintf(h->error, sizeof(h->error), "timeout");
            (void)lsfs_close(&h->file);
            h->event_pending = true;
        }
        if (!h->event_pending) continue;
        h->event_pending = false;
        if (h->state == FS_FILE_OPENING && !h->failed) {
            char root[FS_MAX_PATH];
            int rc = fs_root(L, root, sizeof(root));
            struct lsfs_dirent existing;
            int stat_rc = !rc ? lsfs_stat(h->path, &existing) : rc;
            if (!rc && !h->overwrite && stat_rc == 0) rc = -EEXIST;
            else if (!rc && stat_rc != 0 && stat_rc != -ENOENT) rc = stat_rc;
            else if (!rc && stat_rc == 0 && existing.type != LSFS_DIR_ENTRY_FILE) rc = -EISDIR;
            if (!rc) rc = lsfs_open(&h->file, h->path, LSFS_O_WRITE | LSFS_O_CREATE | (h->overwrite ? LSFS_O_TRUNC : 0));
            if (rc) {
                h->failed = true;
                snprintf(h->error, sizeof(h->error), "%s", fs_error_from_rc(rc));
            }
            else { h->state = FS_FILE_READY; h->last_progress = xTaskGetTickCount(); }
        }
        if (h->state == FS_FILE_DRAINING && !h->failed) {
            int rc = lsfs_close(&h->file);
            if (rc) {
                h->failed = true;
                snprintf(h->error, sizeof(h->error), "%s", fs_error_from_rc(rc));
            }
        }
        /* Keep a handle after ready: its callback may call close(), which
         * schedules the completed event for the next poll. */
        bool terminal = h->failed || h->state == FS_FILE_DRAINING;
        int rc = fs_deliver_file(L, h);
        if (rc) {
            /* A Lua callback failure must not strand a live handle. If the
             * callback changed READY to DRAINING before throwing, the close
             * has not run yet because this poll is still in the callback. */
            if (!terminal && !h->failed && h->state != FS_FILE_OPENING)
                (void)lsfs_close(&h->file);
            memset(h, 0, sizeof(*h));
            return;
        }
        if (h->failed || (terminal && h->state == FS_FILE_DRAINING)) memset(h, 0, sizeof(*h));
    }
}

void miniapp_fs_activate(lua_State *L) { for (size_t i = 0; i < FS_MAX_REQUESTS; ++i) if (s_requests[i].used && s_requests[i].owner == L) s_requests[i].active = true; for (size_t i = 0; i < FS_MAX_HANDLES; ++i) if (s_handles[i].used && s_handles[i].owner == L) s_handles[i].active = true; }
void miniapp_fs_cancel_all(lua_State *owner) { for (size_t i = 0; i < FS_MAX_REQUESTS; ++i) if (s_requests[i].used && (!owner || s_requests[i].owner == owner)) { if (s_requests[i].data) lisa_mem_free(s_requests[i].data); if (s_requests[i].entries) lisa_mem_free(s_requests[i].entries); if (s_requests[i].blob_id) miniapp_ai_blob_consumer_release(s_requests[i].blob_id); memset(&s_requests[i], 0, sizeof(s_requests[i])); } for (size_t i = 0; i < FS_MAX_HANDLES; ++i) if (s_handles[i].used && (!owner || s_handles[i].owner == owner)) { if (s_handles[i].state != FS_FILE_OPENING) (void)lsfs_close(&s_handles[i].file); memset(&s_handles[i], 0, sizeof(s_handles[i])); } }

void miniapp_fs_register(lua_State *L)
{
    lua_newtable(L); lua_setglobal(L, "fs");
    miniapp_register_function(L, "fs", "available", fs_lua_available); miniapp_register_function(L, "fs", "space", fs_lua_space); miniapp_register_function(L, "fs", "list", fs_lua_list); miniapp_register_function(L, "fs", "stat", fs_lua_stat); miniapp_register_function(L, "fs", "mkdir", fs_lua_mkdir); miniapp_register_function(L, "fs", "remove", fs_lua_remove); miniapp_register_function(L, "fs", "rmdir", fs_lua_rmdir); miniapp_register_function(L, "fs", "write_file", fs_lua_write_file); miniapp_register_function(L, "fs", "open", fs_lua_open); miniapp_register_function(L, "fs", "write", fs_lua_write); miniapp_register_function(L, "fs", "seek", fs_lua_seek); miniapp_register_function(L, "fs", "close", fs_lua_close); miniapp_register_function(L, "fs", "abort", fs_lua_abort);
}
