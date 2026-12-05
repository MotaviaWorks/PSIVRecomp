/*
 * A .7z, read with the LZMA SDK: see un7z.h.
 */
#include "un7z.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "7z.h"
#include "7zCrc.h"

/* ------------------------------------------------------------------ the SDK's pieces: memory, and the archive as a stream */
static void *sz_alloc(ISzAllocPtr p, size_t size) { (void)p; return size ? malloc(size) : NULL; }
static void sz_free(ISzAllocPtr p, void *a) { (void)p; free(a); }
static const ISzAlloc ALLOC = {sz_alloc, sz_free};

typedef struct {
    ILookInStream vt;                        /* (first: the SDK hands back a pointer to it) */
    const uint8_t *data;
    size_t size, pos;
} MemLook;

static MemLook *mem_of(ILookInStreamPtr p) { return (MemLook *)(uintptr_t)p; }

static SRes mem_look(ILookInStreamPtr p, const void **buf, size_t *size) {
    MemLook *m = mem_of(p);
    size_t left = m->size - m->pos;
    if (*size == 0 || *size > left) *size = left;
    *buf = m->data + m->pos;
    return SZ_OK;
}
static SRes mem_skip(ILookInStreamPtr p, size_t offset) {
    MemLook *m = mem_of(p);
    m->pos = offset > m->size - m->pos ? m->size : m->pos + offset;
    return SZ_OK;
}
static SRes mem_read(ILookInStreamPtr p, void *buf, size_t *size) {
    MemLook *m = mem_of(p);
    size_t left = m->size - m->pos;
    if (*size > left) *size = left;
    memcpy(buf, m->data + m->pos, *size);
    m->pos += *size;
    return SZ_OK;
}
static SRes mem_seek(ILookInStreamPtr p, Int64 *pos, ESzSeek origin) {
    MemLook *m = mem_of(p);
    Int64 at = origin == SZ_SEEK_SET ? 0 : origin == SZ_SEEK_CUR ? (Int64)m->pos : (Int64)m->size;
    at += *pos;
    if (at < 0 || (UInt64)at > m->size) return SZ_ERROR_PARAM;
    m->pos = (size_t)at;
    *pos = at;
    return SZ_OK;
}

int un7z_is(const uint8_t *data, size_t n) {
    static const uint8_t SIG[6] = {'7', 'z', 0xBC, 0xAF, 0x27, 0x1C};
    return n >= 32 && !memcmp(data, SIG, sizeof SIG);
}

/* opened, or 0 with the reason (and nothing left to free) */
static int open7z(CSzArEx *db, MemLook *look, const uint8_t *data, size_t n, char *err, size_t errn) {
    static int crc_ready;
    if (!crc_ready) { CrcGenerateTable(); crc_ready = 1; }    /* (the same table each time: harmless if two race) */
    memset(look, 0, sizeof *look);
    look->vt.Look = mem_look;
    look->vt.Skip = mem_skip;
    look->vt.Read = mem_read;
    look->vt.Seek = mem_seek;
    look->data = data;
    look->size = n;
    SzArEx_Init(db);
    SRes r = SzArEx_Open(db, &look->vt, &ALLOC, &ALLOC);
    if (r == SZ_OK) return 1;
    SzArEx_Free(db, &ALLOC);
    if (err && errn)
        snprintf(err, errn, "%s", r == SZ_ERROR_UNSUPPORTED ? "the .7z is encrypted, or packed in a way this port can't read; "
                                                              "extract it and pack it again (a .zip, or a .7z with no password)"
                                : r == SZ_ERROR_MEM ? "the .7z is too big to open"
                                : "the .7z is damaged or incomplete");
    return 0;
}

/* file i's name in UTF-8, '/' between folders, into a buffer it grows; its length, or -1 */
static long name_of(const CSzArEx *db, size_t i, UInt16 **w, size_t *wcap, char **u, size_t *ucap) {
    size_t len = SzArEx_GetFileNameUtf16(db, i, NULL);          /* (with its NUL) */
    if (len > *wcap) {
        UInt16 *nw = realloc(*w, len * sizeof **w);
        if (!nw) return -1;
        *w = nw, *wcap = len;
    }
    if (len * 3 + 1 > *ucap) {
        char *nu = realloc(*u, len * 3 + 1);
        if (!nu) return -1;
        *u = nu, *ucap = len * 3 + 1;
    }
    SzArEx_GetFileNameUtf16(db, i, *w);
    size_t o = 0;
    for (size_t k = 0; k + 1 < len; k++) {
        uint32_t c = (*w)[k];
        if (c >= 0xD800 && c < 0xDC00 && k + 2 < len && (*w)[k + 1] >= 0xDC00 && (*w)[k + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + ((*w)[++k] - 0xDC00);
        if (c == '\\') c = '/';                                    /* (an archive made on Windows by another tool) */
        if (c < 0x80) (*u)[o++] = (char)c;
        else if (c < 0x800) { (*u)[o++] = (char)(0xC0 | c >> 6); (*u)[o++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) {
            (*u)[o++] = (char)(0xE0 | c >> 12); (*u)[o++] = (char)(0x80 | (c >> 6 & 63)); (*u)[o++] = (char)(0x80 | (c & 63));
        } else {
            (*u)[o++] = (char)(0xF0 | c >> 18); (*u)[o++] = (char)(0x80 | (c >> 12 & 63));
            (*u)[o++] = (char)(0x80 | (c >> 6 & 63)); (*u)[o++] = (char)(0x80 | (c & 63));
        }
    }
    (*u)[o] = 0;
    return (long)o;
}

int un7z_names(const uint8_t *data, size_t n, int (*fn)(const char *name, size_t nlen, size_t size, void *ud), void *ud) {
    CSzArEx db;
    MemLook look;
    if (!open7z(&db, &look, data, n, NULL, 0)) return -1;
    UInt16 *w = NULL;
    char *u = NULL;
    size_t wcap = 0, ucap = 0;
    int count = 0;
    for (UInt32 i = 0; i < db.NumFiles; i++) {
        if (SzArEx_IsDir(&db, i)) continue;
        long len = name_of(&db, i, &w, &wcap, &u, &ucap);
        if (len < 0) { count = -1; break; }
        if (!len) continue;
        count++;
        UInt64 size = SzArEx_GetFileSize(&db, i);
        if (!fn(u, (size_t)len, size > (UInt64)SIZE_MAX ? SIZE_MAX : (size_t)size, ud)) break;
    }
    free(w);
    free(u);
    SzArEx_Free(&db, &ALLOC);
    return count;
}

int un7z_each(const uint8_t *data, size_t n, uint8_t *buf, size_t cap,
              int (*want)(const char *name, size_t nlen, void *ud),
              int (*fn)(const char *name, size_t nlen, const uint8_t *file, size_t size, void *ud), void *ud,
              char *err, size_t errn) {
    CSzArEx db;
    MemLook look;
    if (!open7z(&db, &look, data, n, err, errn)) return -1;
    UInt16 *w = NULL;
    char *u = NULL;
    size_t wcap = 0, ucap = 0;
    UInt32 block = 0xFFFFFFFF;                 /* the solid block unpacked last, kept for its other files */
    Byte *out = NULL;
    size_t out_size = 0;
    int count = 0;
    for (UInt32 i = 0; i < db.NumFiles; i++) {
        if (SzArEx_IsDir(&db, i)) continue;
        long len = name_of(&db, i, &w, &wcap, &u, &ucap);
        if (len < 0) { snprintf(err, errn, "the .7z is too big to open"); count = -1; break; }
        if (!len || (want && !want(u, (size_t)len, ud))) continue;
        UInt64 size = SzArEx_GetFileSize(&db, i);
        if (size > cap) { snprintf(err, errn, "the .7z holds a file too big (%s)", u); count = -1; break; }
        UInt32 folder = db.FileToFolder[i];
        if (folder != 0xFFFFFFFF && folder != block && SzAr_GetFolderUnpackSize(&db.db, folder) > UN7Z_BLOCK_MAX) {
            snprintf(err, errn, "the .7z packs over %u MB into one solid block; pack it again with smaller blocks "
                     "(7-Zip: Solid Block size, e.g. 64 MB) or as a .zip", (unsigned)(UN7Z_BLOCK_MAX >> 20));
            count = -1;
            break;
        }
        size_t off = 0, got = 0;
        SRes r = SzArEx_Extract(&db, &look.vt, i, &block, &out, &out_size, &off, &got, &ALLOC, &ALLOC);
        if (r != SZ_OK || got != size) {
            snprintf(err, errn, "%s", r == SZ_ERROR_UNSUPPORTED ? "the .7z is encrypted, or packed in a way this port can't "
                                                                   "read; extract it and pack it again (a .zip, or a .7z with no password)"
                                    : r == SZ_ERROR_MEM ? "the .7z is too big to unpack"
                                    : "the .7z is damaged");
            count = -1;
            break;
        }
        if (got) memcpy(buf, out + off, got);
        count++;
        if (!fn(u, (size_t)len, buf, got, ud)) break;
    }
    free(out);                                 /* (allocated with ALLOC: malloc) */
    free(w);
    free(u);
    SzArEx_Free(&db, &ALLOC);
    return count;
}
