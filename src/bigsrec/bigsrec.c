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
 * Addresses are bit addresses (TMS340), exactly as in the original.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>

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
typedef struct { Extent *e; int n, cap; u64 lo, hi; } Image;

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
    if (n >= 2 && rd16(d) == 0x90 && !ends(name, ".mot")) { printf("a COFF file.\n"); r = load_coff(im, d, n, name); }
    else if (ends(name, ".irw") || ends(name, ".lod")) { printf("a Raw Image file.\n"); r = load_irw(im, d, n); }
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

/* image bytes -> window */
static void fill_window(const Image *im, u64 base, u8 *win, u64 wlen, u8 fill, int *any) {
    memset(win, fill, wlen);
    *any = 0;
    for (int k = 0; k < im->n; k++) {
        const Extent *x = &im->e[k];
        if (x->addr + x->len <= base || x->addr >= base + wlen) continue;
        u64 s = x->addr < base ? base : x->addr;
        u64 e = x->addr + x->len > base + wlen ? base + wlen : x->addr + x->len;
        memcpy(win + (s - base), x->data + (s - x->addr), e - s);
        *any = 1;
    }
}

static void hex_tag(char *t, u64 offbits, int chipkb, int I) {
    u64 win = (u64)chipkb * 1024 * I;
    int sh = win >= (1u << 20) ? 23 : (chipkb <= 32 ? 16 : 20);
    sprintf(t, "%02x", (unsigned)((offbits >> sh) & 0xff));
}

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

static void write_chip(const u8 *win, u64 wlen, int I, int r, int chipkb, const char *path) {
    char *p = resolve_path(path);
    FILE *f = fopen(p, "wb");
    if (!f) die("cannot open", path);
    u64 n = (u64)chipkb * 1024;
    u8 *buf = malloc(n);
    for (u64 j = 0; j < n; j++) buf[j] = win[j * I + r];
    if (fwrite(buf, 1, n, f) != n) die("error writing out file", NULL);
    fclose(f); free(buf); free(p);
    (void)wlen;
}

typedef struct {
    u64 offset; int fill, I, R; int nin; char *ins[64];
    int kb; char *cksum; char *names[16]; int nnames; int autom; int autom_flag;
} Job;

static void run_window(const Image *im, Job *j, u64 off, int chipkb, char **prefix, int ask, int *any_out) {
    int typed_prev = 1;
    u64 wlen = (u64)chipkb * 1024 * j->I;
    u8 *win = malloc(wlen);
    int any;
    fill_window(im, off / 8, win, wlen, (u8)j->fill, &any);
    any = im->n && im->hi > off / 8;               /* data at or above this offset */
    *any_out = any;
    if (ask && im->n && im->lo < off / 8) printf("** data below offset ignored.\n");
    if (!any) { free(win); printf("** no data in file above that offset\n"); return; }
    char tag[8]; hex_tag(tag, off, chipkb, j->I);
    int r0 = j->R == j->I ? 0 : j->R, r1 = j->R == j->I ? j->I : j->R + 1;
    for (int r = r0; r < r1; r++) {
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
        write_chip(win, wlen, j->I, r, chipkb, defname);
    }
    free(win);
}

static void usage(void) {
    fprintf(stderr,
        "bigsrec - modern replacement for the DOS BIGSREC/SREC ROM splitter\n"
        "  bigsrec <answers.lrn                      learn-file mode (same files as DOS BIGSREC)\n"
        "  bigsrec -b ADDR [options] file...         command-line mode\n"
        "options: -b hexaddr  bit address of EPROM address 0     -f hexbyte  fill (default FF)\n"
        "         -i N  interleave 1/2/4/8..  -r N  remainder (default = all)\n"
        "         -k KB chip size (default smallest pow2 fit; no upper limit)\n"
        "         -n name  output name prefix   -a  auto: continue at next windows\n"
        "         -c part  checksum part number (34010 = GSP; not implemented yet)\n");
    exit(2);
}

int main(int argc, char **argv) {
    Job j; memset(&j, 0, sizeof j);
    j.fill = 0xff; j.I = 1; j.R = 0; j.kb = 0;
    char *cli_name = NULL; int cli = 0, haveR = 0, haveb = 0;
    for (int a = 1; a < argc; a++) {
        char *s = argv[a];
        if (!strcmp(s, "-h") || !strcmp(s, "--help")) usage();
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
            else if (!strcmp(s, "-c")) j.cksum = v;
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
        if (cli_name) prefix[0] = strdup(cli_name);
        u64 span = im.hi - (im.lo > j.offset / 8 ? im.lo : j.offset / 8);
        if (!j.kb) j.kb = pow2kb(span / j.I);
        u64 off = j.offset; int any = 1;
        do {
            run_window(&im, &j, off, j.kb, prefix, 0, &any);
            off += (u64)j.kb * 1024 * j.I * 8;
        } while (j.autom && any && off / 8 < im.hi);
        return 0;
    }

    /* learn-file / interactive mode */
    int c = fgetc(stdin);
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
    u64 off = j.offset;
    for (;;) {
        u64 lo = im.lo * 8 > off ? im.lo : off / 8;
        u64 span = im.n && im.hi > lo ? im.hi - lo : 0;
        int def = pow2kb(span / j.I);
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
        ans = getl("\nChecksum calculation (part number) [0]:", "");
        if (*ans && strcmp(ans, "0")) {
            printf("** checksum calculation (%s) is not implemented in this version; no checksum patched\n", ans);
        }
        int any = 1;
        run_window(&im, &j, off, j.kb, prefix, 1, &any);
        u64 step = (u64)j.kb * 1024 * j.I * 8;
        ans = getl("\nProcess data at another offset? (A=Auto) [N]:", "n");
        if (toupper((unsigned char)*ans) == 'A') {
            for (off += step; off / 8 < im.hi; off += step) {
                run_window(&im, &j, off, j.kb, prefix, 0, &any);
                if (!any) break;
            }
            break;
        } else if (toupper((unsigned char)*ans) == 'Y') {
            char p2[100]; sprintf(p2, "\nEnter new Eprom offset [%lX]: ", (unsigned long)(off + step));
            ans = getl(p2, "");
            off = *ans ? strtoull(ans, 0, 16) : off + step;
            continue;
        }
        break;
    }
    return 0;
}
