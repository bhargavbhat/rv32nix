#include "rv32nix.h"
#include "rv32fs.h"
#include "rv32ftl.h"
#include "hal.h"

enum
{
    FS_KIND_SUPER = 1,
    FS_KIND_INODE = 2,
    FS_KIND_DATA = 3,
    FS_COMMIT = 0xA5,
    FS_DIR_BIT = 0x40,
    FS_SEL_EMPTY = -1,
    FS_SEL_NAME = -2
};

static uint16_t fs_key(uint8_t kind,
        uint8_t id, uint8_t idx)
{
    return (uint16_t)(((uint16_t)kind << 14) | ((uint16_t)id << 8) | idx);
}

static __attribute__((always_inline)) inline int fs_sel_inode(int inode)
{
    return -3 - inode;
}

static const char *const fs_mount_names[4] =
{
    "dev", "home", "etc", "sd0"
};

static const char fs_dev_tail[] =
    "ttyS0\0ttyS1\0stdin\0stdout\0stderr";

__attribute__((noinline)) static int fs_mount_root(int mount)
{
    return mount == RV32FS_MOUNT_ETC ? RV32FS_ETC_ROOT_INUM :
           RV32FS_ROOT_INUM;
}

static const struct rv32ftl_media *fs_media(void)
{
    return kctx.fs_work.mount == RV32FS_MOUNT_SD0 ? &rv32sd_media : &rv32fs_media;
}

static void fs_dev_name(int i, char *out)
{
    const char *s = fs_dev_tail;
    char *p = out;
    if (i < RV32FS_DEV_COUNT)
    {
        *p++ = 'g';
        *p++ = 'p';
        *p++ = 'i';
        *p++ = 'o';
        if (i >= 10)
        {
            *p++ = '1';
            i -= 10;
        }
        *p++ = (char)('0' + i);
        *p = '\0';
        return;
    }
    i -= RV32FS_DEV_COUNT;
    while (i-- > 0)
    {
        while (*s++ != '\0')
        {
        }
    }
    while ((*p++ = *s++) != '\0')
    {
    }
}

int rv32fs_node_mount(int node)
{
    return node >> RV32FS_MOUNT_SHIFT;
}

int rv32fs_node_local(int node)
{
    return node & RV32FS_MOUNT_LOCAL_MASK;
}

int rv32fs_make_node(int mount, int local)
{
    return (mount << RV32FS_MOUNT_SHIFT) |
           (local & RV32FS_MOUNT_LOCAL_MASK);
}

int rv32fs_is_dev(int node)
{
    return (unsigned int)(node - RV32FS_DEV_BASE) <
           (unsigned int)RV32FS_DEV_NAMES;
}

int rv32fs_dev_pin(int node)
{
    int i = node - RV32FS_DEV_BASE;
    if (i < RV32FS_DEV_COUNT)
        return i;
    return i == 17 ? 17 : 16;
}

static int fs_active(int mount)
{
    if (mount < 0 || mount >= CFG_MAX_MOUNTS)
        return 0;
    return (int)((kctx.fs_mounted >> (unsigned int)mount) & 1u);
}

static int fs_media_mount(int mount)
{
    return (unsigned int)(mount - 1) < 3u;
}

static int fs_enter(int mount, int err)
{
    if (fs_media_mount(mount) == 0)
        return err;
    if (fs_active(mount) == 0)
        return -ENODEV;
    kctx.fs_work.mount = (uint8_t)mount;
    return 0;
}

static int fs_rd16(uint32_t off, uint16_t *v)
{
    const struct rv32ftl_media *m = fs_media();
    if (off > m->volume_bytes - 2u)
        return RV32FTL_ERR_RANGE;
    return m->read16(m->context, off, v);
}

static __attribute__((noinline, noipa)) int fs_prog16(uint32_t off, uint16_t v)
{
    const struct rv32ftl_media *m = fs_media();
    if ((off & 1u) != 0 || off > m->volume_bytes - 2u)
        return RV32FTL_ERR_RANGE;
    return m->program16(m->context, off, v);
}

static int fs_erase(uint32_t page)
{
    const struct rv32ftl_media *m = fs_media();
    if (m->erase_block == 0)
        return 0;
    if (page >= (m->volume_bytes >> 6))
        return RV32FTL_ERR_RANGE;
    return m->erase_block(m->context, page);
}

static int fs_page(uint16_t page)
{
    struct rv32fs_work *w = &kctx.fs_work;
    const struct rv32ftl_media *m = fs_media();
    uint32_t np = m->volume_bytes >> 6;
    uint16_t h[4];
    uint16_t v;
    uint32_t base;
    uint8_t i;
    if ((uint32_t)page >= np)
        return 0;
    base = (uint32_t)page << 6;
    for (i = 0; i < 4; i++)
        if (m->read16(m->context, base + (uint32_t)i * 2u, &h[i]) != 0)
            return 0;
    if ((uint16_t)(h[0] & h[1] & h[2] & h[3]) == 0xFFFFu)
    {
        for (i = 8; i < RV32FS_RECORD_BYTES; i += 2)
            if (m->read16(m->context, base + i, &v) != 0 || v != 0xFFFFu)
                return 0;
        return 2;
    }
    v = (uint16_t)(h[0] & 0xFF00u);
    if ((uint8_t)h[0] != FS_COMMIT || h[3] != 0xFFFFu ||
            (int)h[1] >= (int)np ||
            (v != 0x4000u && v < 0x8000u) ||
            (h[1] != 0 && v < 0xC000u))
        return 0;
    w->key = (uint16_t)(v | (uint8_t)h[1]);
    w->seq = h[2];
    return 1;
}

static int fs_scan(uint16_t key)
{
    struct rv32fs_work *w = &kctx.fs_work;
    uint16_t best = 0;
    int bp = -1;
    int pages = (int)(fs_media()->volume_bytes >> 6);
    int i;
    for (i = 0; i < pages; i++)
    {
        if (fs_page((uint16_t)i) == 1 && w->key == key &&
                (bp < 0 || w->seq > best))
        {
            best = w->seq;
            bp = i;
        }
    }
    w->key = key;
    if (bp < 0)
        return 0;
    w->seq = best;
    w->phys = (uint16_t)bp;
    return 1;
}

static int fs_rd(uint32_t off, void *buf, uint32_t len)
{
    uint8_t *p = (uint8_t *)buf;
    uint32_t end = off + len;
    if (end > RV32FS_PAYLOAD_BYTES)
        return -EIO;
    while (off < end)
    {
        uint16_t v;
        if (fs_rd16(((uint32_t)kctx.fs_work.phys << 6) + RV32FS_HDR_BYTES +
                    (off & 0xFEu), &v) != 0)
            return -EIO;
        *p++ = (uint8_t)((off & 1u) != 0 ? (v >> 8) : (v & 0xFFu));
        off++;
    }
    return 0;
}

static int fs_emit(uint16_t oldpage, uint16_t patch, const uint8_t *src)
{
    struct rv32fs_work *w = &kctx.fs_work;
    uint16_t key = w->key;
    int pages = (int)(fs_media()->volume_bytes >> 6);
    int which = (int)(w->mount == RV32FS_MOUNT_SD0);
    int i;
    uint32_t base;
    uint16_t seq;
    for (i = 0; i < pages; i++)
    {
        uint8_t page = kctx.fs_cursor[which];
        int st;
        kctx.fs_cursor[which] = (uint8_t)((page + 1) & (pages - 1));
        st = fs_page(page);
        if (st != 1)
        {
            if (st == 0 && fs_erase(page) != 0)
                return -EIO;
            w->phys = page;
            break;
        }
    }
    if (i == pages)
        return -ENOSPC;
    seq = (uint16_t)(kctx.fs_seq[which] + 1u);
    kctx.fs_seq[which] = seq;
    w->seq = seq;
    base = (uint32_t)w->phys << 6;
    if (fs_prog16(base + 2u, (uint16_t)(uint8_t)key) != 0 ||
            fs_prog16(base + 4u, seq) != 0)
        return -EIO;
    for (i = 0; i < RV32FS_PAYLOAD_BYTES; i += 2)
    {
        uint16_t word = 0;
        uint32_t rel = (uint32_t)i - (uint32_t)(patch & 0xFFu);
        uint32_t plen = (uint32_t)(patch >> 8);
        if (oldpage != 0xFFFFu &&
                fs_rd16(((uint32_t)oldpage << 6) + RV32FS_HDR_BYTES +
                        (uint32_t)i, &word) != 0)
            return -EIO;
        if (rel < plen)
            word = (uint16_t)((word & 0xFF00u) | src[rel]);
        if (rel + 1u < plen)
            word = (uint16_t)((word & 0x00FFu) | ((uint16_t)src[rel + 1u] << 8));
        if (fs_prog16(base + RV32FS_HDR_BYTES + (uint32_t)i, word) != 0)
            return -EIO;
    }
    if (fs_prog16(base, (uint16_t)((key & 0xFF00u) | FS_COMMIT)) != 0)
        return -EIO;
    (void)fs_erase(oldpage);
    return 0;
}

static int fs_load_inode(uint8_t id)
{
    struct rv32fs_work *w = &kctx.fs_work;
    if (fs_scan(fs_key(FS_KIND_INODE, id, 0)) == 0)
        return -ENOENT;
    uint8_t type;
    if (fs_rd(0, &w->u.inode, 6) != 0)
        return -EIO;
    type = w->u.inode.type;
    if ((unsigned int)(w->u.inode.parent - RV32FS_ROOT_INUM) >
            (unsigned int)(RV32FS_MAX_INODE - RV32FS_ROOT_INUM) ||
            (unsigned int)(type - RV32FS_INODE_FILE) >
            (unsigned int)(RV32FS_INODE_DIR - RV32FS_INODE_FILE) ||
            w->u.inode.blocks != 0 || w->u.inode.spare != 0 ||
            w->u.inode.size >
            (uint16_t)((RV32FS_INODE_DIR - type) << 10))
        return -EIO;
    return 0;
}

static int fs_save_inode(uint8_t id)
{
    struct rv32fs_work *w = &kctx.fs_work;
    uint16_t old = 0xFFFFu;
    if (fs_scan(fs_key(FS_KIND_INODE, id, 0)) != 0)
        old = w->phys;
    w->key = fs_key(FS_KIND_INODE, id, 0);
    return fs_emit(old, (uint16_t)(6u << 8), (const uint8_t *)&w->u.inode);
}

static __attribute__((always_inline)) inline int fs_name_eq(const char *entry, const char *name)
{
    int i;
    for (i = 0; i < 7; i++)
    {
        char c = name[i];
        if (c == '\0' || c == '/')
            return entry[i] == '\0';
        if (entry[i] != c)
            return 0;
    }
    return 1;
}

static __attribute__((always_inline)) inline void fs_entry_fill(const char *name, uint8_t meta)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int i;
    int ended = name == 0;
    for (i = 0; i < 7; i++)
    {
        char c = 0;
        if (ended == 0)
        {
            c = name[i];
            if (c == '\0' || c == '/')
            {
                c = 0;
                ended = 1;
            }
        }
        w->u.entry.name[i] = c;
    }
    w->u.entry.meta = meta;
}

static int fs_dir_find(uint8_t dir, const char *name, int sel)
{
    struct rv32fs_work *w = &kctx.fs_work;
    w->key = fs_key(FS_KIND_DATA, dir, 0);
    for (;;)
    {
        uint8_t meta;
        if (fs_scan(w->key) == 0)
        {
            if (sel == FS_SEL_EMPTY)
            {
                w->phys = 0xFFFFu;
                w->len = 0;
            }
            return 0;
        }
        for (w->len = 0; w->len < RV32FS_PAYLOAD_BYTES;
                w->len = (uint8_t)(w->len + RV32FS_DIRENT_BYTES))
        {
            if (fs_rd(w->len, &w->u.entry, RV32FS_DIRENT_BYTES) != 0)
                return -EIO;
            meta = w->u.entry.meta;
            if (meta != 0 && ((meta & 0x80u) != 0 || (meta & 0x3Fu) == 0))
                return -EIO;
            if (meta == 0)
            {
                if (sel == FS_SEL_EMPTY)
                    return 1;
                continue;
            }
            if (sel == FS_SEL_EMPTY)
                continue;
            if (sel == FS_SEL_NAME)
            {
                if (fs_name_eq(w->u.entry.name, name) == 0)
                    continue;
            }
            else if (sel >= 0)
            {
                if (sel != 0)
                {
                    sel--;
                    continue;
                }
            }
            else if ((uint8_t)(meta & 0x3Fu) != (uint8_t)(-3 - sel))
                continue;
            return meta;
        }
        w->key++;
    }
}

static int fs_dir_add(uint8_t dir, const char *name, uint8_t meta)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int rc = fs_dir_find(dir, 0, FS_SEL_EMPTY);
    if (rc < 0)
        return rc;
    fs_entry_fill(name, meta);
    return fs_emit(w->phys,
                   (uint16_t)(w->len | (RV32FS_DIRENT_BYTES << 8)),
                   (const uint8_t *)&w->u.entry);
}

static int fs_dir_remove(uint8_t dir, uint8_t inode)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int rc = fs_dir_find(dir, 0, fs_sel_inode((int)inode));
    uint16_t page;
    uint8_t off;
    if (rc <= 0)
        return rc < 0 ? rc : -ENOENT;
    page = w->phys;
    off = w->len;
    fs_entry_fill(0, 0);
    return fs_emit(page, (uint16_t)(off | (RV32FS_DIRENT_BYTES << 8)),
                   (const uint8_t *)&w->u.entry);
}

static int fs_dir_index(uint8_t dir, int index, char *name, int name_len,
                        struct sys_stat *st)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int rc = fs_dir_find(dir, 0, index);
    if (rc <= 0)
        return rc;
    if (name != 0 && name_len > 0)
        (void)str_cat(name, 0, name_len, w->u.entry.name);
    if (st != 0)
    {
        st->size = 0;
        st->is_dir = (uint8_t)((rc & FS_DIR_BIT) != 0);
        if (st->is_dir == 0)
        {
            if (fs_load_inode((uint8_t)((unsigned int)rc & 0x3Fu)) != 0)
                return -ENOENT;
            st->size = w->u.inode.size;
        }
    }
    return 1;
}

static int fs_span_eq(const char *p, const char *s)
{
    while (*s != '\0')
    {
        if (*p != *s)
            return 0;
        p++;
        s++;
    }
    return *p == '\0' || *p == '/';
}

static __attribute__((always_inline)) inline int fs_mount_index(const char *p)
{
    int m;
    for (m = 1; m < 4; m++)
    {
        if (fs_span_eq(p, fs_mount_names[m]) != 0)
            return m;
    }
    return -1;
}

static int fs_dev_lookup(const char *p, char *buf)
{
    int i;
    for (i = 0; i < RV32FS_DEV_NAMES; i++)
    {
        fs_dev_name(i, buf);
        if (fs_span_eq(p, buf) != 0)
            return RV32FS_DEV_BASE + i;
    }
    return -ENOENT;
}

static int fs_select_node(int node)
{
    int mount = node >> RV32FS_MOUNT_SHIFT;
    int rc;
    if (node == RV32FS_DEV_DIR || rv32fs_is_dev(node) != 0)
        return -EINVAL;
    rc = fs_enter(mount, -EROFS);
    if (rc != 0)
        return rc;
    return node & RV32FS_MOUNT_LOCAL_MASK;
}

static int fs_walk(int cwd_node, const char *path, int want_parent,
                   const char **leaf)
{
    struct rv32fs_work *w = &kctx.fs_work;
    const char *p = path;
    const char *comp;
    int cur;
    if (path == 0 || *p == '\0')
        return -EINVAL;
    if (*p == '/')
    {
        cur = RV32FS_ROOT_NODE;
        p++;
    }
    else
        cur = cwd_node;
    for (;;)
    {
        int rc;
        while (*p == '/')
            p++;
        if (*p == '\0')
            break;
        comp = p;
        while (*p != '\0' && *p != '/')
            p++;
        if (p - comp > 7)
            return -ENAMETOOLONG;
        if (want_parent != 0 && *p == '\0')
        {
            if (fs_span_eq(comp, ".") != 0 ||
                    fs_span_eq(comp, "..") != 0)
                return -EEXIST;
            rc = fs_enter(cur >> RV32FS_MOUNT_SHIFT, -EROFS);
            if (rc == 0)
                *leaf = comp;
            return rc != 0 ? rc : cur;
        }
        if (fs_span_eq(comp, ".") != 0)
            continue;
        if (fs_span_eq(comp, "..") != 0)
        {
            int local;
            if (cur == RV32FS_ROOT_NODE || cur == RV32FS_DEV_DIR)
            {
                cur = RV32FS_ROOT_NODE;
                continue;
            }
            if (rv32fs_is_dev(cur) != 0)
                return -ENOTDIR;
            rc = fs_enter(cur >> RV32FS_MOUNT_SHIFT, -ENOTDIR);
            if (rc != 0)
                return rc;
            local = cur & RV32FS_MOUNT_LOCAL_MASK;
            if (local != fs_mount_root(cur >> RV32FS_MOUNT_SHIFT))
            {
                if (fs_load_inode((uint8_t)local) != 0)
                    return -ENOENT;
                local = w->u.inode.parent;
            }
            cur = (cur & ~RV32FS_MOUNT_LOCAL_MASK) | local;
            continue;
        }
        if (cur == RV32FS_ROOT_NODE)
        {
            if (fs_span_eq(comp, "dev") != 0)
            {
                cur = RV32FS_DEV_DIR;
                continue;
            }
            rc = fs_mount_index(comp);
            if (rc < 0)
                return -ENOENT;
            if (fs_active(rc) == 0)
                return -ENODEV;
            cur = (rc << RV32FS_MOUNT_SHIFT) | fs_mount_root(rc);
            continue;
        }
        if (cur == RV32FS_DEV_DIR)
        {
            rc = fs_dev_lookup(comp, w->u.entry.name);
            if (rc < 0)
                return rc;
            return *p == '\0' ? rc : -ENOTDIR;
        }
        if (rv32fs_is_dev(cur) != 0)
            return -ENOTDIR;
        rc = fs_enter(cur >> RV32FS_MOUNT_SHIFT, -ENOTDIR);
        if (rc != 0)
            return rc;
        rc = fs_dir_find((uint8_t)(cur & RV32FS_MOUNT_LOCAL_MASK),
                         comp, FS_SEL_NAME);
        if (rc <= 0)
            return rc < 0 ? rc : -ENOENT;
        if (*p != '\0' && (rc & FS_DIR_BIT) == 0)
            return -ENOTDIR;
        cur = (cur & ~RV32FS_MOUNT_LOCAL_MASK) | (rc & 0x3F);
        if (*p == '\0')
            return cur;
    }
    return want_parent != 0 ? -EINVAL : cur;
}
static int fs_get_inode(int node)
{
    int local = fs_select_node(node);
    if (local < 0)
        return local;
    if (fs_load_inode((uint8_t)local) != 0)
        return -ENOENT;
    return local;
}

int rv32fs_find(int cwd_node, const char *path, int type)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int id = fs_walk(cwd_node, path, 0, 0);
    int local;
    if (id < 0)
        return id;
    if (id == RV32FS_ROOT_NODE || id == RV32FS_DEV_DIR)
        return type == RV32FS_FILE ? -EINVAL : id;
    if (rv32fs_is_dev(id) != 0)
        return type == RV32FS_DIR ? -EINVAL : id;
    local = fs_get_inode(id);
    if (local < 0)
        return local;
    if ((type == RV32FS_DIR && w->u.inode.type != RV32FS_INODE_DIR) ||
            (type == RV32FS_FILE && w->u.inode.type != RV32FS_INODE_FILE))
        return -EINVAL;
    return id;
}

static int fs_alloc_inode(void)
{
    int id;
    for (id = RV32FS_FIRST_INUM; id <= RV32FS_MAX_INODE; id++)
    {
        if (fs_scan(fs_key(FS_KIND_INODE, (uint8_t)id, 0)) == 0)
            return id;
    }
    return -ENOSPC;
}

static int fs_erase_objects(uint8_t kind, uint8_t id)
{
    struct rv32fs_work *w = &kctx.fs_work;
    uint16_t np = (uint16_t)(fs_media()->volume_bytes >> 6);
    uint16_t page;
    for (page = 0; page < np; page++)
    {
        if ((fs_page(page) & 1) != 0 &&
                (w->key >> 8) == (uint16_t)(((uint16_t)kind << 6) | id) &&
                fs_erase(page) != 0)
            return -EIO;
    }
    return 0;
}

static int fs_free_node(uint8_t local)
{
    int rc = fs_erase_objects(FS_KIND_DATA, local);
    if (rc != 0)
        return rc;
    return fs_erase_objects(FS_KIND_INODE, local);
}

static int fs_make(int cwd_node, const char *path, uint8_t type)
{
    struct rv32fs_work *w = &kctx.fs_work;
    const char *name;
    int walk = fs_walk(cwd_node, path, 1, &name);
    int id;
    int rc;
    if (walk < 0)
        return walk;
    rc = fs_dir_find((uint8_t)(walk & RV32FS_MOUNT_LOCAL_MASK),
                     name, FS_SEL_NAME);
    if (rc < 0)
        return rc;
    if (rc != 0)
        return -EEXIST;
    w->u.inode.size = 0;
    w->u.inode.type = type;
    w->u.inode.parent = (uint8_t)(walk & RV32FS_MOUNT_LOCAL_MASK);
    w->u.inode.blocks = 0;
    w->u.inode.spare = 0;
    id = fs_alloc_inode();
    if (id < 0)
        return id;
    rc = fs_save_inode((uint8_t)id);
    if (rc == 0)
    {
        rc = fs_dir_add((uint8_t)(walk & RV32FS_MOUNT_LOCAL_MASK),
                        name,
                        (uint8_t)(id |
                                  (w->u.inode.type == RV32FS_INODE_DIR ?
                                   FS_DIR_BIT : 0)));
        if (rc != 0)
            (void)fs_erase_objects(FS_KIND_INODE, (uint8_t)id);
    }
    if (rc != 0)
        return rc;
    return ((int)w->mount << RV32FS_MOUNT_SHIFT) | id;
}

int rv32fs_create(int cwd_node, const char *path)
{
    return fs_make(cwd_node, path, RV32FS_INODE_FILE);
}

int rv32fs_mkdir(int cwd_node, const char *path)
{
    return fs_make(cwd_node, path, RV32FS_INODE_DIR);
}

int rv32fs_remove(int node)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int local = fs_get_inode(node);
    uint8_t parent;
    int rc;
    if (local < 0)
        return local;
    if (w->u.inode.type != RV32FS_INODE_FILE)
        return -EISDIR;
    parent = w->u.inode.parent;
    rc = fs_dir_remove(parent, (uint8_t)local);
    if (rc != 0)
        return rc;
    return fs_free_node((uint8_t)local);
}

int rv32fs_rmdir(int cwd_node, const char *path)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int id = fs_walk(cwd_node, path, 0, 0);
    int local;
    uint8_t parent;
    int rc;
    if (id < 0)
        return id;
    if (id == RV32FS_ROOT_NODE || id == RV32FS_DEV_DIR ||
            id == cwd_node || rv32fs_is_dev(id) != 0)
        return -EINVAL;
    local = fs_get_inode(id);
    if (local < 0)
        return local;
    if (local == fs_mount_root(w->mount))
        return -EINVAL;
    if (w->u.inode.type != RV32FS_INODE_DIR)
        return -ENOTDIR;
    parent = w->u.inode.parent;
    rc = fs_dir_find((uint8_t)local, 0, 0);
    if (rc < 0)
        return rc;
    if (rc != 0)
        return -EEXIST;
    rc = fs_dir_remove(parent, (uint8_t)local);
    if (rc != 0)
        return rc;
    return fs_free_node((uint8_t)local);
}

__attribute__((noinline)) int rv32fs_rename_path(int cwd_node, int node, const char *newpath)
{
    struct rv32fs_work *w = &kctx.fs_work;
    const char *name;
    int local = fs_get_inode(node);
    int mount;
    int parent;
    uint8_t old_parent;
    uint8_t src_type;
    int rc;
    if (local < 0)
        return local;
    mount = (int)w->mount;
    if (local == fs_mount_root(mount))
        return -EINVAL;
    old_parent = w->u.inode.parent;
    src_type = w->u.inode.type;
    rc = fs_walk(cwd_node, newpath, 1, &name);
    if (rc < 0)
        return rc;
    parent = rc & RV32FS_MOUNT_LOCAL_MASK;
    if ((int)w->mount != mount)
        return -ENODEV;
    if (src_type == RV32FS_INODE_DIR)
    {
        int p = parent;
        int guard = 64;
        while (p != fs_mount_root(mount) && guard > 0)
        {
            if (p == local)
                return -EINVAL;
            if (fs_load_inode((uint8_t)p) != 0)
                return -EIO;
            p = w->u.inode.parent;
            guard--;
        }
        if (guard <= 0)
            return -EIO;
    }
    rc = fs_dir_find((uint8_t)parent, name, FS_SEL_NAME);
    if (rc < 0)
        return rc;
    if (rc != 0)
    {
        if ((rc & 0x3F) == local && parent == (int)old_parent)
            return 0;
        return -EEXIST;
    }
    if (parent == (int)old_parent)
    {
        rc = fs_dir_find((uint8_t)parent, 0, fs_sel_inode(local));
        if (rc <= 0)
            return rc < 0 ? rc : -ENOENT;
        fs_entry_fill(name, (uint8_t)rc);
        return fs_emit(w->phys,
                       (uint16_t)(w->len | (RV32FS_DIRENT_BYTES << 8)),
                       (const uint8_t *)&w->u.entry);
    }
    rc = fs_dir_add((uint8_t)parent, name,
                    (uint8_t)(local |
                              (src_type == RV32FS_INODE_DIR ? FS_DIR_BIT : 0)));
    if (rc != 0)
        return rc;
    rc = fs_dir_remove(old_parent, (uint8_t)local);
    if (rc != 0)
        return rc;
    if (fs_load_inode((uint8_t)local) != 0)
        return -EIO;
    w->u.inode.parent = (uint8_t)parent;
    return fs_save_inode((uint8_t)local);
}
int rv32fs_truncate(int node)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int local = fs_get_inode(node);
    int rc;
    if (local < 0)
        return local;
    if (w->u.inode.type != RV32FS_INODE_FILE)
        return -EINVAL;
    rc = fs_erase_objects(FS_KIND_DATA, (uint8_t)local);
    if (rc != 0)
        return rc;
    w->u.inode.size = 0;
    w->u.inode.blocks = 0;
    return fs_save_inode((uint8_t)local);
}

int rv32fs_write_at(int node, int pos, const char *buf, int len)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int local = fs_get_inode(node);
    uint32_t start;
    uint32_t end;
    int left = len;
    uint8_t idx = 0;
    uint8_t off;
    int rc;
    if (local < 0)
        return local;
    if (len < 0 || (len > 0 && buf == 0))
        return -EINVAL;
    if (w->u.inode.type != RV32FS_INODE_FILE)
        return -EINVAL;
    start = pos < 0 ? (uint32_t)w->u.inode.size : (uint32_t)pos;
    if (start > RV32FS_MAX_FILE_BYTES ||
            (uint32_t)left > RV32FS_MAX_FILE_BYTES - start)
        return -ENOSPC;
    end = start + (uint32_t)left;
    while (start >= RV32FS_PAYLOAD_BYTES)
    {
        start -= RV32FS_PAYLOAD_BYTES;
        idx++;
    }
    off = (uint8_t)start;
    while (left > 0)
    {
        uint8_t chunk = (uint8_t)(RV32FS_PAYLOAD_BYTES - off);
        uint16_t oldpage = 0xFFFFu;
        if (chunk > (uint8_t)left)
            chunk = (uint8_t)left;
        if (fs_scan(fs_key(FS_KIND_DATA, (uint8_t)local, idx)) != 0)
            oldpage = w->phys;
        rc = fs_emit(oldpage, (uint16_t)(off | ((uint16_t)chunk << 8)),
                     (const uint8_t *)buf);
        if (rc != 0)
            return rc;
        buf += chunk;
        left -= (int)chunk;
        off = (uint8_t)(off + chunk);
        if (off == RV32FS_PAYLOAD_BYTES)
        {
            off = 0;
            idx++;
        }
    }
    if (end > (uint32_t)w->u.inode.size)
    {
        w->u.inode.size = (uint16_t)end;
        rc = fs_save_inode((uint8_t)local);
        if (rc != 0)
            return rc;
    }
    return len;
}

int rv32fs_read(int node, int pos, char *buf, int len)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int local = fs_get_inode(node);
    uint32_t total = 0;
    uint32_t start;
    uint8_t idx = 0;
    uint8_t off;
    uint8_t i;
    if (local < 0)
        return local;
    if (pos < 0 || len < 0 || buf == 0)
        return -EINVAL;
    if (w->u.inode.type != RV32FS_INODE_FILE)
        return -EINVAL;
    if ((uint32_t)pos >= (uint32_t)w->u.inode.size)
        return 0;
    if ((uint32_t)len > (uint32_t)w->u.inode.size - (uint32_t)pos)
        len = (int)((uint32_t)w->u.inode.size - (uint32_t)pos);
    start = (uint32_t)pos;
    while (start >= RV32FS_PAYLOAD_BYTES)
    {
        start -= RV32FS_PAYLOAD_BYTES;
        idx++;
    }
    off = (uint8_t)start;
    while (total < (uint32_t)len)
    {
        uint8_t req = (uint8_t)(RV32FS_PAYLOAD_BYTES - off);
        if (req > (uint8_t)((uint32_t)len - total))
            req = (uint8_t)((uint32_t)len - total);
        if (fs_scan(fs_key(FS_KIND_DATA, (uint8_t)local, idx)) != 0)
        {
            if (fs_rd(off, buf + total, req) != 0)
                return -EIO;
        }
        else
        {
            for (i = 0; i < req; i++)
                buf[total + (uint32_t)i] = '\0';
        }
        total += req;
        off = (uint8_t)(off + req);
        if (off == RV32FS_PAYLOAD_BYTES)
        {
            off = 0;
            idx++;
        }
    }
    return (int)total;
}

int rv32fs_readdir(int dir_node, int index, char *name, int name_len,
                   struct sys_stat *st)
{
    if (name == 0 || name_len <= 0 || index < 0)
        return -EINVAL;
    if (st != 0)
    {
        st->size = 0;
        st->is_dir = 0;
    }
    if (dir_node == RV32FS_ROOT_NODE)
    {
        if ((unsigned int)index >= 4u)
            return 0;
        (void)str_cat(name, 0, name_len, fs_mount_names[index]);
        if (st != 0)
            st->is_dir = 1;
        return 1;
    }
    if (dir_node == RV32FS_DEV_DIR)
    {
        int i;
        int count = 0;
        for (i = 0; i < RV32FS_DEV_NAMES; i++)
        {
            if (i < RV32FS_DEV_COUNT && hal_gpio_valid(i) == 0)
                continue;
            if (count++ == index)
            {
                fs_dev_name(i, kctx.fs_work.u.entry.name);
                (void)str_cat(name, 0, name_len,
                              kctx.fs_work.u.entry.name);
                return 1;
            }
        }
        return 0;
    }
    if (rv32fs_is_dev(dir_node) != 0)
        return -EINVAL;
    {
        int mount = dir_node >> RV32FS_MOUNT_SHIFT;
        int rc = fs_enter(mount, -EINVAL);
        if (rc != 0)
            return rc;
        return fs_dir_index((uint8_t)(dir_node & RV32FS_MOUNT_LOCAL_MASK),
                            index, name, name_len, st);
    }
}

static int fs_prepend(char *buf, int start, const char *s)
{
    int n = 0;
    int i;
    while (n < 7 && s[n] != '\0')
        n++;
    if (start <= n)
        return -1;
    start -= n + 1;
    buf[start] = '/';
    for (i = 0; i < n; i++)
        buf[start + 1 + i] = s[i];
    return start;
}

int rv32fs_getcwd(int cwd_node, char *buf, int len)
{
    struct rv32fs_work *w = &kctx.fs_work;
    int start;
    int cur;
    int mount;
    int rc;
    if (buf == 0 || len <= 0)
        return -EINVAL;
    buf[0] = '\0';
    if (cwd_node == RV32FS_ROOT_NODE)
    {
        if (len < 2)
            return -ENAMETOOLONG;
        buf[0] = '/';
        buf[1] = '\0';
        return 0;
    }
    if (cwd_node == RV32FS_DEV_DIR)
    {
        if (len < 6)
            return -ENAMETOOLONG;
        (void)str_cat(buf, 0, len, "/dev/");
        return 0;
    }
    if (rv32fs_is_dev(cwd_node) != 0)
        return -EINVAL;
    mount = cwd_node >> RV32FS_MOUNT_SHIFT;
    rc = fs_enter(mount, -EINVAL);
    if (rc != 0)
        return rc;
    start = len - 1;
    buf[start] = '\0';
    cur = cwd_node & RV32FS_MOUNT_LOCAL_MASK;
    while (cur != fs_mount_root(mount))
    {
        uint8_t parent;
        if (fs_load_inode((uint8_t)cur) != 0)
            return -ENOENT;
        parent = w->u.inode.parent;
        rc = fs_dir_find(parent, 0, fs_sel_inode(cur));
        if (rc <= 0)
            return -ENOENT;
        start = fs_prepend(buf, start, w->u.entry.name);
        if (start < 0)
            return -ENAMETOOLONG;
        cur = parent;
    }
    start = fs_prepend(buf, start, fs_mount_names[mount]);
    if (start < 0)
        return -ENAMETOOLONG;
    {
        int i;
        for (i = 0; start + i < len; i++)
            buf[i] = buf[start + i];
    }
    return 0;
}

int rv32fs_size(int node)
{
    int local = fs_get_inode(node);
    if (local < 0)
        return local;
    return (int)kctx.fs_work.u.inode.size;
}

int rv32fs_stat_path(int cwd_node, const char *path, struct sys_stat *st)
{
    int id;
    if (st == 0 || path == 0)
        return -EINVAL;
    id = rv32fs_find(cwd_node, path, RV32FS_ANY);
    if (id < 0)
        return id;
    st->size = 0;
    st->is_dir = 0;
    if (id == RV32FS_ROOT_NODE || id == RV32FS_DEV_DIR)
        st->is_dir = 1;
    else if (rv32fs_is_dev(id) == 0)
    {
        st->size = kctx.fs_work.u.inode.size;
        st->is_dir = kctx.fs_work.u.inode.type == RV32FS_INODE_DIR ? 1 : 0;
    }
    return 0;
}

static int fs_super_ok(void)
{
    struct rv32fs_work *w = &kctx.fs_work;
    if (fs_rd(0, &w->u.word, 4) != 0)
        return 0;
    return w->u.word == 0x31534656u;
}

static int fs_init_media(int which, int roots)
{
    struct rv32fs_work *w = &kctx.fs_work;
    const struct rv32ftl_media *m;
    int page;
    int np;
    int blank = 1;
    int r;
    w->mount = (uint8_t)(which != 0 ? RV32FS_MOUNT_SD0 : RV32FS_MOUNT_HOME);
    m = fs_media();
    if (m->init != 0 && m->init(m->context) != RV32FTL_OK)
        return -EIO;
    kctx.fs_seq[which] = 0;
    kctx.fs_cursor[which] = 0;
    np = (int)(m->volume_bytes >> 6);
    for (page = 0; page < np; page++)
    {
        int st = fs_page((uint16_t)page);
        if (st == 2)
            continue;
        blank = 0;
        if (st != 1)
            continue;
        if (w->seq >= kctx.fs_seq[which])
        {
            kctx.fs_seq[which] = w->seq;
            kctx.fs_cursor[which] = (uint8_t)page;
        }
    }
    if (fs_scan(0x4000u) != 0)
    {
        if (fs_super_ok() == 0)
            return -EIO;
        for (r = 1; r <= roots; r++)
            if (fs_load_inode((uint8_t)r) != 0 ||
                    w->u.inode.type != RV32FS_INODE_DIR ||
                    w->u.inode.parent != (uint8_t)r)
                return -EIO;
        kctx.fs_cursor[which] = (uint8_t)((kctx.fs_cursor[which] + 1u) &
                                          (uint8_t)(np - 1));
        return 0;
    }
    if (blank == 0)
        return -EIO;
    w->key = 0x4000u;
    w->u.word = 0x31534656u;
    if (fs_emit(0xFFFFu, (uint16_t)(4u << 8),
                (const uint8_t *)&w->u.word) != 0)
        return -EIO;
    for (r = 1; r <= roots; r++)
    {
        w->u.inode.size = 0;
        w->u.inode.type = RV32FS_INODE_DIR;
        w->u.inode.parent = (uint8_t)r;
        w->u.inode.blocks = 0;
        w->u.inode.spare = 0;
        if (fs_save_inode((uint8_t)r) != 0)
            return -EIO;
    }
    return 0;
}
static int fs_mount_lookup(const char *path)
{
    const char *p = path;
    int len = 0;
    if (path == 0 || path[0] == '\0')
        return -1;
    if (p[0] == '/')
        p++;
    if (p[0] == '\0')
        return RV32FS_MOUNT_ROOT;
    while (p[len] != '\0' && p[len] != '/')
        len++;
    if (p[len] == '/' && p[len + 1] != '\0')
        return -1;
    if (fs_span_eq(p, "dev") != 0)
        return RV32FS_MOUNT_DEV;
    return fs_mount_index(p);
}

static void fs_unmount_one(int mount)
{
    int i;
    kctx.fs_mounted = (uint8_t)(kctx.fs_mounted &
                                (uint8_t)~(1u << (unsigned int)mount));
    for (i = 0; i < MAX_PROCS; i++)
    {
        if ((kctx.procs[i].cwd >> RV32FS_MOUNT_SHIFT) == mount)
            kctx.procs[i].cwd = RV32FS_ROOT_NODE;
    }
}


int rv32fs_mount(const char *path)
{
    int mount;
    if (path == 0 || path[0] == '\0')
    {
        kctx.fs_mounted = (uint8_t)(kctx.fs_mounted | 0x0Eu);
        return 0;
    }
    mount = fs_mount_lookup(path);
    if (mount < 0)
        return -ENOENT;
    if (mount == RV32FS_MOUNT_ROOT || mount == RV32FS_MOUNT_DEV)
        return 0;
    if (fs_media_mount(mount) == 0)
        return -ENOENT;
    kctx.fs_mounted = (uint8_t)(kctx.fs_mounted |
                                (uint8_t)(1u << (unsigned int)mount));
    return 0;
}

int rv32fs_umount(const char *path)
{
    int mount;
    int m;
    if (path == 0 || path[0] == '\0')
    {
        for (m = RV32FS_MOUNT_HOME; m <= RV32FS_MOUNT_SD0; m++)
            fs_unmount_one(m);
        return 0;
    }
    mount = fs_mount_lookup(path);
    if (mount < 0)
        return -ENOENT;
    if (mount == RV32FS_MOUNT_ROOT || mount == RV32FS_MOUNT_DEV)
        return -EBUSY;
    if (fs_media_mount(mount) == 0)
        return -ENOENT;
    fs_unmount_one(mount);
    return 0;
}

__attribute__((noinline))
int rv32fs_geom_chk(const struct rv32ftl_media *media)
{
    if (media == 0)
        return -EINVAL;
    if (media->read16 == 0 || media->program16 == 0 ||
            media->record_size != RV32FS_RECORD_BYTES ||
            media->program_unit != 2u ||
            media->record_shift != 6u ||
            media->erased_byte != 0xFFu ||
            (uint32_t)(media->rww - RV32FTL_RWW_SAFE) > 1u)
        return -EINVAL;
    if (media->volume_bytes < 128u || media->volume_bytes > 8192u ||
            (media->volume_bytes & (media->volume_bytes - 1u)) != 0)
        return -EINVAL;
    return 0;
}

int rv32fs_init(void)
{
    if (rv32fs_geom_chk(&rv32fs_media) != 0 ||
            rv32fs_geom_chk(&rv32sd_media) != 0)
        return -EIO;
    if (fs_init_media(0, 2) != 0)
        return -EIO;
    if (fs_init_media(1, 1) != 0)
        return -EIO;
    kctx.fs_mounted = (uint8_t)((1u << RV32FS_MOUNT_ROOT) | 0x0Eu);
    return 0;
}
