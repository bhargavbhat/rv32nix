#include "rv32nix.h"
#include "filesystem.h"

static int inode_first_block(const struct inode *ip)
{
    return (int)((ip->meta >> FS_META_BLOCK_SHIFT) & FS_META_BLOCK_MASK);
}
static void inode_set_first_block(struct inode *ip, int block)
{
    ip->meta = (uint8_t)((ip->meta & FS_META_LOW_MASK) |
                         ((uint8_t)block << FS_META_BLOCK_SHIFT));
}
static void inode_init(int inum, const char *name, int parent, int is_dir)
{
    struct inode *ip = &kctx.inode_list[inum];
    int i = 0;
    while (name[i] != '\0' && i < FS_NAME_CHARS)
    {
        ip->name[i] = name[i];
        i++;
    }
    while (i < FS_NAME_LEN)
    {
        ip->name[i] = '\0';
        i++;
    }
    ip->meta = (uint8_t)(parent & FS_META_PARENT_MASK) |
               (is_dir ? FS_META_DIR_BIT : 0u) |
               ((uint8_t)FS_BLOCK_NONE << FS_META_BLOCK_SHIFT);
}

void fs_init(void)
{
    inode_init(FS_ROOT_INUM, "/", FS_ROOT_INUM, 1);
    inode_init(FS_DEV_INUM, "dev", FS_ROOT_INUM, 1);
    printk("Kernel initialized");
    printk("Filesystem mounted");
    printk("Ready for commands");
}

struct inode *fs_inode(int inum)
{
    return (inum >= 0 && inum < FS_MAX_INODES) ? &kctx.inode_list[inum] : 0;
}
int fs_is_dev(int id)
{
    return id >= FS_DEV_BASE && id < FS_DEV_BASE + FS_DEV_COUNT;
}
void fs_dev_name(int id, char *buf, int buf_len)
{
    int pos = 0, pin;
    if (buf_len <= 0)
        return;
    buf[0] = '\0';
    if (!fs_is_dev(id))
        return;
    pin = id - FS_DEV_BASE;
    while (pos < 4 && pos < buf_len - 1)
    {
        buf[pos] = "gpio"[pos];
        pos++;
    }
    if (pin >= 10 && pos < buf_len - 1)
    {
        buf[pos++] = '1';
        pin -= 10;
    }
    if (pos < buf_len - 1)
        buf[pos++] = (char)('0' + pin);
    buf[pos] = '\0';
}
int fs_dev_pin(int id)
{
    return fs_is_dev(id) ? id - FS_DEV_BASE : -ENODEV;
}

void fs_dir_name(int inum, char *buf, int buf_len)
{
    int pos = 0;
    if (buf_len <= 0)
        return;
    buf[0] = '\0';
    if (inum == FS_ROOT_INUM)
    {
        pos = str_cat(buf, pos, buf_len, "/");
    }
    else if (inum == FS_DEV_INUM)
    {
        pos = str_cat(buf, pos, buf_len, "/dev/");
    }
    else if (inum >= 0 && inum < FS_MAX_INODES)
    {
        pos = str_cat(buf, pos, buf_len,
                      inode_parent(&kctx.inode_list[inum]) == FS_DEV_INUM ? "/dev/" : "/");
        pos = str_cat(buf, pos, buf_len, kctx.inode_list[inum].name);
        pos = str_cat(buf, pos, buf_len, "/");
    }
    buf[pos] = '\0';
}

static __attribute__((always_inline)) inline int name_eq_span(const char *path, int len, const char *name)
{
    int i;
    if (len < 0 || len >= FS_NAME_LEN)
        return 0;
    for (i = 0; i < len; i++)
    {
        if (name[i] == '\0' || path[i] != name[i])
            return 0;
    }
    return name[len] == '\0';
}

static __attribute__((always_inline)) inline int find_inode_span(int parent, const char *path, int len, enum fs_node_type type)
{
    int i;
    for (i = 0; i < FS_MAX_INODES; i++)
    {
        if (!inode_is_free(&kctx.inode_list[i]) &&
                inode_parent(&kctx.inode_list[i]) == parent &&
                name_eq_span(path, len, kctx.inode_list[i].name) &&
                (type == FS_ANY || inode_is_dir(&kctx.inode_list[i]) == type))
            return i;
    }
    return -ENOENT;
}

static int dev_id_from_span(const char *path, int len)
{
    int pin;
    if (len < 5 || len > 6)
        return -ENOENT;
    if (path[0] != 'g' || path[1] != 'p' || path[2] != 'i' || path[3] != 'o')
        return -ENOENT;
    if (len == 5)
    {
        if (path[4] < '0' || path[4] > '9')
            return -ENOENT;
        pin = path[4] - '0';
    }
    else
    {
        if (path[4] != '1' || path[5] < '0' || path[5] > '5')
            return -ENOENT;
        pin = 10 + (path[5] - '0');
    }
    return FS_DEV_BASE + pin;
}

static int type_ok(int id, enum fs_node_type type)
{
    if (type == FS_ANY)
        return 1;
    if (fs_is_dev(id))
        return type == FS_FILE;
    return inode_is_dir(&kctx.inode_list[id]) == type;
}

int fs_find(int cwd_inum, const char *path, enum fs_node_type type)
{
    int cur = FS_ROOT_INUM;
    const char *p = path;
    if (path == 0 || path[0] == '\0')
        return -EINVAL;
    if (path[0] == '/')
    {
        cur = FS_ROOT_INUM;
        p++;
    }
    else
    {
        if (cwd_inum < 0 || cwd_inum >= FS_MAX_INODES)
            return -EINVAL;
        cur = cwd_inum;
    }
    while (*p != '\0')
    {
        const char *start = p;
        int len, id, last;
        if (*p == '/')
        {
            p++;
            continue;
        }
        while (*p != '\0' && *p != '/')
            p++;
        len = (int)(p - start);
        last = (*p == '\0');
        if (len == 1 && start[0] == '.')
        {
            if (last)
                return type_ok(cur, type) ? cur : -EINVAL;
            continue;
        }
        if (len == 2 && start[0] == '.' && start[1] == '.')
        {
            cur = inode_is_free(&kctx.inode_list[cur]) ? FS_ROOT_INUM
                  : inode_parent(&kctx.inode_list[cur]);
            if (last)
                return type_ok(cur, type) ? cur : -EINVAL;
            continue;
        }
        if (len >= FS_NAME_LEN)
            return -ENAMETOOLONG;
        id = find_inode_span(cur, start, len, FS_ANY);
        if (id < 0 && cur == FS_DEV_INUM)
            id = dev_id_from_span(start, len);
        if (id < 0)
            return -ENOENT;
        if (last)
            return type_ok(id, type) ? id : -EINVAL;
        if (fs_is_dev(id) || !inode_is_dir(&kctx.inode_list[id]))
            return -ENOTDIR;
        cur = id;
    }
    return type_ok(cur, type) ? cur : -EINVAL;
}

int fs_create(int cwd_inum, const char *name, int is_dir)
{
    int i;
    if (cwd_inum < 0 || cwd_inum >= FS_MAX_INODES || name == 0 || name[0] == '\0')
        return -EINVAL;
    for (i = 0; name[i] != '\0'; i++)
    {
        if (name[i] == '/')
            return -EINVAL;
    }
    {
        int nlen = 0;
        while (name[nlen] != '\0' && nlen < FS_NAME_CHARS)
            nlen++;
        if (find_inode_span(cwd_inum, name, nlen, FS_ANY) >= 0)
            return -EEXIST;
        if (cwd_inum == FS_DEV_INUM && dev_id_from_span(name, nlen) >= 0)
            return -EEXIST;
    }
    for (i = 0; i < FS_MAX_INODES; i++)
    {
        if (inode_is_free(&kctx.inode_list[i]))
        {
            inode_init(i, name, cwd_inum, is_dir);
            return i;
        }
    }
    return -ENOSPC;
}

static void free_chain(int first)
{
    int b = first;
    while (b != FS_BLOCK_NONE && b >= 0 && b < FS_POOL_BLOCKS)
    {
        int next = kctx.block_pool[b].next;
        kctx.block_pool_used = (uint8_t)(kctx.block_pool_used & ~(1u << b));
        b = next;
    }
}
static int alloc_block(void)
{
    int b;
    for (b = 0; b < FS_POOL_BLOCKS; b++)
    {
        if (!(kctx.block_pool_used & (1u << b)))
        {
            int i;
            kctx.block_pool_used |= (uint8_t)(1u << b);
            kctx.block_pool[b].next = -1;
            for (i = 0; i < FS_BLOCK_DATA_BYTES; i++)
                kctx.block_pool[b].data[i] = '\0';
            return b;
        }
    }
    return -ENOSPC;
}
static int ensure_blocks(int id, int need)
{
    int first = inode_first_block(&kctx.inode_list[id]);
    int last = first, count = 0, b;
    if (need == 0)
        return 0;
    if (first == FS_BLOCK_NONE)
    {
        first = alloc_block();
        if (first < 0)
            return first;
        inode_set_first_block(&kctx.inode_list[id], first);
        last = first;
        count = 1;
    }
    else
    {
        b = first;
        while (b != FS_BLOCK_NONE && b >= 0 && b < FS_POOL_BLOCKS)
        {
            last = b;
            count++;
            b = kctx.block_pool[b].next;
        }
    }
    while (count < need)
    {
        int nb = alloc_block();
        if (nb < 0)
            return nb;
        kctx.block_pool[last].next = (int8_t)nb;
        last = nb;
        count++;
    }
    return 0;
}

static int seek_block(int id, int pos, int *off_out)
{
    int b = inode_first_block(&kctx.inode_list[id]);
    int off = pos;
    while (b != FS_BLOCK_NONE && b >= 0 && b < FS_POOL_BLOCKS && off >= FS_BLOCK_DATA_BYTES)
    {
        b = kctx.block_pool[b].next;
        off -= FS_BLOCK_DATA_BYTES;
    }
    *off_out = off;
    return b;
}

__attribute__((noinline)) int fs_write_at(int id, int pos, const char *buf, int len)
{
    int need = 0, rem, b, off, written = 0, rc;
    if (fs_is_dev(id))
        return -ENODEV;
    if (id < 0 || id >= FS_MAX_INODES || inode_is_free(&kctx.inode_list[id]))
        return -EINVAL;
    if (pos < 0 || len < 0)
        return -EINVAL;
    if (len == 0)
        return 0;
    if (pos > FS_MAX_FILE_BYTES || len > FS_MAX_FILE_BYTES - pos)
        return -ENOSPC;
    rem = pos + len;
    while (rem > 0)
    {
        need++;
        rem -= FS_BLOCK_DATA_BYTES;
    }
    rc = ensure_blocks(id, need);
    if (rc < 0)
        return rc;
    b = seek_block(id, pos, &off);
    while (written < len)
    {
        int chunk = FS_BLOCK_DATA_BYTES - off;
        if (chunk > len - written)
            chunk = len - written;
        while (chunk > 0)
        {
            kctx.block_pool[b].data[off++] = buf[written++];
            chunk--;
        }
        if (written < len)
        {
            b = kctx.block_pool[b].next;
            off = 0;
        }
    }
    if (off < FS_BLOCK_DATA_BYTES)
    {
        kctx.block_pool[b].data[off] = '\0';
    }
    else
    {
        int nb = kctx.block_pool[b].next;
        if (nb >= 0 && nb < FS_POOL_BLOCKS)
            kctx.block_pool[nb].data[0] = '\0';
    }
    return len;
}

int fs_truncate(int id)
{
    if (fs_is_dev(id))
        return -ENODEV;
    if (id < 0 || id >= FS_MAX_INODES || inode_is_free(&kctx.inode_list[id]))
        return -EINVAL;
    free_chain(inode_first_block(&kctx.inode_list[id]));
    inode_set_first_block(&kctx.inode_list[id], FS_BLOCK_NONE);
    return 0;
}

int fs_readdir(int dir_inum, int index, char *name, int name_len, int *is_dir)
{
    int i, count = 0;
    for (i = 0; i < FS_MAX_INODES; i++)
    {
        struct inode *ip = &kctx.inode_list[i];
        if (i != FS_ROOT_INUM && !inode_is_free(ip) && inode_parent(ip) == dir_inum)
        {
            if (count == index)
            {
                str_cat(name, 0, name_len, ip->name);
                if (is_dir)
                    *is_dir = inode_is_dir(ip);
                return 1;
            }
            count++;
        }
    }
    if (dir_inum == FS_DEV_INUM)
    {
        for (i = 0; i < FS_DEV_COUNT; i++)
        {
            if (!hal_gpio_valid(i))
                continue;
            if (count == index)
            {
                fs_dev_name(FS_DEV_BASE + i, name, name_len);
                if (is_dir)
                    *is_dir = 0;
                return 1;
            }
            count++;
        }
    }
    return 0;
}

int fs_read(int id, int pos, char *buf, int len)
{
    int b, i = 0, off = pos;
    if (id < 0 || id >= FS_MAX_INODES || pos < 0 || len < 0)
        return -EINVAL;
    b = seek_block(id, off, &off);
    if (b == FS_BLOCK_NONE || b < 0 || b >= FS_POOL_BLOCKS)
        return 0;
    while (i < len && b != FS_BLOCK_NONE && b >= 0 && b < FS_POOL_BLOCKS)
    {
        char c = kctx.block_pool[b].data[off];
        if (c == '\0')
            break;
        buf[i++] = c;
        off++;
        if (off == FS_BLOCK_DATA_BYTES)
        {
            b = kctx.block_pool[b].next;
            off = 0;
        }
    }
    return i;
}
