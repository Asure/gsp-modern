/*
 * preasm - local "#label" preprocessor for the Midway/Williams TMS340x0 sources.
 *
 * GSPA does not accept '#' in symbol names.  The games use "#name" for names
 * that are private to a block of code; blocks start at lines beginning "#*".
 * This is a native port of preasm.ps1 (github.com/Asure/midway-preasm-powershell)
 * with the same idea - every "#name" becomes a block-unique symbol - plus:
 *   - a label defined more than once in a block: each use takes the nearest one
 *   - a use of a name that another block defines follows that definition
 *   - definitions inside ".if 0" are ignored by code outside it
 *   - strings and comments are not touched, tags are repeatable
 *   - no lines are removed, so listing line numbers match the source
 *
 * It also rewrites the old TI hex prefix, ">803F" -> "0803Fh", which GSPA 6.10
 * rejects but the game sources still use.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    size_t pos;         /* offset of the '#' in the file */
    int len;            /* name length, without '#' */
    int line, block;
    int def;            /* 0 = use, 1 = label, 2 = symbol (.asg, .bss, ...) */
    int copy;           /* label: nth definition of this name in its block */
    int dead;           /* inside ".if 0" */
} Ref;

static Ref *refs;
static size_t nref, cref;
static char *src;

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) { fputs("preasm: out of memory\n", stderr); exit(1); }
    return p;
}

static int isname(int c) { return isalnum((unsigned char)c) || c == '_'; }

/* directives and macros whose operand names the symbol they create */
static int defines(const char *s, size_t n)
{
    static const char *const words[] = {
        "SUBR", "SUBRP", "STRUCTPD", "BSS", "BSSX", ".BSS", ".USECT",
        "BYTE", "WORD", "LONG", "LABEL", NULL
    };
    for (int i = 0; words[i]; i++) {
        const char *w = words[i];
        size_t k = 0;
        while (k < n && w[k] && toupper((unsigned char)s[k]) == w[k]) k++;
        if (k == n && !w[k]) return 1;
    }
    return 0;
}

typedef struct { size_t pos; int len; } Hex;
static Hex *hexes;
static size_t nhex, chex;

/* is the '>' at i a hex prefix rather than a comparison or shift? */
static int hexprefix(size_t arg, size_t i, size_t e)
{
    if (i < arg || i + 1 >= e || !isxdigit((unsigned char)src[i + 1])) return 0;
    if (i == arg) return 1;
    size_t p = i;
    while (p > arg && (src[p - 1] == ' ' || src[p - 1] == '\t')) p--;
    return p > arg && strchr(",([@+-*/|&~^=!<", src[p - 1]) != NULL;
}

/* nesting of ".if", and the level at which a literal ".if 0" switched code off */
static int iflevel, offlevel;

static void conditional(const char *op, size_t n, const char *arg, size_t left)
{
    if (n == 3 && !strncmp(op, ".if", 3)) {
        iflevel++;
        if (!offlevel && left && arg[0] == '0' && (left == 1 || !isname(arg[1]))) offlevel = iflevel;
    } else if (n == 5 && !strncmp(op, ".else", 5)) {
        if (offlevel == iflevel) offlevel = 0;
    } else if (n == 6 && !strncmp(op, ".endif", 6)) {
        if (offlevel == iflevel) offlevel = 0;
        if (iflevel) iflevel--;
    }
}

static void scan_line(size_t b, size_t e, int line, int block)
{
    if (b == e || src[b] == '*' || src[b] == ';') return;

    /* the operation field, and whether it creates a symbol */
    size_t op = b;
    while (op < e && !isspace((unsigned char)src[op])) op++;
    while (op < e && (src[op] == ' ' || src[op] == '\t')) op++;
    size_t oe = op;
    while (oe < e && !isspace((unsigned char)src[oe])) oe++;
    size_t arg = oe;
    while (arg < e && (src[arg] == ' ' || src[arg] == '\t')) arg++;
    conditional(src + op, oe - op, src + arg, e - arg);
    int isdef = defines(src + op, oe - op);
    int isasg = oe - op == 4 && !strncmp(src + op, ".asg", 4);

    int quote = 0, depth = 0;
    size_t last_comma = 0;
    for (size_t i = b; i < e; i++) {
        char c = src[i];
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == ';') break;
        if (c == '(') depth++;
        if (c == ')') depth--;
        if (c == ',' && !depth) last_comma = i;
        if (c == '>' && hexprefix(arg, i, e)) {
            size_t j = i + 1;
            while (j < e && isxdigit((unsigned char)src[j])) j++;
            if (j == e || !isname(src[j])) {
                if (nhex == chex) { chex = chex ? chex * 2 : 1024; hexes = xrealloc(hexes, chex * sizeof *hexes); }
                hexes[nhex].pos = i;
                hexes[nhex++].len = (int)(j - i - 1);
                i = j - 1;
                continue;
            }
        }
        if (c != '#' || (i > b && isname(src[i - 1]))) continue;
        size_t j = i + 1;
        while (j < e && isname(src[j])) j++;
        if (j == i + 1) continue;
        if (nref == cref) { cref = cref ? cref * 2 : 1024; refs = xrealloc(refs, cref * sizeof *refs); }
        Ref *r = &refs[nref++];
        r->pos = i; r->len = (int)(j - i - 1); r->line = line; r->block = block;
        r->copy = 0;
        r->dead = offlevel != 0;
        r->def = 0;
        if (i == b) r->def = 1;
        else if (isdef && i == arg) r->def = (oe - op >= 4 && !strncmp(src + op, "SUBR", 4)) ? 1 : 2;
        else if (isasg && last_comma && i > last_comma) r->def = 2;
        i = j - 1;
    }
}

static int by_name(const void *a, const void *b)
{
    const Ref *x = *(Ref *const *)a, *y = *(Ref *const *)b;
    int n = x->len < y->len ? x->len : y->len;
    int d = memcmp(src + x->pos + 1, src + y->pos + 1, (size_t)n);
    if (d) return d;
    if (x->len != y->len) return x->len - y->len;
    return x->pos < y->pos ? -1 : x->pos > y->pos;
}

/* pick the definition each use of one name refers to; refs g[0..n) are in file order */
static void resolve(Ref **g, size_t n, int *block, int *copy)
{
    int copies = 0, cur = -1;
    for (size_t i = 0; i < n; i++) {
        if (g[i]->block != cur) { cur = g[i]->block; copies = 0; }
        if (g[i]->def == 1) g[i]->copy = ++copies;
    }
    for (size_t i = 0; i < n; i++) {
        Ref *u = g[i], *best = NULL;
        long score = 0;
        if (u->def == 1) { block[i] = u->block; copy[i] = u->copy; continue; }
        for (size_t k = 0; k < n; k++) {
            Ref *d = g[k];
            if (!d->def || (d->dead && !u->dead)) continue;
            /* own block first, then the nearest; on a tie the earlier one */
            long s = labs((long)d->line - u->line) + (d->block == u->block ? 0 : 1000000000L);
            if (!best || s < score) { best = d; score = s; }
        }
        block[i] = best ? best->block : u->block;
        copy[i] = best ? best->copy : 0;
    }
}

static const char help[] =
    "preasm - prepare Midway/Williams assembler sources for GSPA (replaces PREASM.EXE)\n"
    "\n"
    "usage: preasm input.asm [output.axx]\n"
    "\n"
    "  input.asm    source with local #labels and old-style >hex numbers\n"
    "  output.axx   file to write (default: input name with .axx)\n"
    "\n"
    "#name is a label private to a block; a block starts at a line beginning \"#*\".\n"
    "Each one is renamed to a unique symbol, and >803F is rewritten as 0803Fh.\n"
    "No lines are added or removed, so line numbers still match the source.\n"
    "\n"
    "There are no options.\n"
    "  /?, -?       show this help (also -h, --help, or no arguments)\n";

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "/?") || !strcmp(argv[i], "-?") || !strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            fputs(help, stdout);
            return 0;
        }
    if (argc < 2 || argc > 3 || argv[1][0] == '-') {
        fputs(help, stderr);
        return 1;
    }
    const char *in = argv[1];
    char *out;
    if (argc == 3) out = argv[2];
    else {
        const char *base = in, *dot = NULL;
        for (const char *p = in; *p; p++) {
            if (*p == '/' || *p == '\\') { base = p + 1; dot = NULL; }
            else if (*p == '.') dot = p;
        }
        size_t n = (dot && dot > base) ? (size_t)(dot - in) : strlen(in);
        out = xrealloc(NULL, n + 5);
        memcpy(out, in, n);
        strcpy(out + n, ".axx");
    }
    if (!strcmp(in, out)) { fputs("preasm: input and output are the same file\n", stderr); return 1; }

    FILE *f = fopen(in, "rb");
    if (!f) { perror(in); return 1; }
    size_t len = 0, cap = 1 << 16, got;
    src = xrealloc(NULL, cap);
    while ((got = fread(src + len, 1, cap - len, f)) > 0) {
        len += got;
        if (len == cap) src = xrealloc(src, cap *= 2);
    }
    if (ferror(f)) { perror(in); return 1; }
    fclose(f);

    int line = 0, block = 0;
    for (size_t b = 0; b < len; ) {
        char *nl = memchr(src + b, '\n', len - b);
        size_t next = nl ? (size_t)(nl - src) + 1 : len;
        size_t e = next;
        while (e > b && (src[e - 1] == '\n' || src[e - 1] == '\r' || src[e - 1] == 0x1a)) e--;
        line++;
        if (e - b >= 2 && src[b] == '#' && src[b + 1] == '*') block++;
        else scan_line(b, e, line, block);
        b = next;
    }

    Ref **sorted = xrealloc(NULL, nref * sizeof *sorted);
    int *tblock = xrealloc(NULL, nref * sizeof *tblock);
    int *tcopy = xrealloc(NULL, nref * sizeof *tcopy);
    int *rblock = xrealloc(NULL, nref * sizeof *rblock);
    int *rcopy = xrealloc(NULL, nref * sizeof *rcopy);
    for (size_t i = 0; i < nref; i++) sorted[i] = &refs[i];
    if (nref) qsort(sorted, nref, sizeof *sorted, by_name);
    for (size_t i = 0, j; i < nref; i = j) {
        for (j = i + 1; j < nref && sorted[j]->len == sorted[i]->len &&
             !memcmp(src + sorted[j]->pos + 1, src + sorted[i]->pos + 1, (size_t)sorted[i]->len); j++) ;
        resolve(sorted + i, j - i, tblock, tcopy);
        for (size_t k = i; k < j; k++) {
            rblock[sorted[k] - refs] = tblock[k - i];
            rcopy[sorted[k] - refs] = tcopy[k - i];
        }
    }

    f = fopen(out, "wb");
    if (!f) { perror(out); return 1; }
    /* both edit lists are in file order: merge them */
    size_t done = 0, r = 0, h = 0;
    for (size_t b = 0; b < len; ) {
        char *nl = memchr(src + b, '\n', len - b);
        size_t next = nl ? (size_t)(nl - src) + 1 : len;
        if (next - b >= 2 && src[b] == '#' && src[b + 1] == '*') done = b + 1;   /* "#***" -> "***" */
        for (;;) {
            size_t rp = r < nref ? refs[r].pos : len, hp = h < nhex ? hexes[h].pos : len;
            if (rp >= next && hp >= next) break;
            size_t pos = rp < hp ? rp : hp;
            fwrite(src + done, 1, pos - done, f);
            if (rp < hp) {
                if (rcopy[r] > 1) fprintf(f, "L%d_%d_", rblock[r], rcopy[r]);
                else fprintf(f, "L%d_", rblock[r]);
                done = pos + 1;
                r++;
            } else {
                fprintf(f, "0%.*sh", hexes[h].len, src + pos + 1);
                done = pos + 1 + (size_t)hexes[h].len;
                h++;
            }
        }
        fwrite(src + done, 1, next - done, f);
        done = b = next;
    }
    if (ferror(f) || fclose(f)) { perror(out); return 1; }
    return 0;
}
