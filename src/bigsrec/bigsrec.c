/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * bigsrec - modern replacement for the DOS BIGSREC/SREC ROM splitter
 * (S-record, COFF, Image and LIF file translator, v5.20).
 *
 * Reads linked .OUT (COFF), raw image (.IRW/.LOD) or S-record files, places
 * them in an image buffer at a given EPROM base address, then cuts the image
 * into interleaved EPROM files.  Unlike the DOS tool there is no 256 KB output
 * limit and no 640 KB memory limit: any chip size (e.g. 512 KB for 27C040)
 * works.
 *
 * Usage:
 *   bigsrec < answers.lrn                 (learn-file mode, like "bigsrec <ff8.lrn")
 *   bigsrec in.out [in2.irw ...] -b ff800000 [-i 2] [-r 2] [-k 256] [-n name]
 *           [-f ff] [-a] [-c part]        (command-line mode)
 *   bigsrec                               (interactive prompts on a terminal)
 *
 * Addresses are TMS340 bit addresses, byte addresses for S-record input, as in
 * the original.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;

static void die(const char *m, const char *a) { fprintf(stderr, "** %s%s%s\n", m, a ? " " : "", a ? a : ""); exit(1); }

/* ------------------------------------------------------------------ */
/* case-insensitive DOS-style path resolution                          */
static char *resolve_path(const char *p) {
    char *s = strdup(p), *r;
    for (r = s; *r; r++) if (*r == '\\') *r = '/';
    struct stat st;
    if (stat(s, &st) == 0) return s;
    /* try component-wise case-insensitive */
    char *out = calloc(strlen(s) + 2, 1), *tok, *save;
    char *cp = strdup(s);
    if (s[0] == '/') strcpy(out, "/");
    for (tok = strtok_r(cp, "/", &save); tok; tok = strtok_r(NULL, "/", &save)) {
        char probe[4096];
        const char *dir = out[0] ? out : ".";
        DIR *d = opendir(dir);
        int found = 0;
        if (strcmp(tok, ".") == 0 || strcmp(tok, "..") == 0) { found = 1; strcpy(probe, tok); }
        else if (d) {
            struct dirent *e;
            while ((e = readdir(d))) if (strcasecmp(e->d_name, tok) == 0) { strcpy(probe, e->d_name); found = 1; break; }
        }
        if (d) closedir(d);
        if (!found) strcpy(probe, tok);
        if (out[0] && out[strlen(out) - 1] != '/') strcat(out, "/");
        strcat(out, probe);
    }
    free(cp); free(s);
    return out;
}

static u8 *read_file(const char *name, size_t *len) {
    char *p = resolve_path(name);
    FILE *f = fopen(p, "rb");
    free(p);
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *b = malloc(n ? n : 1);
    if (fread(b, 1, n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f); *len = n; return b;
}

/* ------------------------------------------------------------------ */
/* image buffer: sparse list of byte extents (addresses are byte addresses
 * relative to the 32-bit bit-address space / 8 -> use 64-bit) */
typedef struct { u64 addr; size_t len; u8 *data; } Extent;
typedef struct { Extent *e; int n, cap; u64 lo, hi; int coff, bits; } Image;

static void img_add(Image *im, u64 baddr, const u8 *d, size_t len) {
    if (!len) return;
    if (im->n == im->cap) { im->cap = im->cap ? im->cap * 2 : 16; im->e = realloc(im->e, im->cap * sizeof *im->e); }
    Extent *x = &im->e[im->n++];
    x->addr = baddr; x->len = len; x->data = malloc(len); memcpy(x->data, d, len);
    if (im->n == 1 || baddr < im->lo) im->lo = baddr;
    if (im->n == 1 || baddr + len > im->hi) im->hi = baddr + len;
}

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static unsigned rd16(const u8 *p) { return p[0] | p[1] << 8; }

static int load_coff(Image *im, const u8 *d, size_t n, const char *name) {
    if (n < 20 || rd16(d) != 0x90) return -1;
    int nscns = rd16(d + 2); unsigned opt = rd16(d + 16);
    if (opt < 28) { printf("** %s is an unlinked COFF file\n", name); return -1; }
    for (int i = 0; i < nscns; i++) {
        const u8 *s = d + 20 + opt + 40 * i;
        if (20 + opt + 40 * (size_t)(i + 1) > n) break;
        u32 paddr = rd32(s + 8), size = rd32(s + 16), ptr = rd32(s + 20), fl = rd32(s + 36);
        if (!ptr || !size || (fl & 0x83) || (fl & 0x80)) continue; /* dsect/noload/bss */
        size_t nb = (size + 7) / 8;
        if (ptr + nb > n) { printf("** Error processing COFF sections\n"); return -1; }
        if (paddr & 7) { printf("** section not byte aligned at %lX\n", (unsigned long)paddr); continue; }
        img_add(im, paddr / 8, d + ptr, nb);
    }
    return 0;
}

static int load_irw(Image *im, const u8 *d, size_t n) {
    /* raw image: 0x44 byte header, bit load address @0x2C, byte count @0x30 */
    if (n < 0x44) return -1;
    u32 addr = rd32(d + 0x2c), cnt = rd32(d + 0x30);
    if (cnt > n - 0x44) cnt = n - 0x44;
    img_add(im, addr / 8, d + 0x44, cnt);
    return 0;
}

static int hexv(int c) { return isdigit(c) ? c - '0' : (tolower(c) >= 'a' && tolower(c) <= 'f') ? tolower(c) - 'a' + 10 : -1; }

static int load_srec(Image *im, const u8 *d, size_t n) {
    size_t i = 0;
    while (i < n) {
        while (i < n && d[i] != 'S') i++;
        if (i + 4 > n) break;
        int t = d[i + 1] - '0';
        if (t < 1 || t > 3) { while (i < n && d[i] != '\n') i++; continue; }
        int len = hexv(d[i + 2]) * 16 + hexv(d[i + 3]);
        int ab = t + 1;
        if (len < ab + 1 || i + 4 + 2 * (size_t)len > n) { printf("** ill formated S-record: address = 0\n"); return -1; }
        u64 a = 0; u8 buf[256]; int sum = len;
        for (int k = 0; k < len; k++) {
            int v = hexv(d[i + 4 + 2 * k]) * 16 + hexv(d[i + 5 + 2 * k]);
            if (v < 0) { printf("** non-hex char - address: %lX\n", (unsigned long)a); return -1; }
            if (k < ab) a = a << 8 | v; else buf[k - ab] = v;
            sum += v;
        }
        if ((sum & 0xff) != 0xff) printf("** bad S1/2/3-record cksum: address = %lX\n", (unsigned long)a);
        img_add(im, a, buf, len - ab - 1);
        i += 4 + 2 * len;
    }
    return 0;
}

static int ends(const char *s, const char *e) {
    size_t a = strlen(s), b = strlen(e);
    return a >= b && strcasecmp(s + a - b, e) == 0;
}

static int load_input(Image *im, const char *name) {
    size_t n; u8 *d = read_file(name, &n);
    if (!d) { printf("** cannot open %s\n", name); return -1; }
    printf("processing %s as ", name);
    int r;
    if (n >= 2 && rd16(d) == 0x90 && !ends(name, ".mot")) { printf("a COFF file.\n"); r = load_coff(im, d, n, name); im->coff = im->bits = 1; }
    else if (ends(name, ".irw") || ends(name, ".lod")) { printf("a Raw Image file.\n"); r = load_irw(im, d, n); im->bits = 1; }
    else { printf("an S-record file.\n"); r = load_srec(im, d, n); }
    free(d);
    return r;
}

/* ------------------------------------------------------------------ */
/* line input */
static FILE *in; static int interactive;
static char *getl(const char *prompt, const char *def) {
    static char buf[4096];
    printf("%s", prompt); fflush(stdout);
    if (!fgets(buf, sizeof buf, in)) { buf[0] = 0; printf("\n"); return buf; }
    size_t n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == 0x1a || buf[n - 1] == ' ')) buf[--n] = 0;
    char *p = buf; while (*p == ' ') p++;
    if (!interactive) printf("%s\n", p);
    (void)def;
    return p;
}

/* image bytes -> window; `used` marks the bytes that came from an input */
static void fill_window(const Image *im, u64 base, u8 *win, u8 *used, u64 wlen, u8 fill, int *any) {
    memset(win, fill, wlen);
    memset(used, 0, wlen);
    *any = 0;
    for (int k = 0; k < im->n; k++) {
        const Extent *x = &im->e[k];
        if (x->addr + x->len <= base || x->addr >= base + wlen) continue;
        u64 s = x->addr < base ? base : x->addr;
        u64 e = x->addr + x->len > base + wlen ? base + wlen : x->addr + x->len;
        memcpy(win + (s - base), x->data + (s - x->addr), e - s);
        memset(used + (s - base), 1, e - s);
        *any = 1;
    }
}

/* The two characters after the name.  As the original: the byte offset without
 * its low byte (one more bit for bit-addressed input), shifted a hex digit for
 * each digit of size*interleave/4.  Parts 4 and 19-22 use the part number.
 * Chips over 256 KB, which the original cannot write, take one more digit at
 * 1 MB of data per set. */
static void hex_tag(char *t, u64 offbytes, int chipkb, int I, int bits, int part) {
    if (part == 4 || (part >= 19 && part <= 22)) { sprintf(t, "%02d", part); return; }
    if (chipkb > 256) {
        u64 offbits = offbytes * 8;
        int sh = (u64)chipkb * 1024 * I >= (1u << 20) ? 23 : 20;
        sprintf(t, "%02x", (unsigned)((offbits >> sh) & 0xff));
        return;
    }
    u64 x = offbytes >> (bits ? 9 : 8);
    for (int k = chipkb * I / 4; k; k >>= 4) x >>= 4;
    sprintf(t, "%02x", (unsigned)(x & 0xff));
}

/* the original's default size: the data from the offset on, in 2 KB steps */
static int def_kb(u64 bytes) { u64 n = (bytes + 2047) / 2048; return n ? (int)n * 2 : 2; }

static int pow2kb(u64 bytes) { u64 kb = (bytes + 1023) / 1024, p = 1; while (p < kb) p <<= 1; return p < 2 ? 2 : (int)p; }

/* default output prefix: last input name, path kept, extension dropped,
 * base name upper-cased and cut to 6 chars (DOS 8.3 with room for the tag) */
static char *limit_base(const char *name) {
    const char *b = name, *p;
    for (p = name; *p; p++) if (*p == '/' || *p == '\\' || *p == ':') b = p + 1;
    char *s = strdup(name);
    size_t dirlen = b - name;
    char *dot = strrchr(s + dirlen, '.'); if (dot) *dot = 0;
    if (strlen(s + dirlen) > 6) s[dirlen + 6] = 0;
    return s;
}
static char *stem(const char *name) {
    char *s = limit_base(name);
    const char *b = s, *p;
    for (p = s; *p; p++) if (*p == '/' || *p == '\\' || *p == ':') b = p + 1;
    for (char *q = (char *)b; *q; q++) *q = toupper((unsigned char)*q);
    return s;
}

static void write_chip(const u8 *buf, u64 n, const char *path) {
    char *p = resolve_path(path);
    FILE *f = fopen(p, "wb");
    if (!f) die("cannot open", path);
    if (fwrite(buf, 1, n, f) != n) die("error writing out file", NULL);
    fclose(f); free(p);
}

/* ------------------------------------------------------------------ */
/* checksum patching (the "Checksum calculation (part number)" question)  */
#define CK_GSP 34010

static int ck_valid(int c) {
    static const int ok[] = { 0, 4, 19, 20, 21, 22, 26, 27, CK_GSP };
    for (size_t i = 0; i < sizeof ok / sizeof *ok; i++) if (c == ok[i]) return 1;
    return 0;
}

/* patch listing for the .PAT file */
static char *pat; static size_t patlen, patcap;
static void pat_add(const char *t) {
    size_t n = strlen(t);
    if (patlen + n + 1 > patcap) { patcap = (patlen + n + 1) * 2; pat = realloc(pat, patcap); }
    memcpy(pat + patlen, t, n + 1); patlen += n;
}
static void pat_note(const char *msg, u32 addr) {
    char t[160]; snprintf(t, sizeof t, "\n*\n*       %s%x\n*", msg, (unsigned)addr); pat_add(t);
}
static void pat_fail(const char *msg, u32 addr) {
    pat_note(msg, addr);
    printf("\n*\n*       %s%X\n*\n", msg, (unsigned)addr);
}

/* 8-bit sum; `ripple` adds from the top down with end-around carry */
static unsigned ck_sum(const u8 *p, size_t n, int ripple) {
    unsigned sum = 0, carry = 0;
    if (!ripple) { while (n) sum += p[--n]; return sum & 0xff; }
    while (n) { sum += p[--n] + carry; carry = sum > 0xff; if (carry) sum -= 0x100; }
    return sum;
}

/* make one bank sum to `want` by changing a byte that no input filled */
static void ck_bank(u8 *p, const u8 *used, size_t len, u32 addr, unsigned want, int ripple) {
    unsigned sum = ck_sum(p, len, ripple);
    if (sum == want) { pat_note("no patch necessary for $", addr); return; }
    size_t k = 0; while (k < len && used[k]) k++;
    if (k == len) { pat_fail("No un-used bytes in $", addr); return; }
    u8 v = (u8)(want - sum + 0xff);
    p[k] = v;
    if (ck_sum(p, len, ripple) != want) {
        p[k] = ++v;
        if (ck_sum(p, len, ripple) != want) { pat_fail("could not patch..check for $80 start - $", addr); return; }
    }
    char t[96]; snprintf(t, sizeof t, "\n        org    $%x\n        fcb    $%x\n", (unsigned)(addr + k), v); pat_add(t);
}

static void ck_pinball(u8 *chip, const u8 *used, size_t n, u64 base, int part) {
    size_t bank; unsigned want, rest;
    switch (part) {
    case 4:  bank = 0x8000; want = rest = 0xb0; break;
    case 19: bank = 0x8000; want = rest = 0xaf; break;
    case 20: bank = 0x8000; want = rest = 0xae; break;
    case 21: bank = 0x4000; want = 0xa9; rest = 0xab; break;
    case 22: bank = 0x4000; want = 0xa5; rest = 0xa7; break;
    default: bank = 0x1000; want = rest = 0x80; break;      /* 26, 27 */
    }
    size_t off = base & 0x7ff ? 0x800 - (base & 0x7ff) : 0;
    u32 addr = (u32)(base + off);
    for (; off < n; off += bank) {
        size_t len = off + bank <= n ? bank : n - off;
        ck_bank(chip + off, used + off, len, addr, want, part >= 26);
        want = rest; addr += (u32)bank;          /* U21/U22: only the first bank differs */
    }
}

/* GSP style: the two chips that end at the top of memory carry both 16-bit
 * byte sums and their complements, 0x44 bytes below the end */
typedef struct { u8 *buf; size_t n; unsigned sum; char name[440]; } GspLow;

static int ck_gsp(u8 *chip, size_t n, int r, GspLow *low, int *part) {
    size_t at = n - 0x44;
    if (memcmp(chip + at, "\xff\xff\0\0", 4)) {
        printf("\n** checksum error: ROM %d patch area is not empty.", r); *part = 0; return 0;
    }
    unsigned sum = 0;
    for (size_t k = 0; k < n; k++) sum += chip[k];
    sum &= 0xffff;
    printf("\nchecksum for part %d = %X", r, sum);
    if (r == 0) { low->sum = sum; return 1; }
    if (!low->buf) return 0;
    unsigned c0 = 0xffff - low->sum, c1 = 0xffff - sum;
    u8 *a = low->buf + at, *b = chip + at;
    a[0] = (u8)low->sum;        a[1] = (u8)sum;        a[2] = (u8)c0;        a[3] = (u8)c1;
    b[0] = (u8)(low->sum >> 8); b[1] = (u8)(sum >> 8); b[2] = (u8)(c0 >> 8); b[3] = (u8)(c1 >> 8);
    write_chip(low->buf, low->n, low->name);
    return 1;
}

static void save_pat(void) {
    if (!patlen) return;
    char *a = getl("\nName for Checksum Patch file (<CR> for none) [.PAT]: ", "");
    if (!*a) return;
    char name[4200];
    const char *b = a, *q;
    for (q = a; *q; q++) if (*q == '/' || *q == '\\' || *q == ':') b = q + 1;
    snprintf(name, sizeof name, "%s%s", a, strchr(b, '.') ? "" : ".PAT");
    char *p = resolve_path(name);
    FILE *f = fopen(p, "wb");
    free(p);
    if (!f) { printf("\n** cannot open %s\n", name); return; }
    printf("\nWriting patch source code to %s\n", name);
    for (size_t k = 0; k < patlen; k++) { if (pat[k] == '\n') fputc('\r', f); fputc(pat[k], f); }
    fputc(0x1a, f);
    fclose(f);
}

typedef struct {
    u64 offset; int fill, I, R; int nin; char *ins[64];
    int kb; int cksum; char *names[16]; int nnames; int autom; int autom_flag;
} Job;

static void run_window(const Image *im, Job *j, u64 off, int chipkb, char **prefix, int ask, int *any_out) {
    int typed_prev = 1;
    u64 wlen = (u64)chipkb * 1024 * j->I;
    u8 *win = malloc(wlen), *used = malloc(wlen);
    int any;
    fill_window(im, off / 8, win, used, wlen, (u8)j->fill, &any);
    any = im->n && im->hi > off / 8;               /* data at or above this offset */
    *any_out = any;
    if (ask && im->n && im->lo < off / 8) printf("** data below offset ignored.\n");
    if (!any) { free(win); free(used); printf("** no data in file above that offset\n"); return; }
    char tag[8]; hex_tag(tag, off / 8, chipkb, j->I, im->bits, j->cksum);
    int r0 = j->R == j->I ? 0 : j->R, r1 = j->R == j->I ? j->I : j->R + 1;
    u64 n = (u64)chipkb * 1024;
    u8 *buf = malloc(n), *mask = malloc(n);
    GspLow low; memset(&low, 0, sizeof low);
    if (j->cksum == CK_GSP && !im->coff) { printf("\n** Cannot calculate checksums for non-COFF file."); j->cksum = 0; }
    int top = !(uint32_t)((off / 8 + wlen) * 8);      /* ends at FFFFFFFF */
    if (j->cksum == CK_GSP && top && (j->I != 2 || j->R != j->I)) {
        printf("\n** the 34010 checksum needs both files of an interleave of 2; nothing patched");
        j->cksum = 0;
    }
    for (int r = r0; r < r1; r++) {
        for (u64 k = 0; k < n; k++) { buf[k] = win[k * j->I + r]; mask[k] = used[k * j->I + r]; }
        int keep = 0;
        if (j->cksum == CK_GSP) { if (top && n > 0x44) keep = ck_gsp(buf, n, r, &low, &j->cksum) && r == 0; }
        else if (j->cksum) ck_pinball(buf, mask, n, off / 8, j->cksum);
        char ext[16];
        if (j->I == 1) strcpy(ext, "pp"); else if (j->I == 2) sprintf(ext, "%d", r); else sprintf(ext, "%02d", r);
        char *def_stem = !prefix[0] ? stem(j->ins[j->nin - 1]) : strdup(prefix[0]);
        char pr[440], defname[400];
        sprintf(defname, "%s%s.%s", def_stem, tag, ext);
        if (ask && typed_prev) {
            snprintf(pr, sizeof pr, "\nOutput file name [%s]: ", defname);
            char *a = getl(pr, defname);
            typed_prev = *a != 0;
            if (*a) {
                char *s = limit_base(a);
                free(def_stem); def_stem = s;
                snprintf(defname, sizeof defname, "%s%s.%s", def_stem, tag, ext);
            }
        } else snprintf(defname, sizeof defname, "%s%s.%s", def_stem, tag, ext);
        free(prefix[0]); prefix[0] = def_stem;
        printf("\noutputting %dK (%dK bits) to %s\n", chipkb, chipkb * 8, defname);
        write_chip(buf, n, defname);
        if (keep) {                              /* patched when its partner is known */
            low.buf = malloc(n); memcpy(low.buf, buf, n); low.n = n;
            snprintf(low.name, sizeof low.name, "%s", defname);
        }
    }
    free(low.buf); free(buf); free(mask); free(win); free(used);
}

static void print_help(FILE *f) {
    fputs(
    "bigsrec - split linked programs and images into EPROM files (replaces BIGSREC.EXE 5.20)\n"
    "\n"
    "usage: bigsrec -b ADDR [options] file...     command-line mode\n"
    "       bigsrec < answers.lrn                 learn-file mode (same files as the DOS tool)\n"
    "       bigsrec --interactive                 answer the questions by hand\n"
    "\n"
    "  file       linked .OUT (COFF), raw image (.IRW or .LOD) or S-record file;\n"
    "             several files are placed into the same image\n"
    "\n"
    "options:\n"
    "  -b HEX     address that goes to EPROM address 0 (required): a bit address for\n"
    "             .OUT and raw images, e.g. ff800000; a byte address for S-records\n"
    "  -i N       interleave: split into N chips (1, 2, 4, 8; default 1)\n"
    "  -r N       write only file number N of the interleave (default: all N files)\n"
    "  -k KB      size of each chip in KB (default: smallest power of two that fits)\n"
    "  -n NAME    prefix of the output file names (default: name of the last input)\n"
    "  -a         auto: continue with further sets of chips until all data is written\n"
    "  -f HEX     fill byte for unused space (default ff)\n"
    "  -c PART    patch a checksum into the EPROMs:\n"
    "               34010              Midway/Williams GSP (COFF input, -i 2, the\n"
    "                                  pair that ends at FFFFFFFF)\n"
    "               4 19 20 21 22 26 27   pinball ROM U4, U19 ... U27: one unused byte\n"
    "                                  per bank is set so that the bank adds up\n"
    "  -p FILE    with a pinball -c: also write the patch as source code (.PAT)\n"
    "\n"
    "  /?, -?     show this help (also -h, --help, or no arguments at a terminal)\n"
    "\n"
    "Output files are named NAME + a two-digit address tag + .N (the interleave\n"
    "number), or .pp when there is only one chip.\n",
    f);
}
static void usage(void) {
    print_help(stderr);
    exit(2);
}

int main(int argc, char **argv) {
    Job j; memset(&j, 0, sizeof j);
    j.fill = 0xff; j.I = 1; j.R = 0; j.kb = 0;
    char *cli_name = NULL, *patname = NULL; int cli = 0, haveR = 0, haveb = 0, ask = 0;
    for (int a = 1; a < argc; a++) {
        char *s = argv[a];
        if (!strcmp(s, "-h") || !strcmp(s, "--help") || !strcmp(s, "-?") || !strcmp(s, "/?")) { print_help(stdout); return 0; }
        if (!strcmp(s, "--interactive")) { ask = 1; continue; }
        if (s[0] == '-' && s[1] && a + 1 <= argc) {
            cli = 1;
            if (!strcmp(s, "-a")) { j.autom = 1; continue; }
            if (a + 1 >= argc) usage();
            char *v = argv[++a];
            if (!strcmp(s, "-b")) { j.offset = strtoull(v, 0, 16); haveb = 1; }
            else if (!strcmp(s, "-f")) j.fill = strtoul(v, 0, 16);
            else if (!strcmp(s, "-i")) j.I = atoi(v);
            else if (!strcmp(s, "-r")) { j.R = atoi(v); haveR = 1; }
            else if (!strcmp(s, "-k")) j.kb = atoi(v);
            else if (!strcmp(s, "-n")) cli_name = v;
            else if (!strcmp(s, "-c")) {
                j.cksum = atoi(v);
                if (!ck_valid(j.cksum) || !isdigit((unsigned char)*v)) die("Invalid Checksum style specified:", v);
            }
            else if (!strcmp(s, "-p")) patname = v;
            else usage();
        } else { cli = 1; if (j.nin < 64) j.ins[j.nin++] = s; }
    }
    in = stdin;
    Image im; memset(&im, 0, sizeof im);
    char *prefix[1] = { NULL };
    interactive = 0;

    if (cli) {
        if (!haveb || !j.nin) usage();
        if (j.I < 1) j.I = 1;
        if (!haveR || j.R < 1 || j.R > j.I) j.R = j.I;
        for (int k = 0; k < j.nin; k++) load_input(&im, j.ins[k]);
        if (!im.n) die("no data", NULL);
        if (!im.bits) j.offset *= 8;            /* S-records carry byte addresses */
        if (cli_name) prefix[0] = strdup(cli_name);
        u64 span = im.hi - (im.lo > j.offset / 8 ? im.lo : j.offset / 8);
        if (!j.kb) j.kb = pow2kb(span / j.I);
        u64 off = j.offset; int any = 1;
        do {
            run_window(&im, &j, off, j.kb, prefix, 0, &any);
            off += (u64)j.kb * 1024 * j.I * 8;
        } while (j.autom && any && off / 8 < im.hi);
        if (patname && patlen) {
            FILE *f = fopen(patname, "wb");
            if (!f) die("cannot open", patname);
            for (size_t k = 0; k < patlen; k++) { if (pat[k] == '\n') fputc('\r', f); fputc(pat[k], f); }
            fputc(0x1a, f);
            fclose(f);
        }
        return 0;
    }

    /* learn-file / interactive mode.  With nothing to read (a terminal, or an empty
       input) and no --interactive, show the help instead of prompting. */
    if (!ask && isatty(fileno(stdin))) { print_help(stdout); return 1; }
    int c = fgetc(stdin);
    if (c == EOF && !ask) { print_help(stdout); return 1; }
    if (c == '*') { char b[64]; if (fgets(b, sizeof b, stdin)) {} } else if (c != EOF) ungetc(c, stdin);
    if (c == '*' ) interactive = 0;
    printf("S-record, COFF, Image and LIF file translator (modern bigsrec, compatible with v5.20 learn files)\n\n");
    char *a;
    a = getl("Enter FILE address equivilent to EPROM address 0 [0000]: ", "0");
    j.offset = *a ? strtoull(a, 0, 16) : 0;
    a = getl("\nFill character [FF]: ", "ff");
    j.fill = *a ? strtoul(a, 0, 16) : 0xff;
    for (;;) {
        a = getl("\nInterleave Factor [1]:", "1");
        j.I = *a ? atoi(a) : 1;
        if (j.I == 1 || j.I == 2 || j.I == 4 || j.I == 8) break;
        if (feof(in)) { j.I = 1; break; }
        printf("** invalid entry\n");
    }
    j.R = j.I;
    if (j.I > 1) {
        char pr[100]; sprintf(pr, "\nEnter Interleave Remainder\n(Same as Interleave factor for ALL) [%d]:", j.I);
        a = getl(pr, "");
        if (*a) { int r = atoi(a); if (r >= 1 && r <= j.I) j.R = r; }
    }
    for (;;) {
        a = getl("\nInput file name [.MOT]: ", "");
        if (!*a) break;
        if (j.nin < 64) j.ins[j.nin++] = strdup(a);
        load_input(&im, a);
    }
    if (!j.nin) die("no input files", NULL);
    int unit = im.bits ? 1 : 8;                 /* S-records carry byte addresses */
    u64 off = j.offset * unit;
    for (;;) {
        u64 span = im.n && im.hi > off / 8 ? im.hi - off / 8 : 0;
        int def = def_kb((span + j.I - 1) / j.I);
        char pr[100], *ans;
        for (;;) {
            sprintf(pr, "\nSize of output file in Kilobytes [%d]: ", def);
            ans = getl(pr, "");
            if (!*ans) { j.kb = def; break; }
            j.kb = atoi(ans);
            if (j.kb > 0) break;
            printf("** invalid entry\n");
            if (feof(in)) { j.kb = def; break; }
        }
        if (im.n && im.hi > off / 8 + (u64)j.kb * 1024 * j.I) printf("\n** data beyond %d Kilobytes will be lost\n", j.kb);
        for (;;) {
            sprintf(pr, "\nChecksum calculation (part number) [%d]:", j.cksum);
            ans = getl(pr, "");
            if (!*ans) break;
            j.cksum = atoi(ans);
            if (ck_valid(j.cksum)) break;               /* else ask again */
            j.cksum = 0;
            if (feof(in)) break;
        }
        int any = 1;
        run_window(&im, &j, off, j.kb, prefix, 1, &any);
        u64 step = (u64)j.kb * 1024 * j.I * 8;
        if (!(im.n && im.hi > off / 8 + (u64)j.kb * 1024 * j.I)) break;    /* all written */
        ans = getl("\nProcess data at another offset? (A=Auto) [N]:", "n");
        if (toupper((unsigned char)*ans) == 'A') {
            for (off += step; off / 8 < im.hi; off += step) {
                run_window(&im, &j, off, j.kb, prefix, 0, &any);
                if (!any) break;
            }
            break;
        } else if (toupper((unsigned char)*ans) == 'Y') {
            char p2[100]; sprintf(p2, "\nEnter new Eprom offset [%lX]: ", (unsigned long)((off + step) / unit));
            ans = getl(p2, "");
            off = *ans ? strtoull(ans, 0, 16) * unit : off + step;
            continue;
        }
        break;
    }
    save_pat();
    return 0;
}
