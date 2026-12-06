/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gsplnk.h"
#include <stdlib.h>
#include <stdarg.h>
#include <ctype.h>

int g_errors;
int g_quiet;

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fprintf(stdout, ">> out of memory, aborting\n"); exit(2); }
    return p;
}
void *xcalloc(size_t n, size_t sz)
{
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) { fprintf(stdout, ">> out of memory, aborting\n"); exit(2); }
    return p;
}
void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) { fprintf(stdout, ">> out of memory, aborting\n"); exit(2); }
    return p;
}
char *xstrdup(const char *s) { return xstrndup(s, strlen(s)); }
char *xstrndup(const char *s, size_t n)
{
    char *p = xmalloc(n + 1);
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}

void lnk_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs(">> ", stdout);
    vfprintf(stdout, fmt, ap);
    fputc('\n', stdout);
    va_end(ap);
    g_errors++;
}
void lnk_warn(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs(">> warning: ", stdout);
    vfprintf(stdout, fmt, ap);
    fputc('\n', stdout);
    va_end(ap);
}
void lnk_fatal(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs(">> ", stdout);
    vfprintf(stdout, fmt, ap);
    fputc('\n', stdout);
    va_end(ap);
    fflush(stdout);
    exit(1);
}

int ci_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
}

/* --- bit helpers ------------------------------------------------------- */
u32 bits_get(const u8 *buf, u64 bitoff, int nbits)
{
    u64 v = 0;
    u64 byte = bitoff >> 3;
    int sh = (int)(bitoff & 7);
    int have = 0;
    /* gather enough bytes (up to 5) */
    int need = sh + nbits;
    int nb = (need + 7) / 8;
    for (int i = 0; i < nb; i++) v |= (u64)buf[byte + i] << (8 * i);
    (void)have;
    v >>= sh;
    if (nbits < 32) v &= ((u64)1 << nbits) - 1; else v &= 0xffffffffu;
    return (u32)v;
}

void bits_put(u8 *buf, u64 bitoff, int nbits, u32 val)
{
    for (int i = 0; i < nbits; ) {
        u64 b = bitoff + i;
        int sh = (int)(b & 7);
        int n = 8 - sh; if (n > nbits - i) n = nbits - i;
        u8 mask = (u8)(((1u << n) - 1) << sh);
        u8 bitsv = (u8)(((val >> i) & ((1u << n) - 1)) << sh);
        buf[b >> 3] = (buf[b >> 3] & ~mask) | bitsv;
        i += n;
    }
}

void bits_copy(u8 *dst, u64 dstoff, const u8 *src, u64 srcoff, u64 nbits)
{
    if (((dstoff | srcoff) & 7) == 0) {
        u64 nb = nbits >> 3;
        memmove(dst + (dstoff >> 3), src + (srcoff >> 3), nb);
        u64 rem = nbits & 7;
        if (rem) bits_put(dst, dstoff + nb * 8, (int)rem,
                          bits_get(src, srcoff + nb * 8, (int)rem));
        return;
    }
    while (nbits) {
        int n = nbits > 32 ? 32 : (int)nbits;
        bits_put(dst, dstoff, n, bits_get(src, srcoff, n));
        dstoff += n; srcoff += n; nbits -= n;
    }
}

/* Fill [dstoff, dstoff+nbits) with a repeating pbits-wide pattern whose phase
 * is anchored at bit 0 of the buffer (i.e. section start).               */
void bits_fill16(u8 *dst, u64 dstoff, u64 nbits, u32 pattern, int pbits)
{
    if (pbits <= 0) pbits = 16;
    u64 end = dstoff + nbits;
    u64 pos = dstoff;
    while (pos < end) {
        int phase = (int)(pos % pbits);
        int n = pbits - phase;
        if ((u64)n > end - pos) n = (int)(end - pos);
        if (n > 32) n = 32;
        bits_put(dst, pos, n, (pattern >> phase) & (n == 32 ? 0xffffffffu : ((1u << n) - 1)));
        pos += n;
    }
}

/* --- DOS-style (case-insensitive, backslash) path resolution ------------ */
#include <dirent.h>
#include <sys/stat.h>
static int exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

char *resolve_path_ci(const char *path)
{
    char *p = xstrdup(path);
    for (char *q = p; *q; q++) if (*q == '\\') *q = '/';
    if (exists(p)) return p;
    /* walk components */
    char *res = xcalloc(strlen(p) + 2, 1);
    const char *s = p;
    size_t rl = 0;
    if (*s == '/') { res[rl++] = '/'; s++; }
    else if (isalpha((unsigned char)s[0]) && s[1] == ':') { /* drive letter: drop it */ s += 2; if (*s == '/') s++; }
    while (*s) {
        const char *e = strchr(s, '/');
        size_t cl = e ? (size_t)(e - s) : strlen(s);
        char comp[1024]; if (cl >= sizeof comp) { free(p); free(res); return NULL; }
        memcpy(comp, s, cl); comp[cl] = 0;
        res[rl] = 0;
        char *dirname_ = rl ? xstrdup(res) : xstrdup(".");
        DIR *d = opendir(dirname_);
        int found = 0;
        if (d) {
            struct dirent *de;
            while ((de = readdir(d))) {
                if (ci_cmp(de->d_name, comp) == 0) {
                    size_t n = strlen(de->d_name);
                    memcpy(res + rl, de->d_name, n); rl += n; res[rl] = 0;
                    found = 1; break;
                }
            }
            closedir(d);
        }
        free(dirname_);
        if (!found) { free(p); free(res); return NULL; }
        s += cl;
        if (*s == '/') { res[rl++] = '/'; res[rl] = 0; s++; }
        res = xrealloc(res, strlen(p) + strlen(res) + 4);
    }
    free(p);
    return res;
}
