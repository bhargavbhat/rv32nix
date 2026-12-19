#pragma once
#include <stdint.h>

enum
{
    RV32FS_OP_DATA = 0,
    RV32FS_OP_CREATE = 1,
    RV32FS_OP_DELETE = 2,
    RV32FS_OP_BAD = 3,
    RV32FS_OP_VOLUME = 3
};

enum
{
    RV32FS_FLAG_EXT = 0x10,
    RV32FS_FLAG_OP_HI = 0x08,
    RV32FS_FLAG_LOW_MASK = 0x07
};

enum
{
    RV32FS_PROFILE_XS = 0,
    RV32FS_PROFILE_S = 1,
    RV32FS_PROFILE_M = 2,
    RV32FS_PROFILE_L = 3,
    RV32FS_PROFILE_XL = 4,
    RV32FS_PROFILE_XXL = 5,
    RV32FS_PROFILE_COUNT = 6
};

enum
{
    RV32FS_RECORD_XS = 64,
    RV32FS_RECORD_S = 128,
    RV32FS_RECORD_M = 256,
    RV32FS_RECORD_L = 512,
    RV32FS_RECORD_XL = 1024,
    RV32FS_RECORD_XXL = 2048,
    RV32FS_HDR_BASE = 4,
    RV32FS_HDR_EXT = 8,
    RV32FS_NAME_XS = 8,
    RV32FS_NAME_S = 16,
    RV32FS_NAME_M = 32,
    RV32FS_NAME_L = 64,
    RV32FS_NAME_XL = 128,
    RV32FS_NAME_XXL = 256
};

struct rv32fs_geometry
{
    uint8_t profile;
    uint16_t record_size;
    uint8_t header_size;
    uint16_t body_size;
    uint16_t name_field;
    uint8_t name_chars;
    uint8_t chunk_index_bytes;
    uint8_t inline_len_bytes;
    uint8_t parent_bytes;
    uint8_t offset_bits;
    uint8_t chunk_max;
    uint8_t depth_max;
    uint8_t ext;
    uint8_t has_marker;
    uint32_t max_file_size;
    uint16_t inline_bytes;
    uint16_t chunk_data_bytes;
};

extern const struct rv32fs_geometry rv32fs_geometries[RV32FS_PROFILE_COUNT];

static inline uint32_t rv32fs_hdr_tag(uint16_t hw0, uint8_t byte2)
{
    return (uint32_t)hw0 | ((uint32_t)byte2 << 16);
}

static inline uint16_t rv32fs_hdr_tag_hw0(uint32_t tag)
{
    return (uint16_t)(tag & 0xFFFFu);
}

static inline uint8_t rv32fs_hdr_tag_byte2(uint32_t tag)
{
    return (uint8_t)((tag >> 16) & 0xFFu);
}

static inline uint16_t rv32fs_hdr_tag_pack_lo(uint16_t seq, uint8_t id, uint8_t op, uint8_t flags)
{
    uint32_t tag = ((uint32_t)seq & 0x0FFFu) |
                   (((uint32_t)id & 0x1Fu) << 12) |
                   (((uint32_t)op & 0x03u) << 17) |
                   (((uint32_t)flags & 0x1Fu) << 19);
    return (uint16_t)(tag & 0xFFFFu);
}

static inline uint8_t rv32fs_hdr_tag_pack_byte2(uint16_t seq, uint8_t id, uint8_t op, uint8_t flags)
{
    uint32_t tag = ((uint32_t)seq & 0x0FFFu) |
                   (((uint32_t)id & 0x1Fu) << 12) |
                   (((uint32_t)op & 0x03u) << 17) |
                   (((uint32_t)flags & 0x1Fu) << 19);
    return (uint8_t)((tag >> 16) & 0xFFu);
}

static inline uint16_t rv32fs_hdr_seq12(uint32_t tag)
{
    return (uint16_t)(tag & 0x0FFFu);
}

static inline uint8_t rv32fs_hdr_id5(uint32_t tag)
{
    return (uint8_t)((tag >> 12) & 0x1Fu);
}

static inline uint8_t rv32fs_hdr_op_base(uint32_t tag)
{
    return (uint8_t)((tag >> 17) & 0x03u);
}

static inline uint8_t rv32fs_hdr_flags(uint32_t tag)
{
    return (uint8_t)((tag >> 19) & 0x1Fu);
}

static inline uint8_t rv32fs_hdr_ext(uint32_t tag)
{
    return (uint8_t)(rv32fs_hdr_flags(tag) & RV32FS_FLAG_EXT);
}

static inline uint8_t rv32fs_hdr_op(uint32_t tag)
{
    uint8_t op = rv32fs_hdr_op_base(tag);
    if ((rv32fs_hdr_flags(tag) & RV32FS_FLAG_OP_HI) != 0)
        op = (uint8_t)(op | 0x04u);
    return op;
}

static inline uint8_t rv32fs_hdr_chunk_xs(uint32_t tag)
{
    return (uint8_t)(rv32fs_hdr_flags(tag) & RV32FS_FLAG_LOW_MASK);
}

static inline uint32_t rv32fs_hdr_ext_pack(uint16_t seq_hi, uint16_t id_hi)
{
    return ((uint32_t)seq_hi & 0x0FFFu) |
           (((uint32_t)id_hi & 0x07FFu) << 12);
}

static inline uint16_t rv32fs_hdr_ext_seq_hi(uint32_t ext)
{
    return (uint16_t)(ext & 0x0FFFu);
}

static inline uint16_t rv32fs_hdr_ext_id_hi(uint32_t ext)
{
    return (uint16_t)((ext >> 12) & 0x07FFu);
}

static inline uint32_t rv32fs_hdr_seq(uint32_t tag, uint32_t ext)
{
    if (rv32fs_hdr_ext(tag) == 0)
        return rv32fs_hdr_seq12(tag);
    return (uint32_t)rv32fs_hdr_seq12(tag) | ((uint32_t)rv32fs_hdr_ext_seq_hi(ext) << 12);
}

static inline uint16_t rv32fs_hdr_id(uint32_t tag, uint32_t ext)
{
    if (rv32fs_hdr_ext(tag) == 0)
        return (uint16_t)rv32fs_hdr_id5(tag);
    return (uint16_t)(rv32fs_hdr_id5(tag) | (rv32fs_hdr_ext_id_hi(ext) << 5));
}

static inline uint8_t rv32fs_crc8_update(uint8_t crc, uint8_t byte)
{
    uint8_t i;
    crc ^= byte;
    for (i = 0; i < 8u; i++)
    {
        if ((crc & 0x80u) != 0)
            crc = (uint8_t)((uint8_t)(crc << 1) ^ 0x07u);
        else
            crc = (uint8_t)(crc << 1);
    }
    return crc;
}
