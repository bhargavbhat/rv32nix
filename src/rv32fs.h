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
    RV32FS_OPEN_BYTES = 2,
    RV32FS_OPEN_APPEND = 0x1000,
    RV32FS_OPEN_DEVICE = 0x2000,
    RV32FS_OPEN_TTY = 0x4000,
    RV32FS_OPEN_VALID = 0x8000,
    RV32FS_OPEN_ID_MASK = 0x1F,
    RV32FS_OPEN_OFFSET_MAX = 127,
    RV32FS_DEV_TTYS0 = 116,
    RV32FS_DEV_TTYS1 = 117
};

struct rv32fs_work
{
    const char *name;
    const char *patch;
    uint32_t tag;
    uint32_t id_mask;
    uint16_t seq;
    uint16_t found_seq;
    uint16_t hw;
    uint16_t hw2;
    uint16_t src_block;
    uint16_t dst_block;
    uint8_t patch_off;
    uint8_t patch_len;
    uint16_t i;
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
int rv32fs_rename_path(int cwd_inum, int id, const char *newpath);
int rv32fs_stat_path(int cwd_inum, const char *path, struct sys_stat *st);
int rv32fs_truncate(int id);

static __attribute__((always_inline)) inline uint16_t rv32fs_open_word(const uint8_t *open)
{
    return (uint16_t)open[0] | (uint16_t)((uint16_t)open[1] << 8);
}

static __attribute__((always_inline)) inline void rv32fs_open_set_word(uint8_t *open, uint16_t value)
{
    open[0] = (uint8_t)(value & 0xFFu);
    open[1] = (uint8_t)((value >> 8) & 0xFFu);
}

static __attribute__((always_inline)) inline void rv32fs_open_clear(uint8_t *open)
{
    rv32fs_open_set_word(open, 0);
}

static __attribute__((always_inline)) inline void rv32fs_open_set(uint8_t *open, uint8_t id, uint16_t flags)
{
    uint16_t value = (uint16_t)(((uint16_t)id & 0x1Fu) |
                                (flags & 0xF000u));
    rv32fs_open_set_word(open, value);
}

static __attribute__((always_inline)) inline int rv32fs_open_valid(const uint8_t *open)
{
    return (rv32fs_open_word(open) & RV32FS_OPEN_VALID) != 0;
}

static __attribute__((always_inline)) inline uint8_t rv32fs_open_id(const uint8_t *open)
{
    return (uint8_t)(rv32fs_open_word(open) & RV32FS_OPEN_ID_MASK);
}

static __attribute__((always_inline)) inline uint16_t rv32fs_open_flags(const uint8_t *open)
{
    return (uint16_t)(rv32fs_open_word(open) & 0xF000u);
}

static __attribute__((always_inline)) inline uint8_t rv32fs_open_offset(const uint8_t *open)
{
    return (uint8_t)((rv32fs_open_word(open) >> 5) & 0x7Fu);
}

static __attribute__((always_inline)) inline void rv32fs_open_set_offset(uint8_t *open, uint16_t offset)
{
    uint16_t value = (uint16_t)(rv32fs_open_word(open) & 0xF01Fu);
    value = (uint16_t)(value | (uint16_t)(offset << 5));
    rv32fs_open_set_word(open, value);
}
