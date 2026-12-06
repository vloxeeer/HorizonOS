/*
 * HorizonOS v1.0 "Aurora"
 * kernel/vfs.c — Реализация VFS и иерархической RAM-ФС HorizonRAMFS
 */

#include "vfs.h"
#include "kheap.h"
#include "string.h"
#include "serial.h"

static vfs_node_t *vfs_root = NULL;

static vfs_node_t *vfs_alloc_node(const char *name, vfs_node_type_t type,
                                  uint32_t perms, vfs_node_t *parent)
{
    vfs_node_t *node = (vfs_node_t *)kcalloc(1u, sizeof(vfs_node_t));
    if (node == NULL) {
        return NULL;
    }

    strncpy(node->name, name, VFS_NAME_MAX - 1u);
    node->name[VFS_NAME_MAX - 1u] = '\0';
    node->type        = type;
    node->permissions = perms;
    node->parent      = parent;
    rtc_read(&node->created);

    if (parent != NULL) {
        /* Вставляем в конец списка детей родителя для естественного порядка */
        if (parent->children == NULL) {
            parent->children = node;
        } else {
            vfs_node_t *last = parent->children;
            while (last->next_sibling != NULL) {
                last = last->next_sibling;
            }
            last->next_sibling = node;
        }
    }
    return node;
}

static vfs_node_t *vfs_find_child(vfs_node_t *dir, const char *name)
{
    vfs_node_t *cur;
    if (dir == NULL || dir->type != VFS_DIR || name == NULL) {
        return NULL;
    }
    if (strcmp(name, ".") == 0) {
        return dir;
    }
    if (strcmp(name, "..") == 0) {
        return (dir->parent != NULL) ? dir->parent : dir;
    }

    cur = dir->children;
    while (cur != NULL) {
        if (strcmp(cur->name, name) == 0) {
            return cur;
        }
        cur = cur->next_sibling;
    }
    return NULL;
}

bool vfs_resolve_path(const char *cwd, const char *input, char *out, size_t out_size)
{
    char combined[VFS_PATH_MAX];
    char segments[24][VFS_NAME_MAX];
    int seg_count = 0;
    char *tok;
    size_t pos = 0u;
    int i;

    if (input == NULL || out == NULL || out_size < 2u) {
        return false;
    }

    if (input[0] == '/') {
        strncpy(combined, input, sizeof(combined) - 1u);
    } else {
        const char *base = (cwd != NULL && cwd[0] == '/') ? cwd : "/";
        if (strcmp(base, "/") == 0) {
            ksnprintf(combined, sizeof(combined), "/%s", input);
        } else {
            ksnprintf(combined, sizeof(combined), "%s/%s", base, input);
        }
    }
    combined[sizeof(combined) - 1u] = '\0';

    tok = strtok(combined, "/");
    while (tok != NULL) {
        if (strcmp(tok, ".") == 0 || tok[0] == '\0') {
            /* пропускаем */
        } else if (strcmp(tok, "..") == 0) {
            if (seg_count > 0) {
                seg_count--;
            }
        } else {
            if (seg_count < 24) {
                strncpy(segments[seg_count], tok, VFS_NAME_MAX - 1u);
                segments[seg_count][VFS_NAME_MAX - 1u] = '\0';
                seg_count++;
            }
        }
        tok = strtok(NULL, "/");
    }

    if (seg_count == 0) {
        out[0] = '/';
        out[1] = '\0';
        return true;
    }

    out[0] = '\0';
    for (i = 0; i < seg_count; i++) {
        size_t slen = strlen(segments[i]);
        if (pos + 1u + slen >= out_size) {
            return false;
        }
        out[pos++] = '/';
        memcpy(out + pos, segments[i], slen);
        pos += slen;
        out[pos] = '\0';
    }
    return true;
}

vfs_node_t *vfs_find(const char *path)
{
    char norm[VFS_PATH_MAX];
    char *tok;
    vfs_node_t *cur;

    if (vfs_root == NULL || path == NULL || path[0] == '\0') {
        return NULL;
    }
    if (!vfs_resolve_path("/", path, norm, sizeof(norm))) {
        return NULL;
    }
    if (strcmp(norm, "/") == 0) {
        return vfs_root;
    }

    cur = vfs_root;
    tok = strtok(norm, "/");
    while (tok != NULL) {
        cur = vfs_find_child(cur, tok);
        if (cur == NULL) {
            return NULL;
        }
        tok = strtok(NULL, "/");
    }
    return cur;
}

static bool vfs_split_parent(const char *path, vfs_node_t **out_parent, char *out_name)
{
    char norm[VFS_PATH_MAX];
    char *last_slash;

    if (path == NULL || out_parent == NULL || out_name == NULL) {
        return false;
    }
    if (!vfs_resolve_path("/", path, norm, sizeof(norm))) {
        return false;
    }
    if (strcmp(norm, "/") == 0) {
        return false;
    }

    last_slash = strrchr(norm, '/');
    if (last_slash == NULL) {
        return false;
    }

    strncpy(out_name, last_slash + 1, VFS_NAME_MAX - 1u);
    out_name[VFS_NAME_MAX - 1u] = '\0';
    if (out_name[0] == '\0') {
        return false;
    }

    if (last_slash == norm) {
        *out_parent = vfs_root;
    } else {
        *last_slash = '\0';
        *out_parent = vfs_find(norm);
    }

    return (*out_parent != NULL && (*out_parent)->type == VFS_DIR);
}

vfs_node_t *vfs_mkdir(const char *path)
{
    vfs_node_t *parent = NULL;
    char name[VFS_NAME_MAX];
    vfs_node_t *existing;

    existing = vfs_find(path);
    if (existing != NULL) {
        return (existing->type == VFS_DIR) ? existing : NULL;
    }

    if (!vfs_split_parent(path, &parent, name)) {
        return NULL;
    }

    return vfs_alloc_node(name, VFS_DIR, 0755u, parent);
}

vfs_node_t *vfs_create(const char *path)
{
    vfs_node_t *parent = NULL;
    char name[VFS_NAME_MAX];
    vfs_node_t *existing;

    existing = vfs_find(path);
    if (existing != NULL) {
        return (existing->type == VFS_FILE) ? existing : NULL;
    }

    if (!vfs_split_parent(path, &parent, name)) {
        return NULL;
    }

    return vfs_alloc_node(name, VFS_FILE, 0644u, parent);
}

bool vfs_delete(const char *path)
{
    vfs_node_t *target = vfs_find(path);
    vfs_node_t *parent;
    vfs_node_t *cur;
    vfs_node_t *prev = NULL;

    if (target == NULL || target == vfs_root) {
        return false;
    }
    if (target->type == VFS_DIR && target->children != NULL) {
        return false; /* Не удаляем непустую папку */
    }

    parent = target->parent;
    if (parent == NULL) {
        return false;
    }

    cur = parent->children;
    while (cur != NULL) {
        if (cur == target) {
            if (prev == NULL) {
                parent->children = cur->next_sibling;
            } else {
                prev->next_sibling = cur->next_sibling;
            }
            if (cur->data != NULL) {
                kfree(cur->data);
            }
            kfree(cur);
            return true;
        }
        prev = cur;
        cur = cur->next_sibling;
    }
    return false;
}

vfs_node_t *vfs_readdir(vfs_node_t *dir, uint32_t index)
{
    vfs_node_t *cur;
    uint32_t i = 0u;

    if (dir == NULL || dir->type != VFS_DIR) {
        return NULL;
    }

    cur = dir->children;
    while (cur != NULL) {
        if (i == index) {
            return cur;
        }
        i++;
        cur = cur->next_sibling;
    }
    return NULL;
}

vfs_file_t *vfs_open(const char *path, uint32_t flags)
{
    vfs_node_t *node = vfs_find(path);
    vfs_file_t *file;

    if (node == NULL) {
        if ((flags & VFS_O_CREATE) != 0u) {
            node = vfs_create(path);
        }
        if (node == NULL) {
            return NULL;
        }
    }

    if (node->type != VFS_FILE) {
        return NULL;
    }

    if ((flags & VFS_O_TRUNC) != 0u) {
        node->size = 0u;
    }

    file = (vfs_file_t *)kmalloc(sizeof(vfs_file_t));
    if (file == NULL) {
        return NULL;
    }

    file->node   = node;
    file->flags  = flags;
    file->offset = ((flags & VFS_O_APPEND) != 0u) ? node->size : 0u;
    return file;
}

void vfs_close(vfs_file_t *file)
{
    if (file != NULL) {
        kfree(file);
    }
}

ssize_t vfs_read(vfs_file_t *file, uint32_t offset, uint32_t size, void *buf)
{
    uint32_t avail;
    uint32_t to_read;

    if (file == NULL || file->node == NULL || buf == NULL) {
        return -1;
    }
    if (offset >= file->node->size || size == 0u) {
        return 0;
    }

    avail = file->node->size - offset;
    to_read = (size < avail) ? size : avail;
    memcpy(buf, file->node->data + offset, to_read);
    return (ssize_t)to_read;
}

ssize_t vfs_write(vfs_file_t *file, uint32_t offset, uint32_t size, const void *buf)
{
    vfs_node_t *node;
    uint32_t needed;

    if (file == NULL || file->node == NULL || buf == NULL) {
        return -1;
    }
    if (size == 0u) {
        return 0;
    }

    node = file->node;
    if (offset > UINT32_MAX - size) {
        return -1;
    }
    needed = offset + size;

    if (needed > node->capacity) {
        uint32_t new_cap = (node->capacity == 0u) ? 256u : node->capacity;
        uint8_t *new_buf;
        while (new_cap < needed) {
            if (new_cap > 4u * 1024u * 1024u) {
                new_cap = needed;
                break;
            }
            new_cap *= 2u;
        }
        new_buf = (uint8_t *)krealloc(node->data, new_cap + 1u);
        if (new_buf == NULL) {
            return -1;
        }
        if (new_cap > node->capacity) {
            memset(new_buf + node->capacity, 0, (new_cap + 1u) - node->capacity);
        }
        node->data     = new_buf;
        node->capacity = new_cap;
    }

    memcpy(node->data + offset, buf, size);
    if (needed > node->size) {
        node->size = needed;
    }
    node->data[node->size] = '\0';
    return (ssize_t)size;
}

bool vfs_write_text_file(const char *path, const char *text)
{
    vfs_file_t *f;
    size_t len;
    ssize_t wr;

    if (path == NULL || text == NULL) {
        return false;
    }

    f = vfs_open(path, VFS_O_WRITE | VFS_O_CREATE | VFS_O_TRUNC);
    if (f == NULL) {
        return false;
    }

    len = strlen(text);
    wr = (len == 0u) ? 0 : vfs_write(f, 0u, (uint32_t)len, text);
    vfs_close(f);
    return (wr >= 0);
}

vfs_node_t *vfs_get_root(void)
{
    return vfs_root;
}

void vfs_init(void)
{
    vfs_root = vfs_alloc_node("/", VFS_DIR, 0755u, NULL);
    if (vfs_root == NULL) {
        return;
    }

    vfs_mkdir("/system");
    vfs_mkdir("/home");
    vfs_mkdir("/docs");
    vfs_mkdir("/apps");

    vfs_write_text_file(
        "/home/welcome.txt",
        "Добро пожаловать в HorizonOS v1.0 \"Aurora\"!\n"
        "\n"
        "Это 32-битная bare-metal ОС (x86 Protected Mode), написанная с нуля\n"
        "на C и ассемблере NASM: GDT, IDT, Paging, kmalloc, вытесняющая\n"
        "многозадачность, VFS и оконный менеджер HorizonWM.\n"
        "\n"
        "Что попробовать прямо сейчас:\n"
        "  1. Откройте Horizon Terminal и введите: neofetch, lspci, ps, mem\n"
        "  2. Проверьте звук и исключения: beep 880 120, panic (BSOD)\n"
        "  3. Редактируйте файлы в Horizon Pad и смотрите их в Explorer\n"
        "  4. Переключайте раскладку EN/RU через Alt+Shift или на панели задач\n"
    );

    vfs_write_text_file(
        "/system/horizon.cfg",
        "os.name=HorizonOS\n"
        "os.version=1.0\n"
        "os.codename=Aurora\n"
        "arch=i686\n"
        "timer.hz=1000\n"
        "wm.theme=aurora-dark\n"
        "fs.root=HorizonRAMFS\n"
    );

    vfs_write_text_file(
        "/docs/readme.txt",
        "HorizonOS — краткая памятка пользователя\n"
        "======================================\n"
        "- Перетаскивайте окна за заголовок.\n"
        "- Кнопки окна: [_] свернуть, [□] развернуть, [X] закрыть.\n"
        "- Смена раскладки: Alt+Shift / Ctrl+Shift / клик по [EN]/[RU].\n"
        "- Панель задач внизу содержит меню Horizon и часы из CMOS RTC.\n"
    );

    vfs_write_text_file(
        "/docs/commands.txt",
        "Команды Horizon Terminal:\n"
        "  help, neofetch, sysinfo, lspci, ls, cd, pwd, cat,\n"
        "  mkdir, touch, rm, write, cp, echo, date, uptime,\n"
        "  ps, kill, mem, disk, beep, panic, clear, uname, reboot, shutdown\n"
    );

    vfs_write_text_file(
        "/apps/manifest.txt",
        "1. Horizon Terminal  (/apps/terminal)\n"
        "2. Horizon Explorer  (/apps/explorer)\n"
        "3. Horizon Pad       (/apps/notepad)\n"
        "4. Horizon Calc      (/apps/calc)\n"
        "5. System Monitor    (/apps/sysmon)\n"
    );

    klog("[VFS] HorizonRAMFS mounted at / (/system, /home, /docs, /apps)\n");
}
