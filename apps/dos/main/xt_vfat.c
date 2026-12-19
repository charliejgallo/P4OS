/*
 * P4OS - DOS: a folder of the card as a hard disk.
 *
 * The PC sees a disk with a FAT16 partition whose files are the folder's:
 * the directories, the FAT and the boot sector are made up in memory when
 * the disk is opened, every file and directory in a run of clusters of
 * its own, and the clusters of a file read straight from the file on the
 * card. Names that are not 8.3 get a short alias (LONGNA~1.TXT); the files
 * whose names start with a dot (macOS's ._ and .DS_Store) are left out.
 *
 * What DOS writes goes into an overlay in memory (sector by sector), and
 * is taken back to the card after a pause in the writing, when the
 * machine stops and when the app goes away (xt_vfat_sync): the FAT and
 * the directories as DOS left them are read, and each file that changed
 * is written whole to the folder, renamed or deleted there. The files it
 * did not touch are not written. After a sync the sectors of the files
 * written leave the overlay: the card has them now.
 *
 * Layout: 64 heads, 32 sectors a track (a megabyte a cylinder), the
 * partition from sector 32, 512 root entries, clusters as small as fit in
 * FAT16 for the size asked.
 */
#include "xt.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define PART_LBA     32
#define HEADS        64
#define SPT          32
#define ROOT_ENTS    512
#define RESERVED     1
#define MAX_NODES    20000
#define OVL_MAX      (24u * 2048u)      /* 24 MB of written sectors */
#define NAME_MAX_    300


typedef struct {
    uint32_t parent;                    /* node index, or UINT32_MAX for the root */
    uint32_t first, ncl;                /* clusters                               */
    uint32_t size;
    uint32_t name;                      /* offset of the host name in the pool    */
    uint8_t  n83[11];
    uint8_t  dir;
    uint8_t  gone;
    uint16_t date, time;
    uint8_t *ents;                      /* a directory's entries (32 bytes each)  */
    uint32_t nents;
} node_t;

typedef struct {
    uint32_t sec;                       /* partition sector + 1 (0: empty slot)   */
    uint32_t blk;                       /* index of its 512 bytes                 */
} ovl_slot_t;

struct xt_vfat {
    char      root[320];
    uint32_t  part_sectors, total;
    uint32_t  spc, fat_secs, root_secs, data_start, ncl;
    uint16_t *fat;
    uint32_t *cl_node;                  /* the node owning each cluster, or UINT32_MAX */
    uint8_t  *rootdir;                  /* ROOT_ENTS * 32                          */
    uint8_t  *dirty;                    /* a bit a cluster written since the sync  */
    node_t   *nodes;
    uint32_t  nnodes, cap_nodes;
    char     *pool;
    uint32_t  pool_n, pool_cap;
    uint32_t  serial;
    /* the overlay */
    ovl_slot_t *slots;
    uint32_t  nslots;                   /* a power of two                          */
    uint8_t  *blocks;
    uint32_t  nblocks, cap_blocks;
    uint32_t *free_blk;
    uint32_t  nfree;
    bool      pending;
    uint32_t  last_write;
    bool      full;
    /* an open file to read from, and what was read of it ahead: a run of
     * its sectors from the card at once, not one card read a sector */
    FILE     *rf;
    uint32_t  rf_node;
    uint8_t  *rc;                       /* RC_BYTES, allocated at the first read */
    uint32_t  rc_off, rc_len;           /* the file's bytes in rc               */
};

#define RC_BYTES (32 * 1024)

static void rf_close(struct xt_vfat *f)
{
    if (f->rf) fclose(f->rf);
    f->rf = NULL;
    f->rf_node = UINT32_MAX;
    f->rc_len = 0;
}

/* ---------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------ */

static uint32_t pool_add(struct xt_vfat *f, const char *s)
{
    size_t n = strlen(s) + 1;
    if (f->pool_n + n > f->pool_cap) {
        uint32_t cap = f->pool_cap ? f->pool_cap * 2 : 65536;
        while (cap < f->pool_n + n) cap *= 2;
        char *p = xt_realloc(f->pool, cap);
        if (!p) return 0;
        f->pool = p;
        f->pool_cap = cap;
    }
    uint32_t at = f->pool_n;
    memcpy(f->pool + at, s, n);
    f->pool_n += (uint32_t)n;
    return at;
}

static uint32_t node_new(struct xt_vfat *f)
{
    if (f->nnodes >= MAX_NODES) return UINT32_MAX;
    if (f->nnodes == f->cap_nodes) {
        uint32_t cap = f->cap_nodes ? f->cap_nodes * 2 : 256;
        node_t *n = xt_realloc(f->nodes, cap * sizeof(node_t));
        if (!n) return UINT32_MAX;
        f->nodes = n;
        f->cap_nodes = cap;
    }
    memset(&f->nodes[f->nnodes], 0, sizeof(node_t));
    return f->nnodes++;
}

/* the node's path on the card */
static void node_path(struct xt_vfat *f, uint32_t i, char *out, size_t n)
{
    uint32_t chain[32];
    int k = 0;
    while (i != UINT32_MAX && k < 32) {
        chain[k++] = i;
        i = f->nodes[i].parent;
    }
    snprintf(out, n, "%s", f->root);
    for (int j = k - 1; j >= 0; j--) {
        size_t l = strlen(out);
        snprintf(out + l, n - l, "/%s", f->pool + f->nodes[chain[j]].name);
    }
}

static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

static bool ok83(char c)
{
    if (c >= 'A' && c <= 'Z') return true;
    if (c >= '0' && c <= '9') return true;
    return strchr("!#$%&'()-@^_`{}~", c) != NULL && c;
}

/* an 8.3 name for 'name', not yet used among 'used' (11 bytes each) */
static void make83(const char *name, uint8_t out[11], const uint8_t *used, int nused)
{
    const char *dot = strrchr(name, '.');
    if (dot == name) dot = NULL;
    char base[64] = "", ext[8] = "";
    bool lossy = false;
    int bl = 0, el = 0;
    for (const char *p = name; *p && p != dot; p++) {
        char c = up(*p);
        if (c == ' ' || c == '.') {
            lossy = true;
            continue;
        }
        if (!ok83(c)) {
            c = '_';
            lossy = true;
        }
        if (bl < 63) base[bl++] = c;
    }
    base[bl] = 0;
    if (dot) {
        for (const char *p = dot + 1; *p; p++) {
            char c = up(*p);
            if (!ok83(c)) {
                c = '_';
                lossy = true;
            }
            if (el < 3) ext[el++] = c;
            else lossy = true;
        }
        ext[el] = 0;
    }
    if (bl > 8) lossy = true;
    if (!bl) {
        strcpy(base, "_");
        bl = 1;
        lossy = true;
    }
    memset(out, ' ', 11);
    memcpy(out + 8, ext, (size_t)el);
    for (int t = 0; t < 10000; t++) {
        memset(out, ' ', 8);
        if (!lossy && t == 0) {
            memcpy(out, base, (size_t)(bl > 8 ? 8 : bl));
        } else {
            char tail[8];
            snprintf(tail, sizeof tail, "~%d", t + 1);
            int tl = (int)strlen(tail);
            int keep = 8 - tl;
            if (keep > bl) keep = bl;
            memcpy(out, base, (size_t)keep);
            memcpy(out + keep, tail, (size_t)tl);
        }
        bool clash = false;
        for (int i = 0; i < nused; i++)
            if (!memcmp(used + i * 11, out, 11)) {
                clash = true;
                break;
            }
        if (!clash) return;
        if (t == 0 && !lossy) lossy = true;
    }
}

static void fat_date(time_t t, uint16_t *date, uint16_t *tm_)
{
    struct tm tm;
    localtime_r(&t, &tm);
    int y = tm.tm_year + 1900;
    if (y < 1980) y = 1980;
    *date = (uint16_t)(((y - 1980) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday);
    *tm_ = (uint16_t)((tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2));
}

static void put_ent(uint8_t *e, const uint8_t n83[11], uint8_t attr, uint16_t date, uint16_t tm_, uint32_t cl,
                    uint32_t size)
{
    memset(e, 0, 32);
    memcpy(e, n83, 11);
    e[11] = attr;
    e[22] = (uint8_t)tm_;
    e[23] = (uint8_t)(tm_ >> 8);
    e[24] = (uint8_t)date;
    e[25] = (uint8_t)(date >> 8);
    e[26] = (uint8_t)cl;
    e[27] = (uint8_t)(cl >> 8);
    e[28] = (uint8_t)size;
    e[29] = (uint8_t)(size >> 8);
    e[30] = (uint8_t)(size >> 16);
    e[31] = (uint8_t)(size >> 24);
}

/* ---------------------------------------------------------------------------
 * Building the disk from the folder
 * ------------------------------------------------------------------------ */

typedef struct {
    struct xt_vfat *f;
    uint32_t next_cl;
} build_t;

static uint32_t clusters_for(const struct xt_vfat *f, uint32_t bytes)
{
    uint32_t cb = f->spc * 512;
    return (bytes + cb - 1) / cb;
}

static bool alloc_chain(build_t *b, uint32_t node, uint32_t n)
{
    struct xt_vfat *f = b->f;
    if (!n) return true;
    if (b->next_cl + n > f->ncl + 2) return false;
    uint32_t c0 = b->next_cl;
    for (uint32_t i = 0; i < n; i++) {
        f->fat[c0 + i] = i + 1 < n ? (uint16_t)(c0 + i + 1) : 0xFFFF;
        f->cl_node[c0 + i] = node;
    }
    f->nodes[node].first = c0;
    f->nodes[node].ncl = n;
    b->next_cl += n;
    return true;
}

static void scan_dir(build_t *b, uint32_t dnode, const char *path, int depth)
{
    struct xt_vfat *f = b->f;
    DIR *d = opendir(path);
    if (!d) return;
    /* the entries: first the names, then their nodes */
    uint32_t first_child = f->nnodes;
    uint8_t *used = NULL;
    int nused = 0, capu = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char p[NAME_MAX_ + 64];
        int pl = snprintf(p, sizeof p, "%s/%s", path, de->d_name);
        if (pl >= (int)sizeof p - 1) continue;
        struct stat st;
        if (stat(p, &st) != 0) continue;
        bool isdir = S_ISDIR(st.st_mode);
        if (!isdir && !S_ISREG(st.st_mode)) continue;
        if (dnode == UINT32_MAX && nused >= ROOT_ENTS - 2) break;
        uint32_t ni = node_new(f);
        if (ni == UINT32_MAX) break;
        node_t *n = &f->nodes[ni];
        n->parent = dnode;
        n->dir = isdir;
        n->size = isdir ? 0 : (uint32_t)st.st_size;
        n->name = pool_add(f, de->d_name);
        fat_date(st.st_mtime, &n->date, &n->time);
        if (nused == capu) {
            capu = capu ? capu * 2 : 64;
            uint8_t *u = xt_realloc(used, (size_t)capu * 11);
            if (!u) break;
            used = u;
        }
        make83(de->d_name, n->n83, used, nused);
        memcpy(used + nused * 11, n->n83, 11);
        nused++;
    }
    closedir(d);
    free(used);
    uint32_t last_child = f->nnodes;

    /* this directory's entries */
    uint32_t nents = (dnode == UINT32_MAX ? 1 : 2) + (last_child - first_child);
    uint8_t *ents;
    if (dnode == UINT32_MAX) {
        ents = f->rootdir;
    } else {
        uint32_t ncl = clusters_for(f, nents * 32);
        if (!ncl) ncl = 1;
        ents = xt_alloc(ncl * f->spc * 512);
        if (!ents) return;
        memset(ents, 0, ncl * f->spc * 512);
        if (!alloc_chain(b, dnode, ncl)) {
            free(ents);
            return;
        }
        f->nodes[dnode].ents = ents;
        f->nodes[dnode].nents = ncl * f->spc * 16;
    }
    uint32_t e = 0;
    if (dnode == UINT32_MAX) {
        static const uint8_t LABEL[11] = { 'P', '4', 'O', 'S', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
        put_ent(ents, LABEL, 0x08, 0, 0, 0, 0);
        e = 1;
    } else {
        node_t *dn = &f->nodes[dnode];
        static const uint8_t DOT[11] = { '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
        static const uint8_t DOTDOT[11] = { '.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' };
        put_ent(ents, DOT, 0x10, dn->date, dn->time, dn->first, 0);
        uint32_t pc = dn->parent == UINT32_MAX ? 0 : f->nodes[dn->parent].first;
        put_ent(ents + 32, DOTDOT, 0x10, dn->date, dn->time, pc, 0);
        e = 2;
    }
    /* files get their clusters; directories theirs when their turn comes */
    for (uint32_t i = first_child; i < last_child; i++) {
        node_t *n = &f->nodes[i];
        if (!n->dir) {
            uint32_t ncl = clusters_for(f, n->size);
            if (!alloc_chain(b, i, ncl)) {
                n->gone = 1;
                f->full = true;
                continue;
            }
        }
    }
    for (uint32_t i = first_child; i < last_child; i++) {
        node_t *n = &f->nodes[i];
        if (n->dir && depth < 24) {
            char p[NAME_MAX_ + 64];
            snprintf(p, sizeof p, "%s/%s", path, f->pool + n->name);
            scan_dir(b, i, p, depth + 1);
            n = &f->nodes[i];
        }
        if (n->gone) continue;
        put_ent(ents + e * 32, n->n83, n->dir ? 0x10 : 0x20, n->date, n->time, n->first, n->dir ? 0 : n->size);
        e++;
    }
}

struct xt_vfat *xt_vfat_open(const char *dir, uint32_t mb)
{
    struct xt_vfat *f = xt_alloc(sizeof *f);
    if (!f) return NULL;
    memset(f, 0, sizeof *f);
    snprintf(f->root, sizeof f->root, "%s", dir);
    if (mb < 32) mb = 32;
    if (mb > 1000) mb = 1000;
    f->part_sectors = mb * 2048;
    f->spc = 1;
    while (f->part_sectors / f->spc > 65000) f->spc *= 2;
    f->root_secs = ROOT_ENTS * 32 / 512;
    uint32_t ncl = f->part_sectors / f->spc;
    f->fat_secs = ((ncl + 2) * 2 + 511) / 512;
    f->data_start = RESERVED + 2 * f->fat_secs + f->root_secs;
    f->ncl = (f->part_sectors - f->data_start) / f->spc;
    if (f->ncl > 65524) f->ncl = 65524;
    f->total = PART_LBA + f->part_sectors;
    f->serial = (uint32_t)time(NULL);

    f->fat = xt_alloc((f->ncl + 2) * 2);
    f->cl_node = xt_alloc((f->ncl + 2) * 4);
    f->rootdir = xt_alloc(ROOT_ENTS * 32);
    f->dirty = xt_alloc((f->ncl + 2 + 7) / 8);
    f->nslots = 1 << 16;
    f->slots = xt_alloc(f->nslots * sizeof(ovl_slot_t));
    if (!f->fat || !f->cl_node || !f->rootdir || !f->dirty || !f->slots) {
        xt_vfat_close(f);
        return NULL;
    }
    memset(f->fat, 0, (f->ncl + 2) * 2);
    memset(f->cl_node, 0xFF, (f->ncl + 2) * 4);
    memset(f->rootdir, 0, ROOT_ENTS * 32);
    memset(f->dirty, 0, (f->ncl + 2 + 7) / 8);
    memset(f->slots, 0, f->nslots * sizeof(ovl_slot_t));
    f->fat[0] = 0xFFF8;
    f->fat[1] = 0xFFFF;
    build_t b = { f, 2 };
    scan_dir(&b, UINT32_MAX, dir, 0);
    f->rf_node = UINT32_MAX;
    return f;
}

void xt_vfat_close(struct xt_vfat *f)
{
    if (!f) return;
    rf_close(f);
    free(f->rc);
    for (uint32_t i = 0; i < f->nnodes; i++) free(f->nodes[i].ents);
    free(f->nodes);
    free(f->pool);
    free(f->fat);
    free(f->cl_node);
    free(f->rootdir);
    free(f->dirty);
    free(f->slots);
    free(f->blocks);
    free(f->free_blk);
    free(f);
}

uint32_t xt_vfat_sectors(const struct xt_vfat *f) { return f->total; }
bool xt_vfat_pending(const struct xt_vfat *f) { return f->pending; }
uint32_t xt_vfat_last_write(const struct xt_vfat *f) { return f->last_write; }

/* ---------------------------------------------------------------------------
 * The overlay
 * ------------------------------------------------------------------------ */

static ovl_slot_t *ovl_find(struct xt_vfat *f, uint32_t sec, bool add)
{
    uint32_t key = sec + 1;
    uint32_t h = (key * 2654435761u) & (f->nslots - 1);
    for (uint32_t i = 0; i < f->nslots; i++) {
        ovl_slot_t *s = &f->slots[(h + i) & (f->nslots - 1)];
        if (s->sec == key) return s;
        if (s->sec == 0) {
            if (!add) return NULL;
            s->sec = key;
            s->blk = UINT32_MAX;
            return s;
        }
    }
    return NULL;
}

static uint8_t *ovl_block(struct xt_vfat *f, ovl_slot_t *s)
{
    if (s->blk != UINT32_MAX) return f->blocks + (size_t)s->blk * 512;
    uint32_t b;
    if (f->nfree) {
        b = f->free_blk[--f->nfree];
    } else {
        if (f->nblocks >= OVL_MAX) return NULL;
        if (f->nblocks == f->cap_blocks) {
            uint32_t cap = f->cap_blocks ? f->cap_blocks * 2 : 1024;
            if (cap > OVL_MAX) cap = OVL_MAX;
            uint8_t *nb = xt_realloc(f->blocks, (size_t)cap * 512);
            if (!nb) return NULL;
            f->blocks = nb;
            f->cap_blocks = cap;
        }
        b = f->nblocks++;
    }
    s->blk = b;
    return f->blocks + (size_t)b * 512;
}

/* a sector goes back to what the card has (it was synced): tombstone-free
 * delete by re-inserting the run after it */
static void ovl_drop(struct xt_vfat *f, uint32_t sec)
{
    ovl_slot_t *s = ovl_find(f, sec, false);
    if (!s) return;
    if (s->blk != UINT32_MAX) {
        if (!f->free_blk || f->nfree % 1024 == 0) {
            uint32_t *nf = xt_realloc(f->free_blk, (f->nfree + 1024) * sizeof(uint32_t));
            if (!nf) return;
            f->free_blk = nf;
        }
        f->free_blk[f->nfree++] = s->blk;
    }
    uint32_t i = (uint32_t)(s - f->slots);
    s->sec = 0;
    /* re-insert the cluster of entries after it */
    for (uint32_t j = (i + 1) & (f->nslots - 1); f->slots[j].sec; j = (j + 1) & (f->nslots - 1)) {
        ovl_slot_t t = f->slots[j];
        f->slots[j].sec = 0;
        ovl_slot_t *n = ovl_find(f, t.sec - 1, true);
        n->blk = t.blk;
    }
}

/* ---------------------------------------------------------------------------
 * Sectors as the folder makes them
 * ------------------------------------------------------------------------ */

static void make_mbr(struct xt_vfat *f, uint8_t *b)
{
    memset(b, 0, 512);
    uint8_t *p = b + 0x1BE;
    uint32_t end = f->total - 1;
    uint32_t ec = end / (HEADS * SPT), eh = (end / SPT) % HEADS, es = end % SPT + 1;
    if (ec > 1023) ec = 1023;
    p[0] = 0x80;
    p[1] = 1; p[2] = 1; p[3] = 0;                    /* c 0, h 1, s 1 */
    p[4] = 0x06;
    p[5] = (uint8_t)eh;
    p[6] = (uint8_t)(es | ((ec >> 2) & 0xC0));
    p[7] = (uint8_t)ec;
    p[8] = PART_LBA; p[9] = 0; p[10] = 0; p[11] = 0;
    p[12] = (uint8_t)f->part_sectors;
    p[13] = (uint8_t)(f->part_sectors >> 8);
    p[14] = (uint8_t)(f->part_sectors >> 16);
    p[15] = (uint8_t)(f->part_sectors >> 24);
    b[440] = (uint8_t)f->serial;
    b[441] = (uint8_t)(f->serial >> 8);
    b[510] = 0x55;
    b[511] = 0xAA;
}

static void make_vbr(struct xt_vfat *f, uint8_t *b)
{
    memset(b, 0, 512);
    static const uint8_t HEAD[11] = { 0xEB, 0x3C, 0x90, 'P', '4', 'O', 'S', ' ', 'D', 'O', 'S' };
    memcpy(b, HEAD, 11);
    b[11] = 0x00; b[12] = 0x02;
    b[13] = (uint8_t)f->spc;
    b[14] = RESERVED; b[15] = 0;
    b[16] = 2;
    b[17] = (uint8_t)ROOT_ENTS; b[18] = (uint8_t)(ROOT_ENTS >> 8);
    if (f->part_sectors < 65536) {
        b[19] = (uint8_t)f->part_sectors;
        b[20] = (uint8_t)(f->part_sectors >> 8);
    }
    b[21] = 0xF8;
    b[22] = (uint8_t)f->fat_secs; b[23] = (uint8_t)(f->fat_secs >> 8);
    b[24] = SPT; b[25] = 0;
    b[26] = HEADS; b[27] = 0;
    b[28] = PART_LBA;
    if (f->part_sectors >= 65536) {
        b[32] = (uint8_t)f->part_sectors;
        b[33] = (uint8_t)(f->part_sectors >> 8);
        b[34] = (uint8_t)(f->part_sectors >> 16);
        b[35] = (uint8_t)(f->part_sectors >> 24);
    }
    b[36] = 0x80;
    b[38] = 0x29;
    b[39] = (uint8_t)f->serial; b[40] = (uint8_t)(f->serial >> 8);
    b[41] = (uint8_t)(f->serial >> 16); b[42] = (uint8_t)(f->serial >> 24);
    memcpy(b + 43, "P4OS       FAT16   ", 19);
    b[62] = 0xCD;                                   /* INT 18h: no code here */
    b[63] = 0x18;
    b[510] = 0x55;
    b[511] = 0xAA;
}

static void read_file_sector(struct xt_vfat *f, uint32_t ni, uint32_t off, uint8_t *b)
{
    memset(b, 0, 512);
    node_t *n = &f->nodes[ni];
    if (off >= n->size) return;
    if (f->rf_node != ni) {
        rf_close(f);
        char p[NAME_MAX_ + 64];
        node_path(f, ni, p, sizeof p);
        f->rf = fopen(p, "rb");
        if (!f->rf) return;
        f->rf_node = ni;
    }
    uint32_t want = n->size - off < 512 ? n->size - off : 512;
    if (!f->rc) f->rc = xt_alloc(RC_BYTES);
    if (f->rc && (off < f->rc_off || off + want > f->rc_off + f->rc_len)) {
        /* the 32 KB around it, from the card in one read */
        f->rc_off = off & ~(uint32_t)(RC_BYTES - 1);
        f->rc_len = 0;
        if (fseek(f->rf, (long)f->rc_off, SEEK_SET) == 0) {
            uint32_t n_ = n->size - f->rc_off < RC_BYTES ? n->size - f->rc_off : RC_BYTES;
            f->rc_len = (uint32_t)fread(f->rc, 1, n_, f->rf);   /* short: the file changed under us */
        }
    }
    if (f->rc) {
        if (off >= f->rc_off && off < f->rc_off + f->rc_len) {
            uint32_t have = f->rc_off + f->rc_len - off;
            memcpy(b, f->rc + (off - f->rc_off), have < want ? have : want);
        }
        return;
    }
    if (fseek(f->rf, (long)off, SEEK_SET) != 0) return;     /* no memory for the read ahead */
    if (fread(b, 1, want, f->rf) != want) {
        /* the file changed under us: what is there */
    }
}

/* a partition sector, as built (without the overlay) */
static void base_sector(struct xt_vfat *f, uint32_t s, uint8_t *b)
{
    if (s == 0) {
        make_vbr(f, b);
        return;
    }
    if (s < RESERVED) {
        memset(b, 0, 512);
        return;
    }
    if (s < RESERVED + 2 * f->fat_secs) {
        uint32_t k = (s - RESERVED) % f->fat_secs;
        uint32_t e0 = k * 256;
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t e = e0 + i;
            uint16_t v = e < f->ncl + 2 ? f->fat[e] : 0;
            b[i * 2] = (uint8_t)v;
            b[i * 2 + 1] = (uint8_t)(v >> 8);
        }
        return;
    }
    if (s < f->data_start) {
        memcpy(b, f->rootdir + (s - RESERVED - 2 * f->fat_secs) * 512, 512);
        return;
    }
    uint32_t rel = s - f->data_start;
    uint32_t cl = rel / f->spc + 2, in = rel % f->spc;
    if (cl >= f->ncl + 2 || f->cl_node[cl] == UINT32_MAX) {
        memset(b, 0, 512);
        return;
    }
    uint32_t ni = f->cl_node[cl];
    node_t *n = &f->nodes[ni];
    uint32_t off = ((cl - n->first) * f->spc + in) * 512;
    if (n->dir) {
        if (n->ents && off + 512 <= n->nents * 32) memcpy(b, n->ents + off, 512);
        else memset(b, 0, 512);
        return;
    }
    read_file_sector(f, ni, off, b);
}

bool xt_vfat_read(struct xt_vfat *f, uint32_t lba, uint8_t *buf)
{
    if (lba >= f->total) return false;
    if (lba < PART_LBA) {
        if (lba == 0) make_mbr(f, buf);
        else memset(buf, 0, 512);
        return true;
    }
    uint32_t s = lba - PART_LBA;
    ovl_slot_t *o = ovl_find(f, s, false);
    if (o && o->blk != UINT32_MAX) {
        memcpy(buf, f->blocks + (size_t)o->blk * 512, 512);
        return true;
    }
    base_sector(f, s, buf);
    return true;
}

bool xt_vfat_write(struct xt_vfat *f, uint32_t lba, const uint8_t *buf)
{
    if (lba >= f->total) return false;
    if (lba < PART_LBA) return true;                /* the MBR stays as it is */
    uint32_t s = lba - PART_LBA;
    ovl_slot_t *o = ovl_find(f, s, true);
    if (!o) return false;
    uint8_t *b = ovl_block(f, o);
    if (!b) {
        if (o->blk == UINT32_MAX) ovl_drop(f, s);
        return false;
    }
    memcpy(b, buf, 512);
    if (s >= f->data_start) {
        uint32_t cl = (s - f->data_start) / f->spc + 2;
        if (cl < f->ncl + 2) f->dirty[cl >> 3] |= (uint8_t)(1 << (cl & 7));
    }
    f->pending = true;
    f->last_write++;                            /* a count: the disk layer times it */
    return true;
}

/* ---------------------------------------------------------------------------
 * KERNEL.SYS for the boot
 * ------------------------------------------------------------------------ */

uint8_t *xt_vfat_file(struct xt_vfat *f, const char *name, size_t *len)
{
    uint8_t n83[11];
    make83(name, n83, NULL, 0);
    for (uint32_t i = 0; i < f->nnodes; i++) {
        node_t *n = &f->nodes[i];
        if (n->parent != UINT32_MAX || n->dir || n->gone || memcmp(n->n83, n83, 11)) continue;
        char p[NAME_MAX_ + 64];
        node_path(f, i, p, sizeof p);
        FILE *fp = fopen(p, "rb");
        if (!fp) return NULL;
        uint8_t *b = xt_alloc(n->size ? n->size : 1);
        if (b && fread(b, 1, n->size, fp) != n->size) {
            free(b);
            b = NULL;
        }
        fclose(fp);
        if (b) *len = n->size;
        return b;
    }
    return NULL;
}

/* ---------------------------------------------------------------------------
 * Back to the card
 * ------------------------------------------------------------------------ */

typedef struct {
    struct xt_vfat *f;
    uint16_t *fat;                      /* the FAT as DOS left it */
    uint8_t  *seen;                     /* nodes found in the tree */
    int       changed;
    uint8_t   sec[512];
} sync_t;

static void sec_read(struct xt_vfat *f, uint32_t s, uint8_t *b)
{
    xt_vfat_read(f, s + PART_LBA, b);
}

/* the name DOS sees as the card's: the node's own if it is the same alias */
static void host_name(const uint8_t n83[11], char *out)
{
    int k = 0;
    for (int i = 0; i < 8 && n83[i] != ' '; i++) out[k++] = (char)n83[i];
    if (n83[8] != ' ') {
        out[k++] = '.';
        for (int i = 8; i < 11 && n83[i] != ' '; i++) out[k++] = (char)n83[i];
    }
    out[k] = 0;
}

static bool chain_clean(sync_t *y, uint32_t first, uint32_t size)
{
    struct xt_vfat *f = y->f;
    uint32_t n = clusters_for(f, size), c = first;
    for (uint32_t i = 0; i < n; i++) {
        if (c < 2 || c >= f->ncl + 2) return false;
        if (f->dirty[c >> 3] & (1 << (c & 7))) return false;
        c = y->fat[c];
    }
    return true;
}

/* writes the file whose chain starts at 'first' to 'path'; its clusters
 * then belong to node 'ni' on the card. Into a file beside it first: the
 * clusters DOS did not touch are read from the card's file, which must
 * still be whole while they are (a program that changes a few bytes of a
 * file in place - Windows's Setup stamping the owner's name in USER.EXE -
 * got zeros everywhere else). */
static bool write_out(sync_t *y, const char *path, uint32_t first, uint32_t size, uint32_t ni)
{
    struct xt_vfat *f = y->f;
    rf_close(f);
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.~p4", path);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return false;
    uint32_t left = size, c = first;
    bool ok = true;
    while (left && c >= 2 && c < f->ncl + 2 && ok) {
        for (uint32_t k = 0; k < f->spc && left; k++) {
            sec_read(f, f->data_start + (c - 2) * f->spc + k, y->sec);
            uint32_t w = left < 512 ? left : 512;
            if (fwrite(y->sec, 1, w, fp) != w) ok = false;
            left -= w;
        }
        c = y->fat[c];
    }
    fclose(fp);
    rf_close(f);                                    /* the reads above may have opened it */
    if (!ok) {
        remove(tmp);
        return false;
    }
    remove(path);                                   /* the card's FAT: rename does not replace */
    if (rename(tmp, path) != 0) return false;
    /* the card has it now: its clusters read from there, the overlay lets go */
    uint32_t n = clusters_for(f, size);
    c = first;
    for (uint32_t i = 0; i < n && c >= 2 && c < f->ncl + 2; i++) {
        f->cl_node[c] = ni;
        f->dirty[c >> 3] &= (uint8_t)~(1 << (c & 7));
        for (uint32_t k = 0; k < f->spc; k++) ovl_drop(f, f->data_start + (c - 2) * f->spc + k);
        c = y->fat[c];
    }
    return true;
}

static void sync_dir(sync_t *y, uint32_t dnode, uint32_t first, const char *path, int depth)
{
    struct xt_vfat *f = y->f;
    /* the directory's sectors: the root's region, or its cluster chain */
    uint32_t *secs = xt_alloc(4096 * sizeof(uint32_t));
    int ns = 0;
    if (!secs) return;
    if (dnode == UINT32_MAX) {
        for (uint32_t i = 0; i < f->root_secs; i++) secs[ns++] = RESERVED + 2 * f->fat_secs + i;
    } else {
        uint32_t c = first;
        for (int guard = 0; c >= 2 && c < f->ncl + 2 && guard < 512; guard++) {
            for (uint32_t k = 0; k < f->spc && ns < 4096; k++) secs[ns++] = f->data_start + (c - 2) * f->spc + k;
            c = y->fat[c];
        }
    }
    uint8_t *ents = ns ? xt_alloc((size_t)ns * 512) : NULL;
    if (!ents) {
        free(secs);
        return;
    }
    for (int i = 0; i < ns; i++) sec_read(f, secs[i], ents + i * 512);
    free(secs);
    secs = NULL;
    int total = ns * 16;
    for (int i = 0; i < total; i++) {
        uint8_t *e = ents + i * 32;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5 || e[0] == '.' || e[11] == 0x0F || (e[11] & 0x08)) continue;
        uint8_t n83[11];
        memcpy(n83, e, 11);
        if (n83[0] == 0x05) n83[0] = 0xE5;
        uint32_t cl = (uint32_t)(e[26] | e[27] << 8);
        uint32_t size = (uint32_t)(e[28] | e[29] << 8 | e[30] << 16 | (uint32_t)e[31] << 24);
        bool isdir = e[11] & 0x10;
        /* the node it was: the same alias in the same directory, or the same first cluster */
        uint32_t was = UINT32_MAX;
        for (uint32_t k = 0; k < f->nnodes; k++) {
            node_t *n = &f->nodes[k];
            if (n->gone || y->seen[k] || n->parent != dnode || n->dir != isdir) continue;
            if (!memcmp(n->n83, n83, 11)) {
                was = k;
                break;
            }
        }
        if (was == UINT32_MAX && cl >= 2 && cl < f->ncl + 2) {
            uint32_t k = f->cl_node[cl];
            if (k != UINT32_MAX && !f->nodes[k].gone && !y->seen[k] && f->nodes[k].first == cl &&
                f->nodes[k].dir == isdir)
                was = k;
        }
        char name[16];
        host_name(n83, name);
        char hp[NAME_MAX_ + 64];
        if (was != UINT32_MAX) {
            node_t *n = &f->nodes[was];
            bool same_place = n->parent == dnode && !memcmp(n->n83, n83, 11);
            char old[NAME_MAX_ + 64];
            node_path(f, was, old, sizeof old);
            if (same_place) snprintf(hp, sizeof hp, "%s", old);
            else {
                snprintf(hp, sizeof hp, "%s/%s", path, name);
                if (f->rf_node == was) rf_close(f);         /* the card's FAT renames no open file */
                if (rename(old, hp) == 0) {
                    n->parent = dnode;
                    memcpy(n->n83, n83, 11);
                    n->name = pool_add(f, name);
                    y->changed++;
                }
            }
            y->seen[was] = 1;
            if (isdir) {
                n->first = cl;
                sync_dir(y, was, cl, hp, depth + 1);
                continue;
            }
            if (n->first == cl && n->size == size && chain_clean(y, cl, size)) continue;
            n->first = cl;
            n->size = size;
            n->ncl = clusters_for(f, size);
            if (write_out(y, hp, cl, size, was)) y->changed++;
            continue;
        }
        /* a new one */
        snprintf(hp, sizeof hp, "%s/%s", path, name);
        uint32_t ni = node_new(f);
        if (ni == UINT32_MAX) continue;
        if (y->seen) {
            uint8_t *s2 = xt_realloc(y->seen, f->cap_nodes);
            if (!s2) continue;
            y->seen = s2;
            y->seen[ni] = 1;
        }
        node_t *n = &f->nodes[ni];
        n->parent = dnode;
        n->dir = isdir;
        n->first = cl;
        n->size = isdir ? 0 : size;
        n->ncl = clusters_for(f, size);
        memcpy(n->n83, n83, 11);
        n->name = pool_add(f, name);
        if (isdir) {
            mkdir(hp, 0775);
            y->changed++;
            sync_dir(y, ni, cl, hp, depth + 1);
        } else if (write_out(y, hp, cl, size, ni)) {
            y->changed++;
        }
    }
    free(ents);
    free(secs);
}

int xt_vfat_sync(struct xt_vfat *f)
{
    if (!f || !f->pending) return 0;
    sync_t y;
    memset(&y, 0, sizeof y);
    y.f = f;
    y.fat = xt_alloc((f->ncl + 2) * 2);
    y.seen = xt_alloc(f->cap_nodes ? f->cap_nodes : 1);
    if (!y.fat || !y.seen) {
        free(y.fat);
        free(y.seen);
        return 0;
    }
    memset(y.seen, 0, f->cap_nodes ? f->cap_nodes : 1);
    for (uint32_t s = 0; s < f->fat_secs; s++) {
        sec_read(f, RESERVED + s, y.sec);
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t e = s * 256 + i;
            if (e < f->ncl + 2) y.fat[e] = (uint16_t)(y.sec[i * 2] | y.sec[i * 2 + 1] << 8);
        }
    }
    uint32_t before = f->nnodes;
    sync_dir(&y, UINT32_MAX, 0, f->root, 0);
    /* what was there and is not any more: off the card (files first, then
     * the directories, deepest last so they are empty) */
    for (int pass = 0; pass < 2; pass++) {
        for (uint32_t k = before; k-- > 0;) {
            node_t *n = &f->nodes[k];
            if (n->gone || y.seen[k] || (bool)n->dir != (pass == 1)) continue;
            char p[NAME_MAX_ + 64];
            node_path(f, k, p, sizeof p);
            if (f->rf_node == k) rf_close(f);
            remove(p);
            n->gone = 1;
            y.changed++;
        }
    }
    free(y.fat);
    free(y.seen);
    f->pending = false;
    return y.changed;
}
