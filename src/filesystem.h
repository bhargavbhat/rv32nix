#pragma once
#include "syscall.h"

enum
{
    FS_NAME_LEN = 7,
    FS_NAME_CHARS = FS_NAME_LEN - 1,
    FS_BLOCK_BYTES = 32,
    FS_BLOCK_DATA_BYTES = FS_BLOCK_BYTES - 1,
    FS_META_PARENT_MASK = 0x0F,
    FS_META_DIR_BIT = 0x10,
    FS_META_BLOCK_SHIFT = 5,
    FS_META_BLOCK_MASK = 0x07,
    FS_META_LOW_MASK = 0x1F,
    FS_ROOT_INUM = 0,
    FS_DEV_INUM = 1,
    FS_FREE_INUM = 2,
    FS_MAX_INODES = 3,
    FS_DEV_BASE = 100,
    FS_DEV_COUNT = 16,
    FS_POOL_BLOCKS = 3,
    FS_BLOCK_NONE = 7,
    FS_MAX_FILE_BYTES = FS_POOL_BLOCKS * FS_BLOCK_DATA_BYTES
};

typedef char fs_limits_ok[(FS_MAX_INODES <= 16 &&
                           FS_POOL_BLOCKS <= 7 &&
                           FS_DEV_BASE + FS_DEV_COUNT - 1 <= 127) ? 1 : -1];

struct inode
{
    char name[FS_NAME_LEN];
    uint8_t meta;
};

struct block
{
    int8_t next;
    char data[FS_BLOCK_DATA_BYTES];
};

enum fs_node_type
{
    FS_ANY = -1,
    FS_FILE = 0,
    FS_DIR = 1
};

static inline int inode_parent(const struct inode *ip)
{
    return (int)(ip->meta & FS_META_PARENT_MASK);
}
static inline int inode_is_dir(const struct inode *ip)
{
    return (ip->meta & FS_META_DIR_BIT) != 0;
}
static inline int inode_is_free(const struct inode *ip)
{
    return ip->name[0] == '\0';
}

void fs_init(void);
struct inode *fs_inode(int inum);
int fs_find(int cwd_inum, const char *path, enum fs_node_type type);
int fs_create(int cwd_inum, const char *name, int is_dir);
int fs_is_dev(int id);
void fs_dev_name(int id, char *buf, int buf_len);
int fs_dev_pin(int id);
void fs_dir_name(int inum, char *buf, int buf_len);
int fs_truncate(int id);
int fs_write_at(int id, int pos, const char *buf, int len);
int fs_read(int id, int pos, char *buf, int len);
int fs_readdir(int dir_inum, int index, char *name, int name_len, int *is_dir);
