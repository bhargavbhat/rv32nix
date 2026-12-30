#pragma once
#include <stdint.h>

enum
{
    RV32FTL_OK = 0,
    RV32FTL_ERR_IO = -1,
    RV32FTL_ERR_RANGE = -2,
    RV32FTL_ERR_READ_ONLY = -3,
    RV32FTL_ERR_GEOMETRY = -4,
    RV32FTL_ERR_FULL = -5
};

enum
{
    RV32FTL_PROGRAM_UNIT = 2,
    RV32FTL_ERASED_BYTE = 0xFF,
    RV32FTL_RWW_UNKNOWN = 0,
    RV32FTL_RWW_SAFE = 1,
    RV32FTL_RWW_NONE = 2
};

struct rv32ftl_media
{
    uint32_t volume_bytes;
    uint16_t record_size;
    uint16_t program_unit;
    uint16_t record_shift;
    uint8_t erased_byte;
    uint8_t rww;
    const void *context;
    int (*init)(const void *context);
    int (*read16)(const void *context, uint32_t offset, uint16_t *value);
    int (*program16)(const void *context, uint32_t offset, uint16_t value);
    int (*erase_block)(const void *context, uint32_t erase_index);
};

extern const struct rv32ftl_media rv32fs_media;
extern const struct rv32ftl_media rv32sd_media;
