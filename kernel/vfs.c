/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * kernel/vfs.c — VFS + HorizonRAMFS + HorizonFS (сохранение на диск ATA LBA28)
 */

#include "vfs.h"
#include "kheap.h"
#include "string.h"
#include "serial.h"
#include "ata.h"

#define HRFS_MAGIC      0x30305346u /* "FS00" */
#define HRFS_START_LBA  2048u       /* 1 МБ смещение на виртуальном диске */
#define HRFS_MAX_FILES  64u

typedef struct {
    uint32_t magic;
    uint32_t entry_count;
} __attribute__((packed)) hrfs_super_t;

typedef struct {
    char     path[128];
    uint8_t  type;
    uint8_t  reserved[3];
    uint32_t size;
    uint32_t start_sector;
} __attribute__((packed)) hrfs_disk_entry_t;

static vfs_node_t *vfs_root = NULL;
static bool        disk_backed = false;

static vfs_node_t *vfs_alloc_node(const char *name, vfs_node_type_t type,
                                  uint32_t perms, vfs_node_t *parent)
{
    vfs_node_t *node = (vfs_node_t *)kcalloc(1u, sizeof(vfs_node_t));
    if (node == NULL) return NULL;

    strncpy(node->name, name, VFS_NAME_MAX - 1u);
    node->name[VFS_NAME_MAX - 1u] = '\0';
    node->type        = type;
    node->permissions = perms;
    node->parent      = parent;
    rtc_read(&node->created);

    if (parent != NULL) {
        if (parent->children == NULL) {
            parent->children = node;
        } else {
            vfs_node_t *cur = parent->children;
            while (cur->next_sibling != NULL) {
                cur = cur->next_sibling;
            }
            cur->next_sibling = node;
        }
    }
    return node;
}

static vfs_node_t *vfs_find_child(vfs_node_t *dir, const char *name)
{
    vfs_node_t *cur;
    if (dir == NULL || dir->type != VFS_DIR || name == NULL) return NULL;
    cur = dir->children;
    while (cur != NULL) {
        if (strcmp(cur->name, name) == 0) return cur;
        cur = cur->next_sibling;
    }
    return NULL;
}

static bool vfs_split_parent_and_name(const char *path, char *out_parent,
                                      size_t parent_sz, char *out_name, size_t name_sz)
{
    char norm[VFS_PATH_MAX];
    char *slash;
    if (!vfs_resolve_path("/", path, norm, sizeof(norm))) return false;
    if (strcmp(norm, "/") == 0) return false;
    slash = strrchr(norm, '/');
    if (slash == NULL) return false;
    if (slash == norm) {
        strncpy(out_parent, "/", parent_sz - 1u);
        out_parent[parent_sz - 1u] = '\0';
    } else {
        size_t plen = (size_t)(slash - norm);
        if (plen >= parent_sz) plen = parent_sz - 1u;
        memcpy(out_parent, norm, plen);
        out_parent[plen] = '\0';
    }
    strncpy(out_name, slash + 1, name_sz - 1u);
    out_name[name_sz - 1u] = '\0';
    return (out_name[0] != '\0');
}

bool vfs_resolve_path(const char *cwd, const char *input, char *out, size_t out_size)
{
    char combined[VFS_PATH_MAX * 2];
    char *parts[32];
    int depth = 0;
    char *p;
    int i;

    if (input == NULL || out == NULL || out_size < 2u) return false;

    if (input[0] == '/') {
        strncpy(combined, input, sizeof(combined) - 1u);
        combined[sizeof(combined) - 1u] = '\0';
    } else {
        const char *base = (cwd != NULL && cwd[0] == '/') ? cwd : "/";
        ksnprintf(combined, sizeof(combined), "%s/%s", base, input);
    }

    p = combined;
    while (*p != '\0') {
        while (*p == '/') *p++ = '\0';
        if (*p == '\0') break;
        {
            char *tok = p;
            while (*p != '\0' && *p != '/') p++;
            if (*p == '/') *p++ = '\0';
            if (strcmp(tok, ".") == 0 || tok[0] == '\0') {
                continue;
            } else if (strcmp(tok, "..") == 0) {
                if (depth > 0) depth--;
            } else if (depth < 32) {
                parts[depth++] = tok;
            }
        }
    }

    if (depth == 0) {
        strcpy(out, "/");
        return true;
    }

    out[0] = '\0';
    for (i = 0; i < depth; i++) {
        strlcat(out, "/", out_size);
        strlcat(out, parts[i], out_size);
    }
    return true;
}

vfs_node_t *vfs_get_root(void) { return vfs_root; }

vfs_node_t *vfs_find(const char *path)
{
    char norm[VFS_PATH_MAX];
    vfs_node_t *cur = vfs_root;
    char *p;

    if (vfs_root == NULL || path == NULL) return NULL;
    if (!vfs_resolve_path("/", path, norm, sizeof(norm))) return NULL;
    if (strcmp(norm, "/") == 0) return vfs_root;

    p = norm + 1;
    while (*p != '\0' && cur != NULL) {
        char *slash = strchr(p, '/');
        if (slash != NULL) *slash = '\0';
        cur = vfs_find_child(cur, p);
        if (slash == NULL) break;
        p = slash + 1;
    }
    return cur;
}

vfs_node_t *vfs_mkdir(const char *path)
{
    char ppath[VFS_PATH_MAX], name[VFS_NAME_MAX];
    vfs_node_t *parent, *existing;
    if (!vfs_split_parent_and_name(path, ppath, sizeof(ppath), name, sizeof(name))) return NULL;
    parent = vfs_find(ppath);
    if (parent == NULL || parent->type != VFS_DIR) return NULL;
    existing = vfs_find_child(parent, name);
    if (existing != NULL) return (existing->type == VFS_DIR) ? existing : NULL;
    return vfs_alloc_node(name, VFS_DIR, 0755u, parent);
}

vfs_node_t *vfs_create(const char *path)
{
    char ppath[VFS_PATH_MAX], name[VFS_NAME_MAX];
    vfs_node_t *parent, *existing;
    if (!vfs_split_parent_and_name(path, ppath, sizeof(ppath), name, sizeof(name))) return NULL;
    parent = vfs_find(ppath);
    if (parent == NULL || parent->type != VFS_DIR) return NULL;
    existing = vfs_find_child(parent, name);
    if (existing != NULL) return (existing->type == VFS_FILE) ? existing : NULL;
    return vfs_alloc_node(name, VFS_FILE, 0644u, parent);
}

static void vfs_free_recursive(vfs_node_t *node)
{
    vfs_node_t *c;
    if (node == NULL) return;
    c = node->children;
    while (c != NULL) {
        vfs_node_t *nxt = c->next_sibling;
        vfs_free_recursive(c);
        c = nxt;
    }
    if (node->data != NULL) kfree(node->data);
    kfree(node);
}

bool vfs_delete(const char *path)
{
    vfs_node_t *node = vfs_find(path);
    vfs_node_t *parent;
    vfs_node_t *prev = NULL, *cur;

    if (node == NULL || node == vfs_root) return false;
    if (node->type == VFS_DIR && node->children != NULL) return false;

    parent = node->parent;
    if (parent == NULL) return false;

    cur = parent->children;
    while (cur != NULL) {
        if (cur == node) {
            if (prev == NULL) parent->children = cur->next_sibling;
            else prev->next_sibling = cur->next_sibling;
            break;
        }
        prev = cur;
        cur = cur->next_sibling;
    }
    if (node->data != NULL) kfree(node->data);
    kfree(node);
    return true;
}

bool vfs_rename(const char *old_path, const char *new_path)
{
    vfs_node_t *node = vfs_find(old_path);
    char dst_parent_path[VFS_PATH_MAX], dst_name[VFS_NAME_MAX];
    vfs_node_t *dst_parent;

    if (node == NULL || node == vfs_root) return false;
    if (!vfs_split_parent_and_name(new_path, dst_parent_path, sizeof(dst_parent_path),
                                   dst_name, sizeof(dst_name))) {
        return false;
    }
    dst_parent = vfs_find(dst_parent_path);
    if (dst_parent == NULL || dst_parent->type != VFS_DIR) return false;
    if (vfs_find_child(dst_parent, dst_name) != NULL) return false;

    if (dst_parent != node->parent) {
        vfs_node_t *prev = NULL, *cur = node->parent->children;
        while (cur != NULL) {
            if (cur == node) {
                if (prev == NULL) node->parent->children = cur->next_sibling;
                else prev->next_sibling = cur->next_sibling;
                break;
            }
            prev = cur;
            cur = cur->next_sibling;
        }
        node->parent = dst_parent;
        node->next_sibling = dst_parent->children;
        dst_parent->children = node;
    }

    strncpy(node->name, dst_name, VFS_NAME_MAX - 1u);
    node->name[VFS_NAME_MAX - 1u] = '\0';
    return true;
}

bool vfs_copy(const char *src_path, const char *dst_path)
{
    vfs_node_t *src = vfs_find(src_path);
    if (src == NULL || src->type != VFS_FILE) return false;
    return vfs_write_binary_file(dst_path, src->data, src->size);
}

vfs_node_t *vfs_readdir(vfs_node_t *dir, uint32_t index)
{
    vfs_node_t *cur;
    uint32_t i = 0u;
    if (dir == NULL || dir->type != VFS_DIR) return NULL;
    cur = dir->children;
    while (cur != NULL) {
        if (i == index) return cur;
        i++;
        cur = cur->next_sibling;
    }
    return NULL;
}

vfs_file_t *vfs_open(const char *path, uint32_t flags)
{
    vfs_node_t *node = vfs_find(path);
    vfs_file_t *f;

    if (node == NULL && (flags & VFS_O_CREATE) != 0u) {
        node = vfs_create(path);
    }
    if (node == NULL || node->type != VFS_FILE) return NULL;

    if ((flags & VFS_O_TRUNC) != 0u) node->size = 0u;

    f = (vfs_file_t *)kcalloc(1u, sizeof(vfs_file_t));
    if (f == NULL) return NULL;
    f->node   = node;
    f->flags  = flags;
    f->offset = ((flags & VFS_O_APPEND) != 0u) ? node->size : 0u;
    return f;
}

void vfs_close(vfs_file_t *file)
{
    if (file != NULL) kfree(file);
}

ssize_t vfs_read(vfs_file_t *file, uint32_t offset, uint32_t size, void *buf)
{
    uint32_t avail;
    if (file == NULL || file->node == NULL || buf == NULL) return -1;
    if (offset >= file->node->size || size == 0u) return 0;
    avail = file->node->size - offset;
    if (size > avail) size = avail;
    memcpy(buf, file->node->data + offset, size);
    return (ssize_t)size;
}

ssize_t vfs_write(vfs_file_t *file, uint32_t offset, uint32_t size, const void *buf)
{
    vfs_node_t *node;
    uint32_t needed;
    if (file == NULL || file->node == NULL || buf == NULL) return -1;
    if ((file->flags & VFS_O_WRITE) == 0u) return -1;
    if (size == 0u) return 0;

    node = file->node;
    needed = offset + size;
    if (needed > node->capacity) {
        uint32_t new_cap = (node->capacity == 0u) ? 512u : node->capacity;
        uint8_t *new_buf;
        while (new_cap < needed) new_cap *= 2u;
        new_buf = (uint8_t *)krealloc(node->data, new_cap);
        if (new_buf == NULL) return -1;
        if (new_cap > node->size) {
            memset(new_buf + node->size, 0, new_cap - node->size);
        }
        node->data     = new_buf;
        node->capacity = new_cap;
    }

    memcpy(node->data + offset, buf, size);
    if (needed > node->size) node->size = needed;
    return (ssize_t)size;
}

bool vfs_write_binary_file(const char *path, const void *data, uint32_t size)
{
    vfs_file_t *f = vfs_open(path, VFS_O_WRITE | VFS_O_CREATE | VFS_O_TRUNC);
    ssize_t w = 0;
    if (f == NULL) return false;
    if (size > 0u && data != NULL) {
        w = vfs_write(f, 0u, size, data);
    }
    vfs_close(f);
    return (w >= 0);
}

bool vfs_write_text_file(const char *path, const char *text)
{
    if (text == NULL) return false;
    return vfs_write_binary_file(path, text, (uint32_t)strlen(text));
}

/* ---------------- HorizonFS (ATA LBA28 Persistence) ---------------- */

typedef struct {
    hrfs_disk_entry_t *entries;
    uint32_t           count;
    uint32_t           next_sector;
} hrfs_pack_ctx_t;

static void hrfs_collect_node(vfs_node_t *node, const char *path, hrfs_pack_ctx_t *ctx)
{
    vfs_node_t *c;
    if (node == NULL || ctx->count >= HRFS_MAX_FILES) return;

    if (node != vfs_root) {
        hrfs_disk_entry_t *ent = &ctx->entries[ctx->count++];
        memset(ent, 0, sizeof(*ent));
        strncpy(ent->path, path, sizeof(ent->path) - 1u);
        ent->type = (uint8_t)node->type;
        ent->size = node->size;
        ent->start_sector = ctx->next_sector;

        if (node->type == VFS_FILE && node->size > 0u && node->data != NULL) {
            uint32_t sectors = (node->size + ATA_SECTOR_SIZE - 1u) / ATA_SECTOR_SIZE;
            uint32_t i;
            for (i = 0u; i < sectors; i++) {
                uint8_t sec_buf[ATA_SECTOR_SIZE];
                uint32_t off = i * ATA_SECTOR_SIZE;
                uint32_t chunk = node->size - off;
                if (chunk > ATA_SECTOR_SIZE) chunk = ATA_SECTOR_SIZE;
                memset(sec_buf, 0, sizeof(sec_buf));
                memcpy(sec_buf, node->data + off, chunk);
                ata_write_sectors(ctx->next_sector + i, 1u, sec_buf);
            }
            ctx->next_sector += sectors;
        }
    }

    c = node->children;
    while (c != NULL) {
        char child_path[VFS_PATH_MAX];
        if (strcmp(path, "/") == 0) ksnprintf(child_path, sizeof(child_path), "/%s", c->name);
        else ksnprintf(child_path, sizeof(child_path), "%s/%s", path, c->name);
        hrfs_collect_node(c, child_path, ctx);
        c = c->next_sibling;
    }
}

bool vfs_sync_to_disk(void)
{
    const ata_drive_info_t *ata = ata_get_info();
    hrfs_disk_entry_t *table;
    hrfs_pack_ctx_t ctx;
    uint8_t hdr_sec[ATA_SECTOR_SIZE];
    hrfs_super_t *sup = (hrfs_super_t *)hdr_sec;
    uint32_t table_sectors = (sizeof(hrfs_disk_entry_t) * HRFS_MAX_FILES + ATA_SECTOR_SIZE - 1u) / ATA_SECTOR_SIZE;
    uint32_t i;

    if (!ata->present || ata->total_sectors < HRFS_START_LBA + 128u) {
        return false;
    }

    table = (hrfs_disk_entry_t *)kcalloc(HRFS_MAX_FILES, sizeof(hrfs_disk_entry_t));
    if (table == NULL) return false;

    ctx.entries     = table;
    ctx.count       = 0u;
    ctx.next_sector = HRFS_START_LBA + 1u + table_sectors;

    hrfs_collect_node(vfs_root, "/", &ctx);

    for (i = 0u; i < table_sectors; i++) {
        ata_write_sectors(HRFS_START_LBA + 1u + i, 1u,
                          ((const uint8_t *)table) + i * ATA_SECTOR_SIZE);
    }

    memset(hdr_sec, 0, sizeof(hdr_sec));
    sup->magic       = HRFS_MAGIC;
    sup->entry_count = ctx.count;
    ata_write_sectors(HRFS_START_LBA, 1u, hdr_sec);

    kfree(table);
    disk_backed = true;
    klog("[VFS] Synced %u HorizonFS entries to ATA LBA %u\n", ctx.count, HRFS_START_LBA);
    return true;
}

bool vfs_load_from_disk(void)
{
    const ata_drive_info_t *ata = ata_get_info();
    uint8_t hdr_sec[ATA_SECTOR_SIZE];
    hrfs_super_t *sup = (hrfs_super_t *)hdr_sec;
    hrfs_disk_entry_t *table;
    uint32_t table_sectors = (sizeof(hrfs_disk_entry_t) * HRFS_MAX_FILES + ATA_SECTOR_SIZE - 1u) / ATA_SECTOR_SIZE;
    uint32_t i;

    if (!ata->present || ata->total_sectors < HRFS_START_LBA + 128u) {
        return false;
    }
    if (!ata_read_sectors(HRFS_START_LBA, 1u, hdr_sec)) return false;
    if (sup->magic != HRFS_MAGIC || sup->entry_count == 0u || sup->entry_count > HRFS_MAX_FILES) {
        return false;
    }

    table = (hrfs_disk_entry_t *)kcalloc(HRFS_MAX_FILES, sizeof(hrfs_disk_entry_t));
    if (table == NULL) return false;

    for (i = 0u; i < table_sectors; i++) {
        ata_read_sectors(HRFS_START_LBA + 1u + i, 1u,
                         ((uint8_t *)table) + i * ATA_SECTOR_SIZE);
    }

    for (i = 0u; i < sup->entry_count; i++) {
        if (table[i].type == VFS_DIR) {
            vfs_mkdir(table[i].path);
        } else if (table[i].type == VFS_FILE) {
            if (table[i].size == 0u) {
                vfs_create(table[i].path);
            } else if (table[i].size < 256u * 1024u) {
                uint32_t sectors = (table[i].size + ATA_SECTOR_SIZE - 1u) / ATA_SECTOR_SIZE;
                uint8_t *buf = (uint8_t *)kmalloc(sectors * ATA_SECTOR_SIZE);
                if (buf != NULL) {
                    uint32_t s;
                    for (s = 0u; s < sectors; s++) {
                        ata_read_sectors(table[i].start_sector + s, 1u,
                                         buf + s * ATA_SECTOR_SIZE);
                    }
                    vfs_write_binary_file(table[i].path, buf, table[i].size);
                    kfree(buf);
                }
            }
        }
    }

    kfree(table);
    disk_backed = true;
    klog("[VFS] Loaded %u HorizonFS entries from ATA disk\n", sup->entry_count);
    return true;
}

bool vfs_is_disk_backed(void) { return disk_backed; }

static void vfs_populate_defaults(void)
{
    vfs_mkdir("/system");
    vfs_mkdir("/home");
    vfs_mkdir("/home/Desktop");
    vfs_mkdir("/home/Documents");
    vfs_mkdir("/home/Downloads");
    vfs_mkdir("/home/Pictures");
    vfs_mkdir("/apps");

    vfs_write_text_file("/home/Documents/welcome.txt",
        "Добро пожаловать в HorizonOS 2.0.0 \"Aurora Fluent Edition\"!\n\n"
        "Основные возможности:\n"
        "- Аппаратное ускорение LFB: PAT Write-Combining + SSE2 + V-Sync + Dirty Rectangles\n"
        "- Сглаженный интерфейс Windows 10X / Fluent (Acrylic Blur, тени, темы Dark/Light)\n"
        "- Настоящий сетевой стек: RTL8139 + DHCP + DNS + ICMP Ping + TCP + HTTP/1.1\n"
        "- Звуковая система: SoundBlaster 16 ISA DMA + PC Speaker fallback\n"
        "- Среда восстановления: удерживайте SHIFT при запуске или выберите в меню Пуск!\n");

    vfs_write_text_file("/system/horizon.cfg",
        "os=HorizonOS\nversion=2.0.0\ncodename=Aurora Fluent Edition\n"
        "arch=i686\ntheme=dark\n");

    vfs_write_text_file("/apps/manifest.txt",
        "Horizon Browser\nHorizon Store\nHorizon Explorer\nHorizon Terminal\n"
        "Horizon Settings\nTask Manager\nHorizon Pad\nHorizon Paint\nHorizon Calc\n");
}

void vfs_reset_to_factory(void)
{
    if (vfs_root != NULL) {
        vfs_free_recursive(vfs_root);
        vfs_root = NULL;
    }
    vfs_root = vfs_alloc_node("/", VFS_DIR, 0755u, NULL);
    vfs_populate_defaults();
    if (ata_get_info()->present) {
        vfs_sync_to_disk();
    }
}

uint32_t vfs_check_integrity(void)
{
    static const char *required_dirs[] = {
        "/system", "/home", "/home/Desktop", "/home/Documents",
        "/home/Downloads", "/home/Pictures", "/apps"
    };
    uint32_t repaired = 0u;
    uint32_t i;
    for (i = 0u; i < ARRAY_SIZE(required_dirs); i++) {
        if (vfs_find(required_dirs[i]) == NULL) {
            vfs_mkdir(required_dirs[i]);
            repaired++;
        }
    }
    if (vfs_find("/system/horizon.cfg") == NULL) {
        vfs_write_text_file("/system/horizon.cfg",
            "os=HorizonOS\nversion=2.0.0\ncodename=Aurora Fluent Edition\n");
        repaired++;
    }
    return repaired;
}

void vfs_init(void)
{
    vfs_root = vfs_alloc_node("/", VFS_DIR, 0755u, NULL);
    vfs_populate_defaults();
    if (ata_get_info()->present) {
        vfs_load_from_disk();
    }
    klog("[VFS] HorizonFS ready (disk_backed=%u)\n", disk_backed ? 1u : 0u);
}

int32_t vfs_read_text_file(const char *path, char *buf, uint32_t max_len)
{
    vfs_file_t *f;
    ssize_t n;
    if (path == NULL || buf == NULL || max_len == 0u) return -1;
    f = vfs_open(path, VFS_O_READ);
    if (f == NULL) {
        buf[0] = '\0';
        return -1;
    }
    n = vfs_read(f, 0u, max_len - 1u, buf);
    vfs_close(f);
    if (n < 0) {
        buf[0] = '\0';
        return -1;
    }
    buf[n] = '\0';
    return (int32_t)n;
}

void vfs_get_path(const vfs_node_t *node, char *out, size_t out_size)
{
    const vfs_node_t *stack[16];
    int depth = 0;
    const vfs_node_t *cur = node;
    if (out == NULL || out_size == 0u) return;
    out[0] = '\0';
    if (node == NULL || node->parent == NULL) {
        strncpy(out, "/", out_size - 1u);
        out[out_size - 1u] = '\0';
        return;
    }
    while (cur != NULL && cur->parent != NULL && depth < 16) {
        stack[depth++] = cur;
        cur = cur->parent;
    }
    while (depth > 0) {
        strlcat(out, "/", out_size);
        strlcat(out, stack[--depth]->name, out_size);
    }
}
