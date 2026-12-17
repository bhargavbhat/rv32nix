#include "rv32nix.h"
#include "filesystem.h"

struct block
{
    int8_t next;
    char data[FS_BLOCK_DATA_BYTES];
};

struct dev_entry
{
    char name[FS_NAME_LEN];
    uint8_t pin;
};

static struct inode inode_list[FS_MAX_INODES];
static struct block block_pool[FS_POOL_BLOCKS];
static uint8_t block_pool_used;
static const struct dev_entry fstab[FS_DEV_COUNT] =
{
    {"gpio0", 0}, {"gpio1", 1}, {"gpio2", 2}, {"gpio3", 3},
    {"gpio4", 4}, {"gpio5", 5}, {"gpio6", 6}, {"gpio7", 7},
    {"gpio8", 8}, {"gpio9", 9}, {"gpio10", 10}, {"gpio11", 11},
    {"gpio12", 12}, {"gpio13", 13}, {"gpio14", 14}, {"gpio15", 15}
};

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
    struct inode *ip = &inode_list[inum];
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
    return (inum >= 0 && inum < FS_MAX_INODES) ? &inode_list[inum] : 0;
}
int fs_is_dev(int id)
{
    return id >= FS_DEV_BASE && id < FS_DEV_BASE + FS_DEV_COUNT;
}
const char *fs_dev_name(int id)
{
    return fs_is_dev(id) ? fstab[id - FS_DEV_BASE].name : "";
}
int fs_dev_pin(int id)
{
    return fs_is_dev(id) ? (int)fstab[id - FS_DEV_BASE].pin : -ENODEV;
}

static int append_str(char *buf, int pos, int buf_len, const char *s)
{
    while (*s != '\0' && pos < buf_len - 1)
        buf[pos++] = *s++;
    return pos;
}

void fs_dir_name(int inum, char *buf, int buf_len)
{
    int pos = 0;
    if (buf_len <= 0)
        return;
    if (inum == FS_ROOT_INUM)
    {
        if (buf_len > 1)
            buf[pos++] = '/';
    }
    else if (inum == FS_DEV_INUM)
    {
        pos = append_str(buf, pos, buf_len, "/dev/");
    }
    else if (inum >= 0 && inum < FS_MAX_INODES)
    {
        pos = append_str(buf, pos, buf_len,
                         inode_parent(&inode_list[inum]) == FS_DEV_INUM ? "/dev/" : "/");
        pos = append_str(buf, pos, buf_len, inode_list[inum].name);
        pos = append_str(buf, pos, buf_len, "/");
    }
    buf[pos] = '\0';
}

static int find_inode(int parent, const char *name, enum fs_node_type type)
{
    int i;
    for (i = 0; i < FS_MAX_INODES; i++)
    {
        if (!inode_is_free(&inode_list[i]) &&
                inode_parent(&inode_list[i]) == parent &&
                strcmp(name, inode_list[i].name) == 0 &&
                (type == FS_ANY || inode_is_dir(&inode_list[i]) == type))
            return i;
    }
    return -ENOENT;
}

static int fs_dir_inum(const char *dir)
{
    const char *p;
    char comp[FS_NAME_LEN];
    int n = 0, found;
    if (strcmp(dir, "/") == 0)
        return FS_ROOT_INUM;
    if (strcmp(dir, "/dev/") == 0)
        return FS_DEV_INUM;
    if (dir[0] != '/')
        return -EINVAL;
    p = dir + 1;
    while (p[n] != '\0' && p[n] != '/' && n < FS_NAME_CHARS)
    {
        comp[n] = p[n];
        n++;
    }
    comp[n] = '\0';
    p += (p[n] == '/') ? n + 1 : n;
    found = find_inode(FS_ROOT_INUM, comp, FS_DIR);
    if (found < 0)
        found = find_inode(FS_DEV_INUM, comp, FS_DIR);
    if (found < 0)
        return -ENOENT;
    return (strcmp(p, "") == 0 || strcmp(p, "/") == 0) ? found : -ENOENT;
}

int fs_find(const char *dir, const char *name, enum fs_node_type type)
{
    int dir_inum = fs_dir_inum(dir);
    int found, i;
    if (dir_inum < 0)
        return -ENOENT;
    found = find_inode(dir_inum, name, type);
    if (found >= 0)
        return found;
    if (dir_inum == FS_DEV_INUM && type != FS_DIR)
    {
        for (i = 0; i < FS_DEV_COUNT; i++)
        {
            if (strcmp(name, fstab[i].name) == 0)
                return FS_DEV_BASE + i;
        }
    }
    return -ENOENT;
}

int fs_create(const char *dir, const char *name, int is_dir)
{
    int dir_inum = fs_dir_inum(dir);
    int i;
    if (dir_inum < 0)
        return -EINVAL;
    if (fs_find(dir, name, FS_ANY) >= 0)
        return -EEXIST;
    for (i = 0; i < FS_MAX_INODES; i++)
    {
        if (inode_is_free(&inode_list[i]))
        {
            inode_init(i, name, dir_inum, is_dir);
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
        int next = block_pool[b].next;
        block_pool_used = (uint8_t)(block_pool_used & ~(1u << b));
        b = next;
    }
}
static int alloc_block(void)
{
    int b;
    for (b = 0; b < FS_POOL_BLOCKS; b++)
    {
        if (!(block_pool_used & (1u << b)))
        {
            int i;
            block_pool_used |= (uint8_t)(1u << b);
            block_pool[b].next = -1;
            for (i = 0; i < FS_BLOCK_DATA_BYTES; i++)
                block_pool[b].data[i] = '\0';
            return b;
        }
    }
    return -ENOSPC;
}
int fs_write_buf(int id, const char *buf, int len)
{
    int need, pos = 0, b, prev, i;
    if (fs_is_dev(id))
        return -ENODEV;
    if (id < 0 || id >= FS_MAX_INODES || inode_is_free(&inode_list[id]) || len < 0)
        return -EINVAL;
    if (len > FS_MAX_FILE_BYTES)
        return -ENOSPC;
    free_chain(inode_first_block(&inode_list[id]));
    inode_set_first_block(&inode_list[id], FS_BLOCK_NONE);
    if (len == 0)
        return 0;
    need = (len + FS_BLOCK_DATA_BYTES - 1) / FS_BLOCK_DATA_BYTES;
    b = alloc_block();
    if (b < 0)
        return b;
    inode_set_first_block(&inode_list[id], b);
    prev = b;
    for (i = 1; i < need; i++)
    {
        int nb = alloc_block();
        if (nb < 0)
            return nb;
        block_pool[prev].next = (int8_t)nb;
        prev = nb;
    }
    b = inode_first_block(&inode_list[id]);
    while (pos < len && b >= 0 && b < FS_POOL_BLOCKS)
    {
        int off = 0;
        while (off < FS_BLOCK_DATA_BYTES && pos < len)
            block_pool[b].data[off++] = buf[pos++];
        b = block_pool[b].next;
    }
    return 0;
}

int fs_read(int id, int pos, char *buf, int len)
{
    int b, i = 0, off = pos;
    if (id < 0 || id >= FS_MAX_INODES || pos < 0 || len < 0)
        return -EINVAL;
    b = inode_first_block(&inode_list[id]);
    while (b != FS_BLOCK_NONE && b >= 0 && b < FS_POOL_BLOCKS && off >= FS_BLOCK_DATA_BYTES)
    {
        b = block_pool[b].next;
        off -= FS_BLOCK_DATA_BYTES;
    }
    if (b == FS_BLOCK_NONE || b < 0 || b >= FS_POOL_BLOCKS)
        return 0;
    while (i < len && b != FS_BLOCK_NONE && b >= 0 && b < FS_POOL_BLOCKS)
    {
        char c = block_pool[b].data[off];
        if (c == '\0')
            break;
        buf[i++] = c;
        off++;
        if (off == FS_BLOCK_DATA_BYTES)
        {
            b = block_pool[b].next;
            off = 0;
        }
    }
    return i;
}
