#pragma once
#include <stdint.h>
#include <stddef.h>
#include "syscall.h"

struct rv32ftl_media;

enum
{
    RV32FS_ANY = -1,
    RV32FS_FILE = 0,
    RV32FS_DIR = 1
};

enum
{
    RV32FS_MOUNT_ROOT = 0,
    RV32FS_MOUNT_HOME = 1,
    RV32FS_MOUNT_ETC = 2,
    RV32FS_MOUNT_SD0 = 3,
    RV32FS_MOUNT_DEV = CFG_MAX_MOUNTS,
    RV32FS_MOUNT_SHIFT = 6,
    RV32FS_MOUNT_LOCAL_MASK = 63
};

enum
{
    RV32FS_ROOT_NODE = 0,
    RV32FS_DEV_DIR = 1,
    RV32FS_DEV_BASE = 2,
    RV32FS_ROOT_INUM = 1,
    RV32FS_ETC_ROOT_INUM = 2,
    RV32FS_FIRST_INUM = 3,
    RV32FS_MAX_INODE = 63,
    RV32FS_DEV_COUNT = 16,
    RV32FS_DEV_NAMES = 21,
    RV32FS_DEV_TTYS0 = RV32FS_DEV_BASE + RV32FS_DEV_COUNT,
    RV32FS_DEV_TTYS1 = RV32FS_DEV_TTYS0 + 1,
    RV32FS_DEV_LAST = RV32FS_DEV_BASE + RV32FS_DEV_NAMES - 1
};

enum
{
    RV32FS_INODE_FILE = 1,
    RV32FS_INODE_DIR = 2,
    RV32FS_MAX_FILE_BYTES = 1024,
    RV32FS_HDR_BYTES = 8,
    RV32FS_RECORD_BYTES = 64,
    RV32FS_RECORD_SHIFT = 6,
    RV32FS_PAYLOAD_BYTES = 56,
    RV32FS_DIR_SLOTS = 7,
    RV32FS_DIRENT_BYTES = 8
};

typedef char fs_record_pow2[((RV32FS_RECORD_BYTES & (RV32FS_RECORD_BYTES - 1)) == 0) ? 1 : -1];
typedef char fs_dirent_pow2[((RV32FS_DIRENT_BYTES & (RV32FS_DIRENT_BYTES - 1)) == 0) ? 1 : -1];
typedef char fs_record_shift_ok[((1 << RV32FS_RECORD_SHIFT) == RV32FS_RECORD_BYTES) ? 1 : -1];
typedef char fs_record_layout_ok[((RV32FS_HDR_BYTES + RV32FS_PAYLOAD_BYTES) == RV32FS_RECORD_BYTES) ? 1 : -1];
typedef char fs_dir_layout_ok[((RV32FS_DIRENT_BYTES * RV32FS_DIR_SLOTS) == RV32FS_PAYLOAD_BYTES) ? 1 : -1];

enum
{
    RV32FS_OPEN_BYTES = 3,
    RV32FS_OPEN_APPEND = 0x08,
    RV32FS_OPEN_DEVICE = 0x10,
    RV32FS_OPEN_VALID = 0x80,
    RV32FS_OPEN_OFFSET_MAX = 1024
};

struct fs_inode
{
    uint16_t size;
    uint8_t type;
    uint8_t parent;
    uint8_t blocks;
    uint8_t spare;
};

struct fs_dirent
{
    char name[7];
    uint8_t meta;
};

struct rv32fs_work
{
    uint16_t key;
    uint16_t phys;
    uint16_t seq;
    uint8_t len;
    uint8_t cur_mount;
    union
    {
        struct fs_inode inode;
        struct fs_dirent entry;
        uint32_t word;
    } u;
};

int rv32fs_node_mount(int node);
int rv32fs_node_local(int node);
int rv32fs_make_node(int mount, int local);
int rv32fs_is_dev(int node);
int rv32fs_dev_pin(int node);
int rv32fs_init(void);
int rv32fs_mount(const char *path);
int rv32fs_umount(const char *path);
int rv32fs_find(int cwd_node, const char *path, int type);
int rv32fs_create(int cwd_node, const char *path);
int rv32fs_mkdir(int cwd_node, const char *path);
int rv32fs_rmdir(int cwd_node, const char *path);
int rv32fs_write_at(int node, int pos, const char *buf, int len);
int rv32fs_read(int node, int pos, char *buf, int len);
int rv32fs_readdir(int dir_node, int index, char *name, int name_len,
                   struct sys_stat *st);
int rv32fs_size(int node);
int rv32fs_remove(int node);
int rv32fs_rename_path(int cwd_node, int node, const char *newpath);
int rv32fs_stat_path(int cwd_node, const char *path, struct sys_stat *st);
int rv32fs_truncate(int node);
int rv32fs_getcwd(int cwd_node, char *buf, int len);

static __attribute__((always_inline)) inline void rv32fs_open_clear(uint8_t *open)
{
    open[0] = 0;
    open[1] = 0;
    open[2] = 0;
}

static inline void rv32fs_open_set(uint8_t *open, uint16_t id, uint8_t flags)
{
    open[0] = 0;
    open[1] = (uint8_t)id;
    open[2] = (uint8_t)(flags & 0x98u);
}

static inline int rv32fs_open_valid(const uint8_t *open)
{
    return (open[2] & RV32FS_OPEN_VALID) != 0;
}

static __attribute__((always_inline)) inline uint8_t rv32fs_open_id(const uint8_t *open)
{
    return open[1];
}

static __attribute__((always_inline)) inline uint8_t rv32fs_open_flags(const uint8_t *open)
{
    return (uint8_t)(open[2] & 0x18u);
}

static inline uint16_t rv32fs_open_offset(const uint8_t *open)
{
    return (uint16_t)((uint16_t)open[0] |
                      ((uint16_t)(open[2] & 0x07u) << 8));
}

static inline void rv32fs_open_set_offset(uint8_t *open, uint16_t offset)
{
    open[0] = (uint8_t)(offset & 0xFFu);
    open[2] = (uint8_t)((open[2] & 0xF8u) | ((offset >> 8) & 0x07u));
}
