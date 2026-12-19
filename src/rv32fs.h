#pragma once
#include <stdint.h>
#include <stddef.h>
#include "syscall.h"
#include "rv32fs_geom.h"

enum
{
    RV32FS_ANY = -1,
    RV32FS_FILE = 0,
    RV32FS_DIR = 1
};

enum
{
    RV32FS_ROOT_INUM = 0,
    RV32FS_DEV_DIR = 31,
    RV32FS_DEV_BASE = 100,
    RV32FS_DEV_COUNT = 16,
    RV32FS_OPEN_BYTES = 3,
    RV32FS_OPEN_READ = 1,
    RV32FS_OPEN_WRITE = 2,
    RV32FS_OPEN_APPEND = 4,
    RV32FS_OPEN_DEVICE = 8,
    RV32FS_OPEN_TTY = 0x20,
    RV32FS_OPEN_VALID = 0x80,
    RV32FS_DEV_TTYS0 = 116,
    RV32FS_DEV_TTYS1 = 117
};

struct rv32fs_work
{
    uint32_t tag;
    uint32_t id_mask;
    uint32_t src_block;
    uint32_t dst_block;
    const char *name;
    const char *patch;
    uint16_t seq;
    uint16_t patch_off;
    uint16_t patch_len;
    volatile uint16_t i;
    uint16_t hw;
    uint16_t found_seq;
    uint16_t hw2;
    uint8_t id;
    uint8_t inline_len;
    uint8_t old_inline_len;
    uint8_t nlen;
    uint8_t crc;
    uint8_t b0;
    uint8_t b1;
    uint8_t status;
};

int rv32fs_init(void);
int rv32fs_is_dev(int id);
int rv32fs_dev_pin(int id);
void rv32fs_dev_name(int id, char *buf, int buf_len);
void rv32fs_dir_name(int inum, char *buf, int buf_len);
int rv32fs_find(int cwd_inum, const char *path, int type);
int rv32fs_create(int cwd_inum, const char *name);
int rv32fs_write_at(int id, int pos, const char *buf, int len);
int rv32fs_read(int id, int pos, char *buf, int len);
int rv32fs_readdir(int dir_inum, int index, char *name, int name_len, int *is_dir);
int rv32fs_size(int id);
int rv32fs_lseek(int id, uint16_t offset);
int rv32fs_remove(int id);
int rv32fs_rename(int id, const char *name);

static inline void rv32fs_open_clear(uint8_t *open)
{
    open[0] = 0;
    open[1] = 0;
    open[2] = 0;
}

static inline void rv32fs_open_set(uint8_t *open, uint8_t id, uint8_t flags)
{
    open[0] = 0;
    open[1] = id;
    open[2] = (uint8_t)(flags & 0xEFu);
}

static inline int rv32fs_open_valid(const uint8_t *open)
{
    return (open[2] & RV32FS_OPEN_VALID) != 0;
}

static inline uint8_t rv32fs_open_id(const uint8_t *open)
{
    return open[1];
}

static inline uint8_t rv32fs_open_flags(const uint8_t *open)
{
    return (uint8_t)(open[2] & 0xEFu);
}

static inline uint16_t rv32fs_open_offset(const uint8_t *open)
{
    return (uint16_t)open[0] | (uint16_t)((open[2] & 0x10u) << 4);
}

static inline void rv32fs_open_set_offset(uint8_t *open, uint16_t offset)
{
    open[0] = (uint8_t)(offset & 0xFFu);
    open[2] = (uint8_t)((open[2] & ~0x10u) | ((offset >> 4) & 0x10u));
}
