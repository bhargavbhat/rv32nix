#include "rv32nix.h"
#include "rv32fs.h"
#include "rv32ftl.h"
#include "hal.h"

const struct rv32fs_geometry rv32fs_geometries[RV32FS_PROFILE_COUNT] =
{
    { RV32FS_PROFILE_XS, 64, 4, 60, 8, 7, 0, 1, 1, 9, 8, 4, 0, 0, 511, 50, 59 },
    { RV32FS_PROFILE_S, 128, 8, 120, 16, 15, 2, 1, 2, 16, 255, 8, 1, 1, 65535, 100, 117 },
    { RV32FS_PROFILE_M, 256, 8, 248, 32, 31, 3, 1, 2, 24, 255, 16, 1, 1, 0, 212, 244 },
    { RV32FS_PROFILE_L, 512, 8, 504, 64, 63, 3, 2, 2, 32, 255, 16, 1, 1, 0, 435, 500 },
    { RV32FS_PROFILE_XL, 1024, 8, 1016, 128, 127, 3, 2, 2, 32, 255, 32, 1, 1, 0, 883, 1012 },
    { RV32FS_PROFILE_XXL, 2048, 8, 2040, 256, 255, 3, 2, 2, 32, 255, 32, 1, 1, 0, 1779, 2036 }
};

enum
{
    RV32FS_MAX_BLOCKS = 32,
    RV32FS_FIRST_FILE_ID = 1,
    RV32FS_LAST_FILE_ID = 30,
    RV32FS_BODY_OFFSET = 4,
    RV32FS_INLINE_BYTES = 50,
    RV32FS_MAX_FILE_BYTES = 50
};

static const struct rv32ftl_media *fs_media(void)
{
    return &rv32fs_media;
}

static uint32_t fs_rec_count(const struct rv32ftl_media *media)
{
    return media->volume_bytes >> media->record_shift;
}

static uint32_t fs_erase_count(const struct rv32ftl_media *media)
{
    return media->volume_bytes >> media->erase_shift;
}

static uint32_t fs_rec_offset(const struct rv32ftl_media *media, uint32_t record)
{
    return record << media->record_shift;
}

static uint32_t fs_erase_offset(const struct rv32ftl_media *media, uint32_t erase_index)
{
    return erase_index << media->erase_shift;
}

static int fs_read16(const struct rv32ftl_media *media, uint32_t offset, uint16_t *value)
{
    if (value == 0 || offset > media->volume_bytes || media->volume_bytes - offset < 2u)
        return RV32FTL_ERR_RANGE;
    return media->read16(media->context, offset, value);
}

static int fs_program16(const struct rv32ftl_media *media, uint32_t offset, uint16_t value)
{
    if ((media->flags & RV32FTL_MEDIA_READ_ONLY) != 0)
        return RV32FTL_ERR_READ_ONLY;
    if (offset > media->volume_bytes || media->volume_bytes - offset < 2u)
        return RV32FTL_ERR_RANGE;
    if ((offset & (media->program_unit - 1u)) != 0)
        return RV32FTL_ERR_RANGE;
    return media->program16(media->context, offset, value);
}

static int fs_erase_block(const struct rv32ftl_media *media, uint32_t erase_index)
{
    if ((media->flags & RV32FTL_MEDIA_READ_ONLY) != 0)
        return RV32FTL_ERR_READ_ONLY;
    if (erase_index >= fs_erase_count(media))
        return RV32FTL_ERR_RANGE;
    if (media->erase_block == 0 || (media->flags & RV32FTL_MEDIA_NO_ERASE) != 0)
        return RV32FTL_OK;
    return media->erase_block(media->context, erase_index);
}

static int fs_range_erased(const struct rv32ftl_media *media, uint32_t offset, uint32_t length)
{
    uint32_t pos = offset;
    uint32_t end;
    uint16_t want;
    uint16_t got;
    if (offset > media->volume_bytes || media->volume_bytes - offset < length)
        return RV32FTL_ERR_RANGE;
    if ((offset & 1u) != 0 || (length & 1u) != 0)
        return RV32FTL_ERR_RANGE;
    want = (uint16_t)(((uint16_t)media->erased_byte << 8) | media->erased_byte);
    end = offset + length;
    while (pos < end)
    {
        int rc = media->read16(media->context, pos, &got);
        if (rc != RV32FTL_OK)
            return rc;
        if (got != want)
            return 0;
        pos += 2u;
    }
    return 1;
}

static int fs_block_erased(const struct rv32ftl_media *media, uint32_t erase_index)
{
    if (erase_index >= fs_erase_count(media))
        return RV32FTL_ERR_RANGE;
    return fs_range_erased(media, fs_erase_offset(media, erase_index), media->erase_size);
}

static int fs_sync_media(const struct rv32ftl_media *media)
{
    if (media->sync == 0)
        return RV32FTL_OK;
    return media->sync(media->context);
}

static int fs_ftl_init(const struct rv32ftl_media *media)
{
    uint32_t record_size;
    uint32_t erase_size;
    int rc;
    if (media == 0 || media->read16 == 0 || media->program16 == 0 || media->erase_block == 0)
        return RV32FTL_ERR_GEOMETRY;
    if (media->program_unit == 0 || media->record_shift >= 31 || media->erase_shift >= 31)
        return RV32FTL_ERR_GEOMETRY;
    record_size = (uint32_t)1u << media->record_shift;
    erase_size = (uint32_t)1u << media->erase_shift;
    if (record_size != media->record_size || erase_size != media->erase_size)
        return RV32FTL_ERR_GEOMETRY;
    if (media->volume_bytes == 0 || (media->volume_bytes & (erase_size - 1u)) != 0)
        return RV32FTL_ERR_GEOMETRY;
    if ((erase_size & (record_size - 1u)) != 0)
        return RV32FTL_ERR_GEOMETRY;
    if (media->program_unit > erase_size || (erase_size & (media->program_unit - 1u)) != 0)
        return RV32FTL_ERR_GEOMETRY;
    if (media->init == 0)
        return RV32FTL_OK;
    rc = media->init(media->context);
    return rc;
}


static uint32_t fs_record_addr(uint32_t block)
{
    return fs_rec_offset(fs_media(), block);
}

static __attribute__((always_inline)) inline int fs_read_byte(uint32_t block, uint16_t pos, uint8_t *value)
{
    uint16_t hw;
    int rc = fs_read16(fs_media(), fs_record_addr(block) + (uint32_t)(pos & 0xFFFEu), &hw);
    if (rc != RV32FTL_OK)
        return rc;
    *value = (uint8_t)((pos & 1u) == 0 ? (hw & 0xFFu) : ((hw >> 8) & 0xFFu));
    return RV32FTL_OK;
}

static int fs_tag_basic(uint32_t tag)
{
    uint8_t id;
    if (rv32fs_hdr_ext(tag) != 0)
        return 0;
    if (rv32fs_hdr_op_base(tag) != RV32FS_OP_CREATE || rv32fs_hdr_flags(tag) != 0)
        return 0;
    id = rv32fs_hdr_id5(tag);
    return id >= RV32FS_FIRST_FILE_ID && id <= RV32FS_LAST_FILE_ID;
}

static int fs_read_valid(uint32_t block)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int rc = fs_read16(fs_media(), fs_record_addr(block), &w->hw);
    if (rc != RV32FTL_OK)
        return rc;
    rc = fs_read16(fs_media(), fs_record_addr(block) + 2u, &w->hw2);
    if (rc != RV32FTL_OK)
        return rc;
    w->tag = rv32fs_hdr_tag(w->hw, (uint8_t)w->hw2);
    if (fs_tag_basic(w->tag) == 0)
        return 0;
    w->crc = rv32fs_crc8_update(0, (uint8_t)(w->hw & 0xFFu));
    w->crc = rv32fs_crc8_update(w->crc, (uint8_t)(w->hw >> 8));
    w->crc = rv32fs_crc8_update(w->crc, (uint8_t)(w->tag >> 16));
    return w->crc == (uint8_t)(w->hw2 >> 8) ? 1 : 0;
}

static int fs_seq_after(uint16_t a, uint16_t b)
{
    int d = (int)((uint16_t)((a - b) & 0x0FFFu));
    if (d >= 0x0800)
        d -= 0x1000;
    return d > 0;
}

static int fs_find_record(uint8_t id, uint32_t *block_out)
{
    struct rv32fs_work *w = &kctx.fs_work;
    w->src_block = 0xFFFFFFFFu;
    w->found_seq = 0;
    for (w->i = 0; w->i < fs_rec_count(fs_media()); w->i++)
    {
        if (fs_read_valid(w->i) != 1)
            continue;
        if (rv32fs_hdr_id5(w->tag) != id)
            continue;
        if (w->src_block == 0xFFFFFFFFu ||
                fs_seq_after(rv32fs_hdr_seq12(w->tag), w->found_seq) != 0)
        {
            w->found_seq = (uint16_t)rv32fs_hdr_seq12(w->tag);
            w->src_block = w->i;
        }
    }
    if (w->src_block == 0xFFFFFFFFu)
        return 0;
    *block_out = w->src_block;
    return 1;
}

static int fs_alloc_block(void)
{
    kctx.fs_work.id_mask = 0;
    kctx.fs_work.dst_block = 0xFFFFFFFFu;
    kctx.fs_work.found_seq = 0;
    kctx.fs_work.status = 0;
    for (kctx.fs_work.i = 0; kctx.fs_work.i < fs_rec_count(fs_media()); kctx.fs_work.i++)
    {
        int rc = fs_block_erased(fs_media(), kctx.fs_work.i);
        if (rc < 0)
            return -EIO;
        if (rc == 1 && kctx.fs_work.dst_block == 0xFFFFFFFFu)
            kctx.fs_work.dst_block = kctx.fs_work.i;
        if (fs_read_valid(kctx.fs_work.i) == 1)
        {
            uint8_t rid = rv32fs_hdr_id5(kctx.fs_work.tag);
            if (rid >= RV32FS_FIRST_FILE_ID && rid <= RV32FS_LAST_FILE_ID)
                kctx.fs_work.id_mask |= (uint32_t)1u << rid;
            if (kctx.fs_work.status == 0 ||
                    fs_seq_after(rv32fs_hdr_seq12(kctx.fs_work.tag), kctx.fs_work.found_seq) != 0)
            {
                kctx.fs_work.found_seq = (uint16_t)rv32fs_hdr_seq12(kctx.fs_work.tag);
                kctx.fs_work.status = 1;
            }
        }
    }
    if (kctx.fs_work.dst_block == 0xFFFFFFFFu)
        return -ENOSPC;
    kctx.fs_work.seq = (uint16_t)((kctx.fs_work.found_seq + 1u) & 0x0FFFu);
    return RV32FTL_OK;
}

__attribute__((noinline)) static int fs_emit_record(void)
{
    int rc;
    kctx.fs_work.tag = (((uint32_t)kctx.fs_work.seq & 0x0FFFu) |
                        (((uint32_t)kctx.fs_work.id & 0x1Fu) << 12) |
                        (((uint32_t)RV32FS_OP_CREATE & 0x03u) << 17));
    kctx.fs_work.crc = rv32fs_crc8_update(0, (uint8_t)(rv32fs_hdr_tag_hw0(kctx.fs_work.tag) & 0xFFu));
    kctx.fs_work.crc = rv32fs_crc8_update(kctx.fs_work.crc, (uint8_t)(rv32fs_hdr_tag_hw0(kctx.fs_work.tag) >> 8));
    kctx.fs_work.crc = rv32fs_crc8_update(kctx.fs_work.crc, rv32fs_hdr_tag_byte2(kctx.fs_work.tag));
    if (kctx.fs_work.src_block != 0xFFFFFFFFu)
    {
        rc = fs_read_byte(kctx.fs_work.src_block, RV32FS_BODY_OFFSET + 1u, &kctx.fs_work.old_inline_len);
        if (rc != RV32FTL_OK)
            return -EIO;
    }
    for (kctx.fs_work.i = 0; kctx.fs_work.i < 30u; kctx.fs_work.i++)
    {
        uint16_t p0 = (uint16_t)(kctx.fs_work.i << 1);
        uint8_t j;
        if (kctx.fs_work.src_block != 0xFFFFFFFFu && p0 >= 10u)
        {
            uint16_t inl0 = (uint16_t)(p0 - 10u);
            uint16_t inl1 = (uint16_t)(inl0 + 1u);
            if (inl1 < kctx.fs_work.inline_len && inl1 < kctx.fs_work.old_inline_len &&
                    (inl1 < kctx.fs_work.patch_off ||
                     inl0 >= (uint16_t)(kctx.fs_work.patch_off + kctx.fs_work.patch_len)))
            {
                rc = fs_read16(fs_media(),
                               fs_record_addr(kctx.fs_work.src_block) + RV32FS_BODY_OFFSET + p0,
                               &kctx.fs_work.hw2);
                if (rc != RV32FTL_OK)
                    return -EIO;
                rc = fs_program16(fs_media(),
                                  fs_record_addr(kctx.fs_work.dst_block) + RV32FS_BODY_OFFSET + p0,
                                  kctx.fs_work.hw2);
                if (rc != RV32FTL_OK)
                    return -EIO;
                continue;
            }
        }
        for (j = 0; j < 2u; j++)
        {
            uint16_t pos = (uint16_t)(p0 + j);
            uint8_t b = 0;
            uint8_t *dst = j == 0 ? &kctx.fs_work.b0 : &kctx.fs_work.b1;
            if (pos == 0u)
            {
                if (kctx.fs_work.src_block != 0xFFFFFFFFu)
                {
                    rc = fs_read_byte(kctx.fs_work.src_block, RV32FS_BODY_OFFSET, &b);
                    if (rc != RV32FTL_OK)
                        return -EIO;
                }
            }
            else if (pos == 1u)
                b = kctx.fs_work.inline_len;
            else if (pos < 10u)
            {
                if (kctx.fs_work.nlen != 0)
                {
                    if ((pos - 2u) < kctx.fs_work.nlen)
                        b = (uint8_t)kctx.fs_work.name[pos - 2u];
                }
                else if (kctx.fs_work.src_block != 0xFFFFFFFFu)
                {
                    rc = fs_read_byte(kctx.fs_work.src_block, (uint16_t)(RV32FS_BODY_OFFSET + pos), &b);
                    if (rc != RV32FTL_OK)
                        return -EIO;
                }
            }
            else
            {
                uint16_t inl = (uint16_t)(pos - 10u);
                if (inl >= kctx.fs_work.inline_len)
                    b = 0xFFu;
                else if ((int)inl >= (int)kctx.fs_work.patch_off &&
                         (int)inl < (int)kctx.fs_work.patch_off + (int)kctx.fs_work.patch_len)
                    b = (uint8_t)kctx.fs_work.patch[(int)inl - (int)kctx.fs_work.patch_off];
                else if (kctx.fs_work.src_block != 0xFFFFFFFFu && inl < kctx.fs_work.old_inline_len)
                {
                    rc = fs_read_byte(kctx.fs_work.src_block, (uint16_t)(RV32FS_BODY_OFFSET + pos), &b);
                    if (rc != RV32FTL_OK)
                        return -EIO;
                }
            }
            *dst = b;
        }
        rc = fs_program16(fs_media(),
                          fs_record_addr(kctx.fs_work.dst_block) + RV32FS_BODY_OFFSET +
                          ((uint32_t)kctx.fs_work.i << 1),
                          (uint16_t)(kctx.fs_work.b0 | ((uint16_t)kctx.fs_work.b1 << 8)));
        if (rc != RV32FTL_OK)
            return -EIO;
    }
    rc = fs_program16(fs_media(), fs_record_addr(kctx.fs_work.dst_block),
                      rv32fs_hdr_tag_hw0(kctx.fs_work.tag));
    if (rc != RV32FTL_OK)
        return -EIO;
    rc = fs_program16(fs_media(), fs_record_addr(kctx.fs_work.dst_block) + 2u,
                      (uint16_t)(rv32fs_hdr_tag_byte2(kctx.fs_work.tag) |
                                 ((uint16_t)kctx.fs_work.crc << 8)));
    if (rc != RV32FTL_OK)
        return -EIO;
    fs_sync_media(fs_media());
    return RV32FTL_OK;
}

static int fs_inline_len(uint32_t block, uint8_t *len)
{
    uint16_t hw;
    int rc = fs_read16(fs_media(), fs_record_addr(block) + RV32FS_BODY_OFFSET, &hw);
    if (rc != RV32FTL_OK)
        return rc;
    *len = (uint8_t)(hw >> 8);
    return RV32FTL_OK;
}

static int fs_lookup_child(const char *name, int nlen)
{
    if (nlen <= 0 || nlen > 7)
        return -ENAMETOOLONG;
    kctx.fs_work.name = name;
    kctx.fs_work.nlen = (uint8_t)nlen;
    kctx.fs_work.id = 0;
    kctx.fs_work.found_seq = 0;
    for (kctx.fs_work.i = 0; kctx.fs_work.i < fs_rec_count(fs_media()); kctx.fs_work.i++)
    {
        uint8_t j;
        uint8_t eq = 1;
        if (fs_read_valid(kctx.fs_work.i) != 1)
            continue;
        for (j = 0; j < 8u; j++)
        {
            uint8_t b;
            if (fs_read_byte(kctx.fs_work.i, (uint16_t)(RV32FS_BODY_OFFSET + 2u + j), &b) != RV32FTL_OK)
                eq = 0;
            else if (j < kctx.fs_work.nlen)
            {
                if (b != (uint8_t)kctx.fs_work.name[j])
                    eq = 0;
            }
            else if (b != 0)
                eq = 0;
            if (eq == 0)
                break;
        }
        if (eq != 0)
        {
            uint16_t seq = (uint16_t)rv32fs_hdr_seq12(kctx.fs_work.tag);
            if (kctx.fs_work.id == 0 || fs_seq_after(seq, kctx.fs_work.found_seq) != 0)
            {
                kctx.fs_work.found_seq = seq;
                kctx.fs_work.id = rv32fs_hdr_id5(kctx.fs_work.tag);
            }
        }
    }
    return kctx.fs_work.id != 0 ? (int)kctx.fs_work.id : -ENOENT;
}

int rv32fs_is_dev(int id)
{
    return (id >= RV32FS_DEV_BASE && id < RV32FS_DEV_BASE + RV32FS_DEV_COUNT) ||
           id == RV32FS_DEV_TTYS0 || id == RV32FS_DEV_TTYS1;
}

static const char *const fs_tty_names[5] =
{
    "ttyS0", "ttyS1", "stdin", "stdout", "stderr"
};

int rv32fs_dev_pin(int id)
{
    return rv32fs_is_dev(id) ? id - RV32FS_DEV_BASE : -ENODEV;
}

void rv32fs_dev_name(int id, char *buf, int buf_len)
{
    int pos = 0;
    int pin;
    if (buf == 0 || buf_len <= 0)
        return;
    buf[0] = 0;
    if (!rv32fs_is_dev(id))
        return;
    if (id == RV32FS_DEV_TTYS0 || id == RV32FS_DEV_TTYS1)
    {
        const char *s = id == RV32FS_DEV_TTYS1 ? "ttyS1" : "ttyS0";
        while (pos < 5 && pos < buf_len - 1)
        {
            buf[pos] = s[pos];
            pos++;
        }
        buf[pos] = 0;
        return;
    }
    pin = id - RV32FS_DEV_BASE;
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
    buf[pos] = 0;
}

static int fs_dev_from_span(const char *path, int len)
{
    if (len == 5 && path[0] == 't' && path[1] == 't' && path[2] == 'y' &&
            path[3] == 'S' && path[4] == '0')
        return RV32FS_DEV_TTYS0;
    if (len == 5 && path[0] == 't' && path[1] == 't' && path[2] == 'y' &&
            path[3] == 'S' && path[4] == '1')
        return RV32FS_DEV_TTYS1;
    if (len == 5 && path[0] == 's' && path[1] == 't' && path[2] == 'd' &&
            path[3] == 'i' && path[4] == 'n')
        return RV32FS_DEV_TTYS0;
    if (len == 6 && path[0] == 's' && path[1] == 't' && path[2] == 'd' &&
            path[3] == 'o' && path[4] == 'u' && path[5] == 't')
        return RV32FS_DEV_TTYS0;
    if (len == 6 && path[0] == 's' && path[1] == 't' && path[2] == 'd' &&
            path[3] == 'e' && path[4] == 'r' && path[5] == 'r')
        return RV32FS_DEV_TTYS0;
    if (len < 5 || len > 6)
        return -ENOENT;
    if (path[0] != 'g' || path[1] != 'p' || path[2] != 'i' || path[3] != 'o')
        return -ENOENT;
    if (len == 5)
    {
        if (path[4] < '0' || path[4] > '9')
            return -ENOENT;
        return RV32FS_DEV_BASE + (path[4] - '0');
    }
    if (path[4] != '1' || path[5] < '0' || path[5] > '5')
        return -ENOENT;
    return RV32FS_DEV_BASE + 10 + (path[5] - '0');
}

__attribute__((noinline)) int rv32fs_find(int cwd_inum, const char *path, int type)
{
    int cur = cwd_inum;
    const char *p = path;
    int len = 0;
    int id;
    if (path == 0 || path[0] == 0)
        return -EINVAL;
    if (p[0] == '/')
    {
        cur = RV32FS_ROOT_INUM;
        p++;
    }
    else if (cur != RV32FS_ROOT_INUM && cur != RV32FS_DEV_DIR)
        return -EINVAL;
    while (*p == '/')
        p++;
    if (*p == 0)
    {
        if (cur == RV32FS_ROOT_INUM || cur == RV32FS_DEV_DIR)
            return (type == RV32FS_ANY || type == RV32FS_DIR) ? cur : -EINVAL;
        return -EINVAL;
    }
    if (cur == RV32FS_DEV_DIR)
    {
        if (type == RV32FS_DIR)
            return -EINVAL;
        while (p[len] != 0)
            len++;
        id = fs_dev_from_span(p, len);
        return id;
    }
    if (p[0] == 'd' && p[1] == 'e' && p[2] == 'v')
    {
        if (p[3] == 0)
            return (type == RV32FS_ANY || type == RV32FS_DIR) ? RV32FS_DEV_DIR : -EINVAL;
        if (p[3] == '/')
        {
            const char *rest = p + 4;
            int rlen = 0;
            while (rest[rlen] != 0)
                rlen++;
            if (rlen == 0)
                return (type == RV32FS_ANY || type == RV32FS_DIR) ? RV32FS_DEV_DIR : -EINVAL;
            id = fs_dev_from_span(rest, rlen);
            return type == RV32FS_DIR ? -EINVAL : id;
        }
    }
    while (p[len] != 0 && p[len] != '/')
        len++;
    if (len <= 0 || len > 7 || p[len] != 0)
        return p[len] == '/' ? -ENOENT : -ENAMETOOLONG;
    if (type == RV32FS_DIR)
        return -EINVAL;
    return fs_lookup_child(p, len);
}

static int fs_check_name(const char *name)
{
    int n = 0;
    if (name == 0 || name[0] == 0)
        return -EINVAL;
    while (name[n] != 0)
    {
        if (name[n] == '/')
            return -EINVAL;
        n++;
        if (n > 7)
            return -ENAMETOOLONG;
    }
    if ((n == 1 && name[0] == '.') ||
            (n == 2 && name[0] == '.' && name[1] == '.') ||
            (n == 3 && name[0] == 'd' && name[1] == 'e' && name[2] == 'v'))
        return -EEXIST;
    return n;
}

__attribute__((noinline)) int rv32fs_create(int cwd_inum, const char *name)
{
    struct rv32fs_work *w = &kctx.fs_work;
    uint8_t id;
    int rc;
    int nlen = 0;
    if (cwd_inum != RV32FS_ROOT_INUM)
        return -EINVAL;
    nlen = fs_check_name(name);
    if (nlen < 0)
        return nlen;
    rc = fs_lookup_child(name, nlen);
    if (rc != -ENOENT)
        return rc >= 0 ? -EEXIST : rc;
    rc = fs_alloc_block();
    if (rc != RV32FTL_OK)
        return rc;
    id = 0;
    while (id < RV32FS_LAST_FILE_ID &&
            (kctx.fs_work.id_mask & ((uint32_t)1u << (id + 1u))) != 0)
        id++;
    id++;
    if (id > RV32FS_LAST_FILE_ID)
        return -ENOSPC;
    w->src_block = 0xFFFFFFFFu;
    w->id = id;
    w->name = name;
    w->nlen = (uint8_t)nlen;
    w->inline_len = 0;
    w->patch = 0;
    w->patch_off = 0;
    w->patch_len = 0;
    rc = fs_emit_record();
    if (rc != RV32FTL_OK)
        return rc;
    return (int)id;
}

__attribute__((noinline)) int rv32fs_write_at(int id, int pos, const char *buf, int len)
{
    int rc;
    if (rv32fs_is_dev(id))
        return -ENODEV;
    if (id < RV32FS_FIRST_FILE_ID || id > RV32FS_LAST_FILE_ID || pos < -1 || len < 0)
        return -EINVAL;
    kctx.fs_work.id = (uint8_t)id;
    kctx.fs_work.nlen = 0;
    kctx.fs_work.patch = buf;
    kctx.fs_work.patch_len = (uint16_t)len;
    kctx.fs_work.patch_off = (uint16_t)(pos < 0 ? 0 : pos);
    if (fs_find_record((uint8_t)id, &kctx.fs_work.src_block) == 0)
        return -ENOENT;
    if (fs_inline_len(kctx.fs_work.src_block, &kctx.fs_work.old_inline_len) != RV32FTL_OK)
        return -EIO;
    if (pos < 0)
        kctx.fs_work.patch_off = kctx.fs_work.old_inline_len;
    if (kctx.fs_work.patch_len == 0 && kctx.fs_work.patch_off != 0)
        return 0;
    if (kctx.fs_work.patch_off > RV32FS_MAX_FILE_BYTES ||
            kctx.fs_work.patch_len > RV32FS_MAX_FILE_BYTES - kctx.fs_work.patch_off)
        return -ENOSPC;
    kctx.fs_work.inline_len = (uint8_t)(kctx.fs_work.patch_off + kctx.fs_work.patch_len);
    if (kctx.fs_work.inline_len < kctx.fs_work.old_inline_len)
        kctx.fs_work.inline_len =
            kctx.fs_work.patch_len == 0 && kctx.fs_work.patch_off == 0 ?
            0 : kctx.fs_work.old_inline_len;
    rc = fs_alloc_block();
    if (rc != RV32FTL_OK)
        return rc;
    rc = fs_emit_record();
    if (rc != RV32FTL_OK)
        return rc;
    rc = fs_erase_block(fs_media(), kctx.fs_work.src_block);
    if (rc != RV32FTL_OK)
        return -EIO;
    return (int)kctx.fs_work.patch_len;
}

__attribute__((noinline)) int rv32fs_remove(int id)
{
    if (rv32fs_is_dev(id))
        return -ENODEV;
    if (id < RV32FS_FIRST_FILE_ID || id > RV32FS_LAST_FILE_ID)
        return -EINVAL;
    kctx.fs_work.status = 0;
    for (kctx.fs_work.i = 0; kctx.fs_work.i < fs_rec_count(fs_media()); kctx.fs_work.i++)
    {
        if (fs_read_valid(kctx.fs_work.i) == 1 &&
                rv32fs_hdr_id5(kctx.fs_work.tag) == (uint8_t)id)
        {
            if (fs_erase_block(fs_media(), kctx.fs_work.i) != RV32FTL_OK)
                return -EIO;
            kctx.fs_work.status = 1;
        }
    }
    return kctx.fs_work.status != 0 ? 0 : -ENOENT;
}

__attribute__((noinline)) int rv32fs_rename(int id, const char *name)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int rc;
    int nlen;
    uint8_t il;
    if (rv32fs_is_dev(id))
        return -ENODEV;
    if (id < RV32FS_FIRST_FILE_ID || id > RV32FS_LAST_FILE_ID)
        return -EINVAL;
    nlen = fs_check_name(name);
    if (nlen < 0)
        return nlen;
    rc = fs_lookup_child(name, nlen);
    if (rc >= 0)
        return rc == id ? 0 : -EEXIST;
    if (rc != -ENOENT)
        return rc;
    if (fs_find_record((uint8_t)id, &w->src_block) == 0)
        return -ENOENT;
    if (fs_inline_len(w->src_block, &il) != RV32FTL_OK)
        return -EIO;
    rc = fs_alloc_block();
    if (rc != RV32FTL_OK)
        return rc;
    w->id = (uint8_t)id;
    w->name = name;
    w->nlen = (uint8_t)nlen;
    w->inline_len = il;
    w->patch = 0;
    w->patch_off = 0;
    w->patch_len = 0;
    rc = fs_emit_record();
    if (rc != RV32FTL_OK)
        return rc;
    rc = fs_erase_block(fs_media(), w->src_block);
    if (rc != RV32FTL_OK)
        return -EIO;
    return 0;
}

__attribute__((noinline)) int rv32fs_read(int id, int pos, char *buf, int len)
{
    uint8_t il;
    uint32_t src;
    int i;
    if (rv32fs_is_dev(id) || id < RV32FS_FIRST_FILE_ID || id > RV32FS_LAST_FILE_ID ||
            pos < 0 || len < 0 || buf == 0)
        return -EINVAL;
    if (fs_find_record((uint8_t)id, &src) == 0)
        return -ENOENT;
    if (fs_inline_len(src, &il) != RV32FTL_OK)
        return -EIO;
    if (pos >= il)
        return 0;
    if (len > il - pos)
        len = il - pos;
    for (i = 0; i < len; i++)
    {
        uint8_t b;
        if (fs_read_byte(src, (uint16_t)(RV32FS_BODY_OFFSET + 10u + pos + i), &b) != RV32FTL_OK)
            return -EIO;
        buf[i] = (char)b;
    }
    return len;
}

__attribute__((noinline)) int rv32fs_readdir(int dir_inum, int index, char *name, int name_len, int *is_dir)
{
    uint32_t i;
    uint32_t n = fs_rec_count(fs_media());
    int count = 0;
    if (name == 0 || name_len <= 0 || index < 0)
        return -EINVAL;
    if (is_dir != 0)
        *is_dir = 0;
    if (dir_inum == RV32FS_DEV_DIR)
    {
        for (i = 0; i < RV32FS_DEV_COUNT; i++)
        {
            if (!hal_gpio_valid((int)i))
                continue;
            if (count == index)
            {
                rv32fs_dev_name(RV32FS_DEV_BASE + (int)i, name, name_len);
                return 1;
            }
            count++;
        }
        for (i = 0; i < 5u; i++)
        {
            if (count == index)
            {
                str_cat(name, 0, name_len, fs_tty_names[i]);
                return 1;
            }
            count++;
        }
        return 0;
    }
    if (dir_inum != RV32FS_ROOT_INUM)
        return -EINVAL;
    if (count == index)
    {
        str_cat(name, 0, name_len, "dev");
        if (is_dir != 0)
            *is_dir = 1;
        return 1;
    }
    count++;
    for (i = 0; i < n; i++)
    {
        int j;
        if (fs_read_valid(i) != 1)
            continue;
        if (count == index)
        {
            int pos = 0;
            for (j = 0; j < 7; j++)
            {
                uint8_t b;
                if (fs_read_byte(i, (uint16_t)(RV32FS_BODY_OFFSET + 2u + j), &b) != RV32FTL_OK)
                    return -EIO;
                if (b == 0)
                    break;
                if (pos < name_len - 1)
                    name[pos++] = (char)b;
            }
            name[pos] = 0;
            return 1;
        }
        count++;
    }
    return 0;
}

__attribute__((noinline)) void rv32fs_dir_name(int inum, char *buf, int buf_len)
{
    if (inum == RV32FS_DEV_DIR)
        str_cat(buf, 0, buf_len, "/dev/");
    else
        str_cat(buf, 0, buf_len, "/");
}

int rv32fs_size(int id)
{
    uint32_t b;
    uint8_t il;
    if (rv32fs_is_dev(id))
        return -ENODEV;
    if (id < RV32FS_FIRST_FILE_ID || id > RV32FS_LAST_FILE_ID)
        return -EINVAL;
    if (fs_find_record((uint8_t)id, &b) == 0)
        return -ENOENT;
    if (fs_inline_len(b, &il) != RV32FTL_OK)
        return -EIO;
    return (int)il;
}

int rv32fs_lseek(int id, uint16_t offset)
{
    if (rv32fs_is_dev(id))
        return -ENODEV;
    if (id < RV32FS_FIRST_FILE_ID || id > RV32FS_LAST_FILE_ID)
        return -EINVAL;
    if (offset > RV32FS_MAX_FILE_BYTES)
        return -EINVAL;
    return 0;
}

__attribute__((noinline)) int rv32fs_init(void)
{
    return fs_ftl_init(fs_media()) == RV32FTL_OK ? 0 : -EIO;
}
