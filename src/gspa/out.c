/* gspa: COFF object writer and driver.  GPL-2.0-or-later */
#include "gspa.h"
#include <time.h>

extern char **g_files; extern int *g_filepos; extern int g_nfiles;
extern int g_sechg[64]; extern int g_szimm; extern int g_szchg; static int g_szchg_get(void) { int v = g_szchg; g_szchg = 0; return v; }
extern int g_changed; extern char *g_filename; extern char *g_incdirs[16]; extern int g_nincdirs;
int g_quiet, g_listing, g_symtab;
static const char *g_srcname;

typedef struct { char name[8]; u32 val; int scn; u16 typ; u8 cls, naux; u8 aux[18]; char *longname; } OSym;
static OSym *osyms; static int nosyms, caposyms;
static Str strtab;

static OSym *osym_add(const char *name, u32 val, int scn, u8 cls, u8 naux) {
    if (nosyms == caposyms) { caposyms = caposyms ? caposyms * 2 : 256; osyms = xrealloc(osyms, caposyms * sizeof *osyms); }
    OSym *o = &osyms[nosyms++]; memset(o, 0, sizeof *o);
    o->val = val; o->scn = scn; o->cls = cls; o->naux = naux;
    size_t n = strlen(name);
    if (n <= 8) memcpy(o->name, name, n); else o->longname = xstrdup(name);
    return o;
}

static unsigned ti_hash(const char *s) {   /* TI: signed 32-bit h = h*2 + c; |h| % 211 */
    uint32_t h = 0; for (; *s; s++) h = h * 2 + (unsigned char)*s;
    int32_t sh = (int32_t)h; uint32_t m = sh < 0 ? (uint32_t)0 - h : h;
    return m % 211;
}

static int cmp_hash(const void *a, const void *b) {
    const Sym *x = *(Sym *const *)a, *y = *(Sym *const *)b;
    unsigned hx = ti_hash(x->name), hy = ti_hash(y->name);
    if (hx != hy) return hx < hy ? -1 : 1;
    return y->order - x->order;     /* chains insert at head: newest first */
}

static void w16(FILE *f, unsigned v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); }
static void w32(FILE *f, u32 v) { w16(f, v & 0xffff); w16(f, v >> 16); }

static void add_file(int k) {
    OSym *o = osym_add(".file", 0, -2, 0x67, 1);
    const char *fn = g_nfiles ? g_files[k] : g_srcname;
    /* the original runs the text through a DOS path splitter: keep what follows the last / \ or :,
       add '.' when there is no extension, and keep 14 characters */
    for (const char *q = fn; *q; q++) if (*q == '/' || *q == '\\' || *q == ':') fn = q + 1;
    char fbuf[300]; snprintf(fbuf, sizeof fbuf, "%s%s", fn, strchr(fn, '.') ? "" : ".");
    size_t l = strlen(fbuf); if (l > 14) l = 14; memcpy(o->aux, fbuf, l);
}

static int cmp_dseq(const void *a, const void *b) {
    const Sym *x = *(Sym *const *)a, *y = *(Sym *const *)b;
    return x->dpos != y->dpos ? x->dpos - y->dpos : x->dseq - y->dseq;
}

void coff_write(const char *path) {
    /* sections to emit: the three defaults, then named */
    int ns = nsects;
    /* symbol table */
    nosyms = 0; st_init(&strtab);
    int nfiles = g_nfiles ? g_nfiles : 1, nextfile = 0;
    do add_file(nextfile++); while (!g_symtab && nextfile < nfiles);   /* -s: later ones go among the symbols */
    /* local symbols, in the order they were defined: .label ones always, with -s every one.
       Global constants move up here under -s; global labels stay with the other globals. */
    Sym **locs = xmalloc((nsyms_total + 1) * sizeof *locs); int nl = 0;
    for (int i = 0; i < nsyms_total; i++) {
        Sym *s = sym_order[i];
        if (!s->is_def || (s->name[0] == '$' && isdigit((unsigned char)s->name[1]) && (!s->name[2] || s->name[2] == '?'))   /* $n local label */) continue;
        if (s->nosym) continue;
        if (s->kind == SY_LABEL ? !s->is_glob && (g_symtab || s->dotlabel) : s->kind == SY_EQU && g_symtab && !s->nosym) locs[nl++] = s;
    }
    qsort(locs, nl, sizeof *locs, cmp_dseq);
    for (int i = 0; i < nl; i++) {
        Sym *s = locs[i];
        while (nextfile < nfiles && g_filepos[nextfile] < s->dpos) add_file(nextfile++);
        if (s->kind == SY_LABEL) osym_add(s->name, (u32)s->val, s->sect + 1, s->dotlabel ? 20 : 6, 0);
        else if (s->alias) osym_add(s->name, (u32)s->val, -50, s->is_glob ? 2 : 3, 0);   /* -50: as the original */
        else if (s->rel) osym_add(s->name, (u32)s->val, s->sect + 1, s->is_glob ? 2 : 3, 0);
        else osym_add(s->name, (u32)(s->is_tag ? s->tagsize : s->val), -1, s->is_glob ? 2 : 3, 0)->typ = 4;
        s->outidx = nosyms - 1;
    }
    while (nextfile < nfiles) add_file(nextfile++);
    for (int i = 0; i < ns; i++) {
        OSym *o = osym_add(sects[i].name, 0, i + 1, 3, 1);
        sects[i].symidx = nosyms - 1;
        u32 sz = (u32)sects[i].bits; memcpy(o->aux, &sz, 4);
        u16 nr = (u16)sects[i].nrel; memcpy(o->aux + 4, &nr, 2);
    }
    /* global symbols: defs first, then refs, each in TI hash order */
    Sym **defs = xmalloc((nsyms_total + 1) * sizeof *defs), **refs = xmalloc((nsyms_total + 1) * sizeof *refs);
    int nd = 0, nr_ = 0;
    for (int i = 0; i < nsyms_total; i++) {
        Sym *s = sym_order[i];
        if (s->is_glob && s->is_def) { if (!(g_symtab && s->kind == SY_EQU)) defs[nd++] = s; }
        else if ((s->is_ref || s->undef_used) && !s->is_def) refs[nr_++] = s;
    }
    qsort(defs, nd, sizeof *defs, cmp_hash); qsort(refs, nr_, sizeof *refs, cmp_hash);
    for (int i = 0; i < nd; i++) {
        Sym *s = defs[i];
        if (s->kind == SY_LABEL) { osym_add(s->name, (u32)s->val, s->sect + 1, s->dotlabel ? 21 : 2, 0); }
        else if (s->rel) osym_add(s->name, (u32)s->val, s->sect + 1, 2, 0);
        else { OSym *a = osym_add(s->name, (u32)s->val, -1, 2, 0); a->typ = 4; }
        s->outidx = nosyms - 1;
    }
    for (int i = 0; i < nr_; i++) { Sym *s = refs[i]; osym_add(s->name, 0, 0, 2, 0); s->outidx = nosyms - 1; }
    int nsyms_out = 0; for (int i = 0; i < nosyms; i++) nsyms_out += 1 + osyms[i].naux;
    /* fix symbol indices to account for aux entries */
    {
        int idx = 0; int *map = xmalloc(nosyms * sizeof(int));
        for (int i = 0; i < nosyms; i++) { map[i] = idx; idx += 1 + osyms[i].naux; }
        for (int i = 0; i < nl; i++) locs[i]->outidx = map[locs[i]->outidx];
        for (int i = 0; i < ns; i++) sects[i].symidx = map[sects[i].symidx];
        for (int i = 0; i < nd; i++) defs[i]->outidx = map[defs[i]->outidx];
        for (int i = 0; i < nr_; i++) refs[i]->outidx = map[refs[i]->outidx];
        free(map);
    }
    /* string table offsets */
    st_putn(&strtab, "\0\0\0\0", 4);
    u32 *stroff = xcalloc(nosyms, sizeof(u32));
    for (int i = 0; i < nosyms; i++) if (osyms[i].longname) { stroff[i] = (u32)strtab.n; st_puts(&strtab, osyms[i].longname); st_putc(&strtab, 0); }
    u32 stsz = (u32)strtab.n; memcpy(strtab.s, &stsz, 4);

    FILE *f = fopen(path, "wb");
    if (!f) { printf(">> Cannot open object file : %s\n", path); exit(1); }
    /* layout */
    u32 off = 20 + 40 * ns;
    u32 *scnptr = xcalloc(ns, 4), *relptr = xcalloc(ns, 4);
    for (int i = 0; i < ns; i++) {
        if (!sects[i].is_bss && sects[i].bits) { scnptr[i] = off; off += (u32)((sects[i].bits + 7) / 8); }
    }
    for (int i = 0; i < ns; i++) if (sects[i].nrel) { relptr[i] = off; off += 10 * sects[i].nrel; }
    u32 symptr = off;
    w16(f, 0x90); w16(f, ns); w32(f, (u32)time(NULL)); w32(f, symptr); w32(f, nsyms_out); w16(f, 0); w16(f, g_v20 ? 0x120 : 0x110);      /* F_GSP34010 / F_GSP34020 */
    for (int i = 0; i < ns; i++) {
        char nm[8] = { 0 }; memcpy(nm, sects[i].name, strnlen(sects[i].name, 8)); fwrite(nm, 1, 8, f);
        w32(f, 0); w32(f, 0); w32(f, (u32)sects[i].bits); w32(f, scnptr[i]); w32(f, relptr[i]); w32(f, 0);
        w16(f, sects[i].nrel); w16(f, 0); w32(f, sects[i].flags);
    }
    for (int i = 0; i < ns; i++) if (scnptr[i]) fwrite(sects[i].data, 1, (size_t)((sects[i].bits + 7) / 8), f);
    for (int i = 0; i < ns; i++)
        for (int k = 0; k < sects[i].nrel; k++) {
            Reloc *r = &sects[i].rel[k]; u32 sidx;
            if (r->tsym) sidx = (u32)r->tsym->outidx;
            else if (r->lab) sidx = (u32)r->lab->outidx;          /* a .label is relocated by its own symbol */
            else if (r->tsect == i) sidx = 0xffff;
            else sidx = (u32)sects[r->tsect].symidx;
            w32(f, r->vaddr); w32(f, sidx); w16(f, r->type);
        }
    for (int i = 0; i < nosyms; i++) {
        OSym *o = &osyms[i];
        if (o->longname) { w32(f, 0); w32(f, stroff[i]); } else fwrite(o->name, 1, 8, f);
        w32(f, o->val); w16(f, (unsigned)o->scn & 0xffff); w16(f, o->typ); fputc(o->cls, f); fputc(o->naux, f);
        if (o->naux) fwrite(o->aux, 1, 18, f);
    }
    if (strtab.n > 4) fwrite(strtab.s, 1, strtab.n, f);
    fclose(f);
}

static const char *g_srcpath;

/* value of 'n' bits (n <= 32) at bit offset 'at' of section data */
static u32 sec_bits(const Section *sc, u64 at, int n) {
    u32 v = 0;
    for (int i = 0; i < n; i++) { u64 b = at + i; if ((sc->data[b >> 3] >> (b & 7)) & 1) v |= 1u << i; }
    return v;
}
static char reloc_mark(const Section *sc, u64 at, int n) {
    for (int k = 0; k < sc->nrel; k++) {
        const Reloc *r = &sc->rel[k];
        if (r->vaddr >= at && r->vaddr < at + n) {
            if (r->tsym) return '!';
            return r->tsect == 0 ? '\'' : r->tsect == 1 ? '"' : sects[r->tsect].is_bss ? '-' : '+';
        }
    }
    return ' ';
}
static void list_expand(FILE *f, const char *t) {      /* tabs to 8-column stops, relative to the source column; 132 columns max */
    int col = 0;
    for (; *t && *t != '\r' && *t != '\n' && *t != 0x1a; t++) {
        if (*t == '\t') { do { if (28 + col < 132) fputc(' ', f); col++; } while (col % 8); }
        else { if (28 + col < 132) fputc(*t, f); col++; }
    }
    fputc('\n', f);
}
static int is_imm32_op(const char *op, const char *args) {
    static const char *m[] = { "movi", "addi", "subi", "cmpi", "andi", "andni", "ori", "xori", "calla", "jauc", NULL };
    for (int i = 0; m[i]; i++) if (!strcasecmp(op, m[i])) return 1;
    if (strchr(args, '@')) return 1;
    if (!strncasecmp(op, "ja", 2)) return 1;
    return 0;
}

extern long long g_end_pad;
static int lst_rows, lst_page = 1; static char lst_title[128], lst_stamp[64];
static void row_start(FILE *f) {      /* 60-line pages: 5 header lines + 55 rows */
    if (lst_rows == 55) {
        lst_page++; lst_rows = 0;
        fprintf(f, "%s%s     %s\n Copyright (c) 1985-1991  Texas Instruments Incorporated \n\n%-69sPAGE %4d\n\n", lst_page > 1 ? "\f" : "", "TMS340 COFF Macro Assembler Version 6.10", lst_stamp, lst_title, lst_page);
    }
    lst_rows++;
}

/* diagnostics under a listing line, each pointing back at the one before it */
static int lst_lasterr;
static char **undef_names; static int nundef;
static void list_diag(FILE *f, int line, const char *msg) {
    row_start(f); fprintf(f, " *********  %s\n", msg);
    if (lst_lasterr) { row_start(f); fprintf(f, "LAST ERROR AT  %d\n", lst_lasterr); }
    lst_lasterr = line;
}

/* size in bits of one value of a data directive, 0 if it is not one; *lim: the .option that cuts it short */
static int data_unit(const char *op, int *lim) {
    static const struct { const char *n; int bits, lim; } t[] = {
        { ".byte", 8, LIM_BYTE }, { ".string", 8, LIM_STRING }, { ".word", 16, LIM_WORD }, { ".long", 32, LIM_LONG },
        { ".int", 32, LIM_LONG }, { ".float", 32, LIM_LONG }, { ".double", 32, 0 }, { NULL, 0, 0 } };
    for (int i = 0; t[i].n; i++) if (!strcasecmp(op, t[i].n)) { *lim = t[i].lim; return t[i].bits; }
    return 0;
}

static void list_value(FILE *f, int bits, u32 v, char mk) {
    if (bits == 8) fprintf(f, "       %02x%c ", v, mk);
    else if (bits == 16) fprintf(f, "     %04x%c ", v, mk);
    else fprintf(f, " %08x%c ", v, mk);
}

void list_write(const char *path) {
    FILE *f = fopen(path, "w+");
    if (!f) return;
    time_t t = time(NULL); strftime(lst_stamp, sizeof lst_stamp, "%a %b %d %H:%M:%S %Y", localtime(&t));
    lst_rows = 55; lst_page = 0; lst_title[0] = 0;
    int ended = 0, tpos = 0;
    lst_lasterr = 0;
    for (int r = 0; r < nlrecs && !ended; r++) {
        const LRec *lr = &lrecs[r];
        const char *line = lr->text;
        int nl = lr->line;
        Stmt *st = lr->stmt >= 0 && lr->stmt < nstmts ? &stmts[lr->stmt] : NULL;
        const char *msg = st && st->diag ? st->diag : lr->diag;
        {   /* .title statements (including those from included files) take effect from the next page on */
            int lim = nstmts;
            for (int k = r + 1; k < nlrecs && k <= r + 200; k++) if (lrecs[k].stmt >= 0) { lim = lrecs[k].stmt; break; }
            while (tpos < lim) {
                Stmt *ts = &stmts[tpos++];
                if (ts->op && !strcasecmp(ts->op, ".title") && ts->args) {
                    const char *q = ts->args; char *d = lst_title; if (*q == '"' || *q == '\'') q++;
                    while (*q && *q != '"' && *q != '\'' && d < lst_title + 100) *d++ = *q++;
                    *d = 0;
                }
            }
            const char *q = line; if (!isspace((unsigned char)*q)) { while (*q && !isspace((unsigned char)*q)) q++; }
            while (*q == ' ' || *q == '\t') q++;
            if (!strncasecmp(q, ".title", 6) && isspace((unsigned char)q[6])) continue;
            if (!strncasecmp(q, ".page", 5) && !isalnum((unsigned char)q[5])) { lst_rows = 55; continue; }
        }
        row_start(f);
        if (lr->depth) fprintf(f, "%-8d", lr->depth); else fprintf(f, "%8d", nl);
        if (lr->call && st) { fprintf(f, " %08x%11s", (unsigned)st->addr, ""); list_expand(f, line); if (msg) list_diag(f, nl, msg); continue; }
        {   /* the .end line is the last one listed */
            const char *q = line; if (!isspace((unsigned char)*q) && *q != '*' && *q != ';') { while (*q && !isspace((unsigned char)*q)) q++; }
            while (*q == ' ' || *q == '\t') q++;
            if (!lr->depth && !strncasecmp(q, ".end", 4) && !isalnum((unsigned char)q[4]) && q[4] != '.' && q[4] != '_') ended = 1;
        }
        if (ended && g_end_pad >= 0) { fprintf(f, " %08x%11s", (unsigned)g_end_pad, ""); list_expand(f, line); continue; }
        if (!st || (!st->op && !st->label)) {
            /* NAME .set/.equ a13 : register alias (handled by the preprocessor) */
            const char *p = line; while (*p && !isspace((unsigned char)*p) && *p != ';') p++;
            if (p > line && !isspace((unsigned char)line[0])) {
                while (*p == ' ' || *p == '\t') p++;
                if (!strncasecmp(p, ".set", 4) || !strncasecmp(p, ".equ", 4) || !strncasecmp(p, "set", 3) || !strncasecmp(p, "equ", 3)) {
                    p += (*p == '.' ? 4 : 3); while (*p == ' ' || *p == '\t') p++;
                    if ((p[0] == 'a' || p[0] == 'A' || p[0] == 'b' || p[0] == 'B') && isdigit((unsigned char)p[1]) && !isalnum((unsigned char)p[2 + isdigit((unsigned char)p[2])])) {
                        int n = atoi(p + 1); fprintf(f, "              %04x  ", (unsigned)(n + ((p[0] | 32) == 'b' ? 16 : 0))); list_expand(f, line);
                        if (msg) list_diag(f, nl, msg);
                        continue;
                    }
                }
            }
            fprintf(f, "%20s", ""); list_expand(f, line); if (msg) list_diag(f, nl, msg); continue;
        }
        if (st->in_struct) { fprintf(f, "          %08x  ", (unsigned)st->soff); list_expand(f, line); if (msg) list_diag(f, nl, msg); continue; }
        if (st->op && (!strcasecmp(st->op, ".mmsg") || !strcasecmp(st->op, ".wmsg") || !strcasecmp(st->op, ".emsg"))) {
            fprintf(f, "%20s", ""); list_expand(f, line);
            const char *a = st->args ? st->args : ""; int len = 0;
            if (*a == '"') { a++; len = (int)strcspn(a, "\""); }
            row_start(f); fprintf(f, " ********* USER %s  -  %.*s\n", tolower((unsigned char)st->op[1]) == 'm' ? "MESSAGE" : tolower((unsigned char)st->op[1]) == 'w' ? "WARNING" : "ERROR", len, a);
            if (tolower((unsigned char)st->op[1]) != 'm') {
                if (lst_lasterr) { row_start(f); fprintf(f, "LAST ERROR AT  %d\n", lst_lasterr); }
                lst_lasterr = nl;
            }
            continue;
        }
        int isequ = st->op && (!strcasecmp(st->op, ".equ") || !strcasecmp(st->op, ".set") || !strcasecmp(st->op, "equ") || !strcasecmp(st->op, "set"));
        if (isequ && st->label) {
            Sym *s = sym_find(st->label);
            if (s) {
                char mk = ' ';
                if (s->rel) mk = s->sect == 0 ? '\'' : s->sect == 1 ? '"' : sects[s->sect].is_bss ? '-' : '+';
                else if (s->alias) mk = '!';
                if (s->val >= -0x8000 && s->val < 0x10000) fprintf(f, "              %04x%c ", (unsigned)s->val & 0xffff, mk); else fprintf(f, "          %08x%c ", (unsigned)s->val, mk);
                list_expand(f, line); if (msg) list_diag(f, nl, msg); continue;
            }
        }
        if (!st->op && !st->label) { fprintf(f, "%20s", ""); list_expand(f, line); continue; }
        const Section *sc = &sects[st->sect];
        int has_addr = st->sect >= 0 && !(st->op && (!strcasecmp(st->op, ".end") || !strcasecmp(st->op, ".tag") || !strncasecmp(st->op, ".include", 8) || !strncasecmp(st->op, ".copy", 5) || !strcasecmp(st->op, ".width") || !strcasecmp(st->op, ".option") || !strcasecmp(st->op, ".file") || !strcasecmp(st->op, ".def") || !strcasecmp(st->op, ".ref") || !strcasecmp(st->op, ".globl") || !strcasecmp(st->op, ".global") || !strcasecmp(st->op, ".title") || !strcasecmp(st->op, ".mnolist") || !strcasecmp(st->op, ".mlist") || !strcasecmp(st->op, ".list") || !strcasecmp(st->op, ".nolist") || !strncasecmp(st->op, ".asg", 4) || !strncasecmp(st->op, ".eval", 5) || !strncasecmp(st->op, ".if", 3) || !strncasecmp(st->op, ".else", 5) || !strncasecmp(st->op, ".endif", 6) || !strncasecmp(st->op, ".macro", 6) || !strncasecmp(st->op, ".endm", 5) || !strncasecmp(st->op, ".loop", 5) || !strncasecmp(st->op, ".endloop", 8) || !strncasecmp(st->op, ".var", 4) || !strncasecmp(st->op, ".break", 6) || !strncasecmp(st->op, ".mexit", 6))) && !(st->op && (st->label == NULL) && st->op[0] == '.' && st->size == 0 && strncasecmp(st->op, ".text", 5) && strncasecmp(st->op, ".data", 5) && strncasecmp(st->op, ".bss", 4) && strncasecmp(st->op, ".sect", 5) && strncasecmp(st->op, ".even", 5) && strncasecmp(st->op, ".align", 6));
        if (!has_addr || (msg && !strcmp(msg, "INVALID OPCODE"))) { fprintf(f, "%20s", ""); list_expand(f, line); if (msg) list_diag(f, nl, msg); continue; }
        u64 addr = st->addr;
        if (st->op && !strcasecmp(st->op, ".bss") && st->args) {      /* shows the allocated symbol's address */
            char nm[128]; int k = 0; const char *a = st->args; while (*a && *a != ',' && !isspace((unsigned char)*a) && k < 127) nm[k++] = *a++; nm[k] = 0;
            Sym *bs = sym_find(nm); if (bs) addr = (u64)bs->val;
        }
        if (st->op && (!strcasecmp(st->op, ".text") || !strcasecmp(st->op, ".data") || !strncasecmp(st->op, ".sect", 5))) {   /* address of the section just entered */
            int idx = (int)(st - stmts); if (idx + 1 < nstmts) addr = stmts[idx + 1].addr; else addr = 0;
        }
        if (st->op && !strcasecmp(st->op, ".align")) { fprintf(f, "%20s", ""); list_expand(f, line); continue; }
        if (st->op && !strcasecmp(st->op, ".even")) { fprintf(f, " %08x%11s", (unsigned)(st->addr + st->size), ""); list_expand(f, line); continue; }
        fprintf(f, " %08x", (unsigned)addr);
        if (st->op && (!strcasecmp(st->op, ".space") || !strcasecmp(st->op, ".bes"))) {      /* no value; .bes is labelled at its end */
            if (!strcasecmp(st->op, ".bes")) { fseek(f, -8, SEEK_CUR); fprintf(f, "%08x", (unsigned)(st->addr + st->size)); }
            fprintf(f, "%11s", ""); list_expand(f, line); if (msg) list_diag(f, nl, msg); continue;
        }
        if (!st->size || sc->is_bss || (st->op && (!strcasecmp(st->op, ".text") || !strcasecmp(st->op, ".data") || !strncasecmp(st->op, ".sect", 5) || !strncasecmp(st->op, ".usect", 6)))) { fprintf(f, "%11s", ""); list_expand(f, line); if (msg) list_diag(f, nl, msg); continue; }
        /* first value */
        int dir = st->op && st->op[0] == '.';
        int lim = 0, unit = dir ? data_unit(st->op, &lim) : 0;
        int width = unit ? unit : dir && st->size > 16 ? 32 : 16;
        int first_bits = (u64)width > st->size ? (int)st->size : width;
        char mk0 = (msg && strstr(msg, "IDENTIFIER")) || (unit && width != 32) ? ' ' : reloc_mark(sc, st->addr, first_bits);
        list_value(f, width, sec_bits(sc, st->addr, first_bits), mk0);
        list_expand(f, line);
        if (unit && !(lr->limit & lim))       /* one line for each further value */
            for (u64 at = st->addr + unit, end = st->addr + st->size; at + unit <= end; at += unit) {
                row_start(f); fprintf(f, "%8s %08x", "", (unsigned)at);
                list_value(f, unit, sec_bits(sc, at, unit), reloc_mark(sc, at, unit)); fprintf(f, "\n");
            }
        if (!dir) {
            int imm32 = is_imm32_op(st->op, st->args ? st->args : "");
            u64 at = st->addr + first_bits, end = st->addr + st->size;
            while (at < end) {
                int n = (imm32 && end - at >= 32) ? 32 : 16;
                for (int k = 0; k < sc->nrel; k++) { const Reloc *r = &sc->rel[k]; if (r->vaddr == at && (r->type == 021) && end - at >= 32) { n = 32; break; } }
                u32 w = sec_bits(sc, at, n); char m2 = reloc_mark(sc, at, n);
                row_start(f);
                if (n == 32) fprintf(f, "%8s %08x %08x%c \n", "", (unsigned)at, w, m2);
                else fprintf(f, "%8s %08x     %04x%c \n", "", (unsigned)at, w, m2);
                at += n;
            }
        }
        if (msg) list_diag(f, nl, msg);
    }
    if (nundef) {      /* on a page of its own */
        lst_rows = 55; row_start(f); fprintf(f, "The following symbols are undefined:\n");
        for (int i = 0; i < nundef; i++) { row_start(f); fprintf(f, "  %s\n", undef_names[i]); }
    }
    row_start(f); fprintf(f, "\n");
    if (g_errors) fprintf(f, " %d %s, ", g_errors, g_errors == 1 ? "Error" : "Errors"); else fprintf(f, " No Errors, ");
    if (g_warnings) fprintf(f, "%d %s\n", g_warnings, g_warnings == 1 ? "Warning" : "Warnings"); else fprintf(f, " No Warnings\n");
    fclose(f);
}

static char *with_ext(const char *name, const char *ext, int force) {
    const char *b = name, *dot = NULL;
    for (const char *p = name; *p; p++) { if (*p == '/' || *p == '\\' || *p == ':') b = p + 1; if (*p == '.') dot = p; }
    if (dot && dot >= b && !force) return xstrdup(name);
    size_t n = dot && dot >= b ? (size_t)(dot - name) : strlen(name);
    char *r = xmalloc(n + strlen(ext) + 2); memcpy(r, name, n); r[n] = '.'; strcpy(r + n + 1, ext); return r;
}

int g_oldhex;
int g_icase;

static const char help[] =
    "gspa - TMS34010/34020 assembler (replaces GSPA.EXE 6.10)\n"
    "\n"
    "usage: gspa [options] source [object [listing]]\n"
    "\n"
    "  source     assembler source; \".asm\" is added if it has no extension\n"
    "  object     COFF object to write (default: source name with .obj)\n"
    "  listing    listing to write when -l is given (default: source name with .lst)\n"
    "\n"
    "options:\n"
    "  -v10       assemble for the TMS34010\n"
    "  -v20       assemble for the TMS34020 (default)\n"
    "  -l         write a listing file\n"
    "  -s         put all defined symbols in the object file, not just the global ones\n"
    "  -i DIR     also search DIR for .include and .copy files (up to 16)\n"
    "  -q         quiet: print only errors and warnings\n"
    "  -h         accept old-style hex literals, >803F\n"
    "  -c         ignore the case of symbols; they are written in upper case\n"
    "  -dNAME[=N] define the symbol NAME (decimal N, default 1)\n"
    "  -x         warns: the cross-reference listing is not supported\n"
    "  -a, -e     not supported (absolute listing, big-endian output)\n"
    "  /?, -?     show this help (also --help, or no arguments)\n"
    "\n"
    "Other options are ignored, as by the original.\n";

int g_v20 = 1;   /* TMS34020 instructions allowed: the original defaults to -v20, -v10 selects the TMS34010 */

int main(int argc, char **argv) {
    const char *pos[3] = { 0, 0, 0 }; int npos = 0;
    const char *defs[64]; int ndefs = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "/?") || !strcmp(a, "-?") || !strcmp(a, "--help")) { fputs(help, stdout); return 0; }
        if (a[0] == '-' && a[1]) {
            switch (tolower((unsigned char)a[1])) {
            case 'l': g_listing = 1; break;
            case 's': g_symtab = 1; break;
            case 'q': g_quiet = 1; break;
            case 'h': g_oldhex = 1; break;
            case 'i': if (g_nincdirs < 16) g_incdirs[g_nincdirs++] = xstrdup(a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : "")); break;
            case 'c': g_icase = 1; break;
            case 'd': if (a[2] && ndefs < 64) defs[ndefs++] = a + 2; break;
            case 'a': fprintf(stderr, ">> absolute listings (-a) are not supported\n"); return 1;
            case 'e': fprintf(stderr, ">> big-endian output (-e) is not supported\n"); return 1;
            case 'x': fprintf(stderr, ">> warning: no cross-reference listing (-x is not supported)\n"); break;
            case 'v': if (!strcmp(a + 2, "10")) g_v20 = 0; else if (!strcmp(a + 2, "20")) g_v20 = 1; break;
            default: break;
            }
        } else if (npos < 3) pos[npos++] = a;
    }
    if (!npos) { fprintf(stderr, "%s", help); return 2; }
    char *src = with_ext(pos[0], "asm", 0);
    char *obj = pos[1] ? with_ext(pos[1], "obj", 0) : with_ext(pos[0], "obj", 1);
    char *lst = pos[2] ? with_ext(pos[2], "lst", 0) : with_ext(pos[0], "lst", 1);
    { const char *base = strrchr(pos[0], '/'); const char *bs = strrchr(pos[0], '\\'); if (bs > base) base = bs; base = base ? base + 1 : pos[0];
      if (strchr(base, '.')) g_srcname = pos[0]; else { char *nn = xmalloc(strlen(pos[0]) + 5); sprintf(nn, "%s.asm", pos[0]); g_srcname = nn; } }
    g_srcpath = src;
    if (!g_quiet) printf("TMS340 COFF Macro Assembler Version 6.10\nCopyright (c) 1985-1991  Texas Instruments Incorporated \n");
    if (!g_quiet) printf(" PASS 1\n");
    for (int i = 0; i < ndefs; i++) {          /* after the loop: -c may follow -d */
        char *name = xstrdup(defs[i]), *eq = strchr(name, '=');
        if (eq) *eq++ = 0;
        /* the value is a plain decimal number (as atoi reads it); anything else, or none, is 1 */
        sym_predefine(name, eq && isdigit((unsigned char)*eq) ? atol(eq) : 1);
    }
    pre_run(src);
    int sec_last[64] = { 0 };
    for (int it = 0; it < 64; it++) {
        walk(0);
        g_szchg_get(); g_szimm = 0;
        for (int q = 0; q < nsects && q < 64; q++) if (g_sechg[q] > 0 && it >= 1) sec_last[q] = it;
        memset(g_sechg, 0, sizeof g_sechg);
        if (it > 0 && !g_changed) break;
    }
    { int k = 0; extern int g_secjmp[64];
      for (int q = 0; q < nsects && q < 64; q++) if (g_secjmp[q]) {
          int L = sec_last[q], n = L + 1;
          for (int j = 0; j < n; j++) if (!g_quiet) printf(" PASS 1.%d ON SECTION %-8s\n", ++k, sects[q].name);
      } }
    if (!g_quiet) printf(" PASS 2\n");
    walk(1);
    /* undefined symbols (reported when errors were found), in symbol-table hash order, newest first */
    if (g_errors) {
        Sym **u = xcalloc(nsyms_total + 1, sizeof *u); int nu = 0;
        for (int i = 0; i < nsyms_total; i++) if (sym_order[i]->undef_err && !sym_order[i]->is_def) u[nu++] = sym_order[i];
        for (int i = 1; i < nu; i++) { Sym *x = u[i]; int j = i - 1;
            while (j >= 0 && (ti_hash(u[j]->name) > ti_hash(x->name) || (ti_hash(u[j]->name) == ti_hash(x->name) && u[j]->order < x->order))) { u[j + 1] = u[j]; j--; }
            u[j + 1] = x; }
        if (nu) { printf("The following symbols are undefined:\n"); for (int i = 0; i < nu; i++) printf("  %.*s\n", u[i]->name[0] == '$' ? (int)strcspn(u[i]->name, "?") : (int)strlen(u[i]->name), u[i]->name);
            undef_names = xcalloc(nu, sizeof *undef_names);
            for (int i = 0; i < nu; i++) undef_names[nundef++] = xstrndup(u[i]->name, u[i]->name[0] == '$' ? strcspn(u[i]->name, "?") : strlen(u[i]->name)); }
        free(u);
    }
    if (g_quiet && !g_errors && !g_warnings) { coff_write(obj); if (g_listing) list_write(lst); return 0; }
    printf("\n");
    if (g_errors) printf(" %d %s, ", g_errors, g_errors == 1 ? "Error" : "Errors"); else printf(" No Errors, ");
    if (g_warnings) printf("%d %s\n", g_warnings, g_warnings == 1 ? "Warning" : "Warnings"); else printf(" No Warnings\n");
    if (g_errors) { printf("\nErrors in source - Assembler Aborted\n\n"); if (g_listing) list_write(lst); return 1; }
    coff_write(obj);
    if (g_listing) list_write(lst);
    return 0;
}
