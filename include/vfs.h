/*
 * HorizonOS v1.0 "Aurora"
 * include/vfs.h — Virtual File System (VFS) + HorizonRAMFS
 *
 * Иерархическая файловая система в памяти с поддержкой директорий, файлов,
 * прав доступа, размера и времени создания (из CMOS RTC).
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

/* Флаги открытия файла (vfs_open) */
#define VFS_O_READ   (1u << 0)
#define VFS_O_WRITE  (1u << 1)
#define VFS_O_CREATE (1u << 2)
#define VFS_O_APPEND (1u << 3)
#define VFS_O_TRUNC  (1u << 4)

typedef struct vfs_node {
    char             name[VFS_NAME_MAX];
    vfs_node_type_t  type;
    uint32_t         permissions; /* POSIX-подобная маска, например 0644 / 0755 */
    uint32_t         size;
    uint32_t         capacity;
    uint8_t         *data;
    rtc_time_t       created;
    struct vfs_node *parent;
    struct vfs_node *children;     /* Первый дочерний узел (для VFS_DIR) */
    struct vfs_node *next_sibling; /* Следующий элемент в той же папке */
} vfs_node_t;

typedef struct {
    vfs_node_t *node;
    uint32_t    flags;
    uint32_t    offset;
} vfs_file_t;

/* Инициализация VFS и создание базовых директорий и файлов HorizonOS. */
void vfs_init(void);

/* Открытие и закрытие файла. */
vfs_file_t *vfs_open(const char *path, uint32_t flags);
void        vfs_close(vfs_file_t *file);

/* Чтение и запись данных (возвращают число байт или -1 при ошибке). */
ssize_t vfs_read(vfs_file_t *file, uint32_t offset, uint32_t size, void *buf);
ssize_t vfs_write(vfs_file_t *file, uint32_t offset, uint32_t size, const void *buf);

/* Создание, удаление и навигация по дереву узлов. */
vfs_node_t *vfs_create(const char *path);
vfs_node_t *vfs_mkdir(const char *path);
bool        vfs_delete(const char *path);
vfs_node_t *vfs_readdir(vfs_node_t *dir, uint32_t index);
vfs_node_t *vfs_find(const char *path);
vfs_node_t *vfs_get_root(void);

/* Нормализация пути с учётом cwd, '.' и '..'. */
bool vfs_resolve_path(const char *cwd, const char *input, char *out, size_t out_size);

/* Вспомогательная запись строки в файл (перезапись целиком). */
bool vfs_write_text_file(const char *path, const char *text);

#endif /* HORIZON_VFS_H */
