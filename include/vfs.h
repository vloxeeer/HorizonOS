/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * include/vfs.h — VFS + HorizonRAMFS + HorizonFS (ATA LBA28 Persistence)
 */

#ifndef HORIZON_VFS_H
#define HORIZON_VFS_H

#include "types.h"
#include "rtc.h"

#define VFS_NAME_MAX 64u
#define VFS_PATH_MAX 256u

typedef enum {
    VFS_FILE = 1,
    VFS_DIR  = 2
} vfs_node_type_t;

#define VFS_O_READ   (1u << 0)
#define VFS_O_WRITE  (1u << 1)
#define VFS_O_CREATE (1u << 2)
#define VFS_O_APPEND (1u << 3)
#define VFS_O_TRUNC  (1u << 4)

typedef struct vfs_node {
    char             name[VFS_NAME_MAX];
    vfs_node_type_t  type;
    uint32_t         permissions;
    uint32_t         size;
    uint32_t         capacity;
    uint8_t         *data;
    rtc_time_t       created;
    struct vfs_node *parent;
    struct vfs_node *children;
    struct vfs_node *next_sibling;
} vfs_node_t;

typedef struct {
    vfs_node_t *node;
    uint32_t    flags;
    uint32_t    offset;
} vfs_file_t;

void vfs_init(void);
void vfs_reset_to_factory(void);
uint32_t vfs_check_integrity(void);

vfs_file_t *vfs_open(const char *path, uint32_t flags);
void        vfs_close(vfs_file_t *file);
ssize_t     vfs_read(vfs_file_t *file, uint32_t offset, uint32_t size, void *buf);
ssize_t     vfs_write(vfs_file_t *file, uint32_t offset, uint32_t size, const void *buf);

vfs_node_t *vfs_create(const char *path);
vfs_node_t *vfs_mkdir(const char *path);
bool        vfs_delete(const char *path);
bool        vfs_rename(const char *old_path, const char *new_path);
bool        vfs_copy(const char *src_path, const char *dst_path);
vfs_node_t *vfs_readdir(vfs_node_t *dir, uint32_t index);
vfs_node_t *vfs_find(const char *path);
vfs_node_t *vfs_get_root(void);

bool vfs_resolve_path(const char *cwd, const char *input, char *out, size_t out_size);
bool vfs_write_text_file(const char *path, const char *text);
bool vfs_write_binary_file(const char *path, const void *data, uint32_t size);
int32_t vfs_read_text_file(const char *path, char *buf, uint32_t max_len);
void vfs_get_path(const vfs_node_t *node, char *out, size_t out_size);

/* Сохранение и загрузка пользовательских файлов на ATA-диск (если подключён .vdi) */
bool vfs_sync_to_disk(void);
bool vfs_load_from_disk(void);
bool vfs_is_disk_backed(void);

#endif /* HORIZON_VFS_H */
