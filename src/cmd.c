/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Command-line / linker command file parsing (grammar recovered from GSPLNK 6.10) */
#include "gsplnk.h"
#include <stdlib.h>
#include <ctype.h>
#include <strings.h>

Options g_opt;
OSecVec g_sections;
int g_have_sections;
MemVec g_mems;
int g_have_memory;
AssignVec g_top_assigns;
StrVec g_input_names;
StrVec g_incdirs;
StrVec g_undef_syms;

/* ------------------------------------------------------------------ lexer */
enum {
    T_EOF = 0, T_NAME = 256, T_NUM, T_LSH, T_RSH, T_LE, T_GE, T_NE, T_EQEQ,
    T_ANDAND, T_OROR, T_PLUSEQ, T_MINUSEQ, T_MULTEQ, T_DIVEQ
};

typedef struct Lexer {
    const char *fname;
    char  *buf;
    size_t len, pos;
    int    line;
    int    tok;
    char  *text;
    i64    num;
    int    peeked;
    int    save_tok; char *save_text; i64 save_num;
    int    space_before;
} Lexer;

static int g_nest;
static void add_input(const char *name);

static void lex_error(Lexer *L, const char *msg)
{
    lnk_error("%s (file %s, line %d)", msg, L->fname, L->line);
}

static int namech(int c)
{
    return isalnum(c) || c == '_' || c == '$' || c == '.' || c == '\\' || c == '/'
        || c == '[' || c == ']';
}

static void skip_ws(Lexer *L)
{
    for (;;) {
        while (L->pos < L->len && (isspace((unsigned char)L->buf[L->pos]) || L->buf[L->pos] == 0x1a)) {
            if (L->buf[L->pos] == '\n') L->line++;
            L->pos++;
        }
        if (L->pos + 1 < L->len && L->buf[L->pos] == '/' && L->buf[L->pos + 1] == '*') {
            L->pos += 2;
            while (L->pos + 1 < L->len && !(L->buf[L->pos] == '*' && L->buf[L->pos + 1] == '/')) {
                if (L->buf[L->pos] == '\n') L->line++;
                L->pos++;
            }
            L->pos += 2;
            if (L->pos > L->len) L->pos = L->len;
            continue;
        }
        break;
    }
}

/* scan a name starting at p; stops before a comment opener */
static size_t scan_name(Lexer *L, size_t p)
{
    const char *b = L->buf;
    size_t q = p;
    for (;;) {
        while (q < L->len && namech((unsigned char)b[q])) {
            if (b[q] == '/' && q + 1 < L->len && b[q + 1] == '*') break;
            q++;
        }
        if (q < L->len && b[q] == ':' && q - p == 1 && q + 1 < L->len
            && (b[q + 1] == '\\' || b[q + 1] == '/')) { q++; continue; }   /* drive letter */
        break;
    }
    return q;
}

static void lex_next_raw(Lexer *L)
{
    size_t before = L->pos;
    skip_ws(L);
    L->space_before = L->pos != before;
    L->text = NULL;
    if (L->pos >= L->len) { L->tok = T_EOF; return; }
    unsigned char c = (unsigned char)L->buf[L->pos];
    const char *b = L->buf;
    size_t p = L->pos;

    if (isdigit(c)) {
        size_t q = scan_name(L, p);
        char *tmp = xstrndup(b + p, q - p);
        char *end;
        i64 v;
        size_t tl = strlen(tmp);
        int suffix = tl > 1 && (tmp[tl - 1] == 'h' || tmp[tl - 1] == 'H') ? 16 : tl > 1 && (tmp[tl - 1] == 'q' || tmp[tl - 1] == 'Q') ? 8 : 0;
        if (suffix && !(tmp[0] == '0' && (tmp[1] == 'x' || tmp[1] == 'X'))) {   /* 0FFh, 100q */
            v = (i64)strtoull(tmp, &end, suffix);
            if (end == tmp + tl - 1) end++;
        }
        else if (tmp[0] == '0' && (tmp[1] == 'x' || tmp[1] == 'X')) v = (i64)strtoull(tmp, &end, 16);
        else if (tmp[0] == '0' && tmp[1]) v = (i64)strtoull(tmp, &end, 8);
        else v = (i64)strtoull(tmp, &end, 10);
        if (*end == 'k' || *end == 'K') { v <<= 10; end++; }
        else if (*end == 'm' || *end == 'M') { v <<= 20; end++; }
        L->pos = q;
        if (!*end) { L->tok = T_NUM; L->num = v; free(tmp); return; }
        L->tok = T_NAME; L->text = tmp; return;       /* e.g. 1ST.OBJ */
    }
    if (c == '"') {
        size_t q = p + 1;
        while (q < L->len && b[q] != '"') q++;
        L->text = xstrndup(b + p + 1, q - p - 1);
        L->tok = T_NAME; L->pos = q + 1 > L->len ? L->len : q + 1; return;
    }
    if (namech(c)) {
        size_t q = scan_name(L, p);
        L->pos = q;
        if (q - p == 1 && c == '.') { L->tok = '.'; return; }
        L->text = xstrndup(b + p, q - p);
        L->tok = T_NAME; return;
    }
    char c2 = p + 1 < L->len ? b[p + 1] : 0;
    L->pos = p + 1;
    switch (c) {
    case '<': if (c2 == '<') { L->pos++; L->tok = T_LSH; } else if (c2 == '=') { L->pos++; L->tok = T_LE; } else L->tok = '<'; return;
    case '>': if (c2 == '>') { L->pos++; L->tok = T_RSH; } else if (c2 == '=') { L->pos++; L->tok = T_GE; } else L->tok = '>'; return;
    case '!': if (c2 == '=') { L->pos++; L->tok = T_NE; } else L->tok = '!'; return;
    case '=': if (c2 == '=') { L->pos++; L->tok = T_EQEQ; } else L->tok = '='; return;
    case '&': if (c2 == '&') { L->pos++; L->tok = T_ANDAND; } else L->tok = '&'; return;
    case '|': if (c2 == '|') { L->pos++; L->tok = T_OROR; } else L->tok = '|'; return;
    case '+': if (c2 == '=') { L->pos++; L->tok = T_PLUSEQ; } else L->tok = '+'; return;
    case '-': if (c2 == '=') { L->pos++; L->tok = T_MINUSEQ; } else L->tok = '-'; return;
    case '*': if (c2 == '=') { L->pos++; L->tok = T_MULTEQ; } else L->tok = '*'; return;
    case '/': if (c2 == '=') { L->pos++; L->tok = T_DIVEQ; } else L->tok = '/'; return;
    default: L->tok = c; return;
    }
}

static void next(Lexer *L)
{
    if (L->text) { free(L->text); L->text = NULL; }
    if (L->peeked) {
        L->tok = L->save_tok; L->text = L->save_text; L->num = L->save_num; L->peeked = 0;
        L->save_text = NULL;
        return;
    }
    lex_next_raw(L);
}

static int peek_tok(Lexer *L)
{
    if (!L->peeked) {
        int t = L->tok; char *tx = L->text; i64 n = L->num; int sp = L->space_before;
        L->text = NULL;
        lex_next_raw(L);
        L->save_tok = L->tok; L->save_text = L->text; L->save_num = L->num;
        L->peeked = 1;
        L->tok = t; L->text = tx; L->num = n; L->space_before = sp;
    }
    return L->save_tok;
}

static int is_kw(Lexer *L, const char *kw)
{
    return L->tok == T_NAME && ci_cmp(L->text, kw) == 0;
}

/* ------------------------------------------------------------------ exprs */
static Expr *mk(int kind) { Expr *e = xcalloc(1, sizeof *e); e->kind = kind; return e; }
static Expr *parse_expr(Lexer *L, int minprec);

static int binprec(int t, int *op)
{
    switch (t) {
    case T_OROR:  *op = OP_LOR;  return 1;
    case T_ANDAND:*op = OP_LAND; return 2;
    case '|':     *op = OP_OR;   return 3;
    case '&':     *op = OP_AND;  return 5;
    case T_EQEQ:  *op = OP_EQ;   return 6;
    case T_NE:    *op = OP_NE;   return 6;
    case '<':     *op = OP_LT;   return 7;
    case '>':     *op = OP_GT;   return 7;
    case T_LE:    *op = OP_LE;   return 7;
    case T_GE:    *op = OP_GE;   return 7;
    case T_LSH:   *op = OP_LSH;  return 8;
    case T_RSH:   *op = OP_RSH;  return 8;
    case '+':     *op = OP_ADD;  return 9;
    case '-':     *op = OP_SUB;  return 9;
    case '*':     *op = OP_MUL;  return 10;
    case '/':     *op = OP_DIV;  return 10;
    case '%':     *op = OP_MOD;  return 10;
    }
    return -1;
}

static Expr *parse_term(Lexer *L)
{
    Expr *e;
    if (L->tok == T_NUM) { e = mk(E_NUM); e->num = L->num; next(L); return e; }
    if (L->tok == '.') { e = mk(E_DOT); next(L); return e; }
    if (L->tok == '-') { next(L); e = mk(E_NEG); e->a = parse_term(L); return e; }
    if (L->tok == '!') { next(L); e = mk(E_LNOT); e->a = parse_term(L); return e; }
    if (L->tok == '~') { next(L); e = mk(E_BNOT); e->a = parse_term(L); return e; }
    if (L->tok == '(') {
        next(L); e = parse_expr(L, 1);
        if (L->tok == ')') next(L); else lex_error(L, "syntax error: expected ')'");
        return e;
    }
    if (L->tok == T_NAME) {
        if (is_kw(L, "ALIGN") && peek_tok(L) == '(') {
            next(L); next(L);
            e = mk(E_ALIGN); e->a = parse_expr(L, 1);
            if (L->tok == ')') next(L); else lex_error(L, "syntax error: expected ')'");
            return e;
        }
        if (is_kw(L, "PHY") && peek_tok(L) == '(') {
            next(L); next(L);
            e = mk(E_PHY);
            if (L->tok == T_NAME) { e->name = xstrdup(L->text); next(L); }
            else lex_error(L, "operand of PHY must be a name");
            if (L->tok == ')') next(L);
            return e;
        }
        e = mk(E_NAME); e->name = xstrdup(L->text); next(L); return e;
    }
    lex_error(L, "syntax error in expression");
    e = mk(E_NUM);
    if (L->tok != T_EOF) next(L);
    return e;
}

static Expr *parse_expr(Lexer *L, int minprec)
{
    Expr *l = parse_term(L);
    for (;;) {
        int op, pr = binprec(L->tok, &op);
        if (pr < 0 || pr < minprec) break;
        next(L);
        Expr *r = parse_expr(L, pr + 1);
        Expr *b = mk(E_BIN); b->op = op; b->a = l; b->b = r; l = b;
    }
    return l;
}

static i64 const_expr(Lexer *L)
{
    Expr *e = parse_expr(L, 1);
    int err = 0;
    i64 v = expr_eval(e, &err);
    if (err) lex_error(L, "constant expression required");
    return v;
}

/* --------------------------------------------------------------- options */
static char lc(char c) { return (char)tolower((unsigned char)c); }
static const char *k_arg_opts = "efomilu";

static i64 parse_numtext(const char *s, int *ok)
{
    char *end;
    size_t len = strlen(s);
    int suffix = len > 1 && (s[len - 1] == 'h' || s[len - 1] == 'H') ? 16 : len > 1 && (s[len - 1] == 'q' || s[len - 1] == 'Q') ? 8 : 0;
    if (suffix && !(s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))) {
        unsigned long long w = strtoull(s, &end, suffix);
        *ok = end == s + len - 1;
        return (i64)w;
    }
    int base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) base = 16;
    else if (s[0] == '0' && s[1]) base = 8;
    unsigned long long v = strtoull(s, &end, base);
    *ok = (*end == 0);
    return (i64)v;
}

static void opt_apply(const char *name, const char *arg)
{
    int ok;
    if (!strcmp(name, "e")) g_opt.entry = xstrdup(arg);
    else if (!strcmp(name, "f")) {
        i64 v = parse_numtext(arg, &ok);
        if (!ok) lnk_error("bad fill value");
        if ((u64)v > 0xffffffffull) lnk_warn("fill value on -f flag truncated to 4 bytes: %08x", (unsigned)(v & 0xffffffffu));
        g_opt.have_fill = 1; g_opt.fill = (u32)(v & 0xffffffffu);
    }
    else if (!strcmp(name, "o")) g_opt.outfile = xstrdup(arg);
    else if (!strcmp(name, "m")) g_opt.mapfile = xstrdup(arg);
    else if (!strcmp(name, "s")) g_opt.strip = 1;
    else if (!strcmp(name, "r")) g_opt.reloc_out = 1;
    else if (!strcmp(name, "a")) g_opt.absolute = 1;                    /* with -r: define linker symbols */
    else if (!strcmp(name, "ar")) g_opt.reloc_out = g_opt.absolute = 1;
    else if (!strcmp(name, "h")) g_opt.hide = 1;
    else if (!strcmp(name, "k")) g_opt.noalign = 1;
    /* -c, -cr and -u list their symbols in command-line order */
    else if (!strcmp(name, "c")) { g_opt.auto_init = 1; gsym_enter("_c_int00"); }
    else if (!strcmp(name, "cr")) { g_opt.auto_init = 2; gsym_enter("_c_int00"); }
    else if (!strcmp(name, "q")) g_opt.quiet = 1;
    else if (!strcmp(name, "x")) { /* libraries are always rescanned */ }
    else if (!strcmp(name, "u")) { VPUSH(g_undef_syms, xstrdup(arg)); gsym_enter(arg); }
    else if (!strcmp(name, "i")) VPUSH(g_incdirs, xstrdup(arg));
    else if (!strcmp(name, "l")) {
        char *n = xmalloc(strlen(arg) + 3);
        sprintf(n, "-l%s", arg);
        VPUSH(g_input_names, n);
    }
    else if (!strcmp(name, "heap")) { g_opt.have_heap = 1; g_opt.heap_size = (u64)parse_numtext(arg, &ok); }
    else if (!strcmp(name, "stack")) { g_opt.have_stack = 1; g_opt.stack_size = (u64)parse_numtext(arg, &ok); }
    else if (!strcmp(name, "d") || !strcmp(name, "n") || !strcmp(name, "v")) { /* no effect on the output */ }
    else lnk_error("unrecognized option: -%s", name);
}

static int opt_is_named(const char *n)   /* multi-letter options */
{
    return !strcmp(n, "heap") || !strcmp(n, "stack") || !strcmp(n, "ar") || !strcmp(n, "cr");
}

static void handle_option(Lexer *L)
{
    next(L);                                    /* past '-' */
    if (L->tok != T_NAME && L->tok != T_NUM) { lex_error(L, "syntax error: option name expected"); return; }
    char *name = xstrdup(L->tok == T_NAME ? L->text : "?");
    next(L);
    char *arg = NULL;
    /* option names are not case sensitive (their arguments are) */
    char low[8] = {0};
    for (int i = 0; i < 7 && name[i]; i++) low[i] = lc(name[i]);
    if (strlen(name) < 8 && opt_is_named(low)) strcpy(name, low);
    else name[0] = lc(name[0]);
    if (!opt_is_named(name) && strlen(name) > 1 && strchr(k_arg_opts, name[0])) {
        arg = xstrdup(name + 1); name[1] = 0;                /* -ofile, -lLIB */
    }
    int needs = opt_is_named(name) ? (name[0] == 'h' || name[0] == 's') && name[1] : (name[1] == 0 && strchr(k_arg_opts, name[0]));
    if (needs && !arg) {
        if (L->tok == T_NAME) { arg = xstrdup(L->text); next(L); }
        else if (L->tok == T_NUM) { char b[32]; snprintf(b, sizeof b, "%lld", (long long)L->num); arg = xstrdup(b); next(L); }
        else lnk_error("missing argument on -%s", name);
    }
    if (!opt_is_named(name) && strlen(name) > 1 && !strchr(k_arg_opts, name[0])) {
        for (const char *p = name; *p; p++) { char one[2] = { lc(*p), 0 }; opt_apply(one, NULL); }   /* -rs */
    } else if (!needs || arg) opt_apply(name, arg);
    free(name);
}

/* -------------------------------------------------------------- alloc spec */
static void alloc_init(Alloc *a) { memset(a, 0, sizeof *a); a->page = -1; }
static int is_alloc_mod(Lexer *L) { return is_kw(L, "ALIGN") || is_kw(L, "BLOCK") || is_kw(L, "PAGE"); }

static void parse_mod(Lexer *L, u64 *align, u64 *block, int *page)
{
    int kind = is_kw(L, "ALIGN") ? 1 : is_kw(L, "BLOCK") ? 2 : 3;
    next(L);
    if (L->tok == '=') next(L);
    i64 v;
    if (L->tok == '(') { next(L); v = const_expr(L); if (L->tok == ')') next(L); }
    else v = const_expr(L);
    if (kind == 1) *align = (u64)v; else if (kind == 2) *block = (u64)v; else *page = (int)v;
}

static void parse_location(Lexer *L, Alloc *a)
{
    alloc_init(a);
    if (L->tok == '(') { next(L); parse_location(L, a); if (L->tok == ')') next(L); return; }
    if (L->tok == T_NUM) { a->kind = ALLOC_ADDR; a->addr = (u64)L->num; next(L); }
    else if (L->tok == T_NAME && !is_alloc_mod(L)) { a->kind = ALLOC_MEM; a->mem = xstrdup(L->text); next(L); }
    else a->is_align_only = 1;
    while (is_alloc_mod(L)) parse_mod(L, &a->align, &a->block, &a->page);
}

/* -------------------------------------------------------------- SECTIONS */
static int parse_stype(Lexer *L)
{
    int paren = 0;
    if (L->tok == '(') { paren = 1; next(L); }
    int t = ST_REG;
    if (is_kw(L, "DSECT")) t = ST_DSECT;
    else if (is_kw(L, "COPY")) t = ST_COPY;
    else if (is_kw(L, "NOLOAD")) t = ST_NOLOAD;
    else lex_error(L, "unknown section type");
    next(L);
    if (paren && L->tok == ')') next(L);
    return t;
}

static int is_assign_op(int p)
{
    return p == '=' || p == T_PLUSEQ || p == T_MINUSEQ || p == T_MULTEQ || p == T_DIVEQ;
}
static int is_assign_start(Lexer *L)
{
    if (L->tok == '.' || L->tok == T_NAME) return is_assign_op(peek_tok(L));
    return 0;
}

static void parse_assign(Lexer *L, Assign *as)
{
    memset(as, 0, sizeof *as);
    as->name = L->tok == '.' ? NULL : xstrdup(L->text);
    next(L);
    switch (L->tok) {
    case '=': as->op = '='; break;
    case T_PLUSEQ: as->op = '+'; break;
    case T_MINUSEQ: as->op = '-'; break;
    case T_MULTEQ: as->op = '*'; break;
    case T_DIVEQ: as->op = '/'; break;
    }
    next(L);
    as->e = parse_expr(L, 1);
    if (L->tok == ';' || L->tok == ',') next(L);
    else lnk_warn("semicolon required after assignment");
}

static void parse_insects(Lexer *L, OSec *os)
{
    os->has_braces = 1;
    next(L);                                    /* past '{' */
    while (L->tok != '}' && L->tok != T_EOF) {
        InItem it; memset(&it, 0, sizeof it);
        if (is_assign_start(L)) { it.is_assign = 1; parse_assign(L, &it.as); VPUSH(os->items, it); continue; }
        if (L->tok == ',') { next(L); continue; }
        if (L->tok == '*') { it.file = NULL; next(L); }
        else if (L->tok == '-') { next(L); it.exclude = 1; if (L->tok == T_NAME) { it.file = xstrdup(L->text); next(L); } }
        else if (L->tok == T_NAME) { it.file = xstrdup(L->text); next(L); }
        else { lex_error(L, "syntax error in section specification"); next(L); continue; }
        if (L->tok == '(') {
            it.explicit_sects = 1;
            next(L);
            while (L->tok == T_NAME || L->tok == ',') {
                if (L->tok == T_NAME) VPUSH(it.names, xstrdup(L->text));
                next(L);
            }
            if (L->tok == ')') next(L);
            if (L->tok == '=' && peek_tok(L) == T_NUM) { next(L); it.has_fill = 1; it.fill = (u32)L->num; next(L); }
        }
        VPUSH(os->items, it);
    }
    if (L->tok == '}') next(L);
    if (L->tok == '=' && peek_tok(L) == T_NUM) { next(L); os->has_fill = 1; os->fill = (u32)L->num; next(L); }
}

static void os_init(OSec *os)
{
    memset(os, 0, sizeof *os);
    alloc_init(&os->load); alloc_init(&os->run);
    os->page = -1;
}

static void set_name(OSec *os, const char *n) { strncpy(os->name, n, 8); os->name[8] = 0; }

static int parse_specifier(Lexer *L, OSec *os)
{
    if (L->tok == ',') { next(L); return 1; }
    if (L->tok == '>') { next(L); parse_location(L, &os->load); os->have_load = 1; return 1; }
    if (is_kw(L, "LOAD")) {
        next(L); if (L->tok == '>' || L->tok == '=') next(L);
        parse_location(L, &os->load); os->have_load = 1; return 1;
    }
    if (is_kw(L, "RUN")) {
        next(L); if (L->tok == '>' || L->tok == '=') next(L);
        parse_location(L, &os->run); os->have_run = 1; return 1;
    }
    if (is_alloc_mod(L)) { parse_mod(L, &os->align, &os->block, &os->page); return 1; }
    if (is_kw(L, "TYPE")) { next(L); if (L->tok == '=') next(L); os->type = parse_stype(L); return 1; }
    if (L->tok == '(') { os->type = parse_stype(L); return 1; }
    if (is_kw(L, "FILL")) {
        next(L); if (L->tok == '=') next(L);
        if (L->tok == T_NUM) { os->has_fill = 1; os->fill = (u32)L->num; next(L); }
        return 1;
    }
    if (L->tok == '=' && peek_tok(L) == T_NUM) { next(L); os->has_fill = 1; os->fill = (u32)L->num; next(L); return 1; }
    if (L->tok == ':') { next(L); return 1; }
    if (L->tok == '{') { parse_insects(L, os); return 1; }
    return 0;
}

static OSec *parse_scnspc(Lexer *L)
{
    OSec *os = xmalloc(sizeof *os); os_init(os);
    set_name(os, L->text); next(L);
    if (L->tok == ':') next(L);
    if (L->tok == T_NUM) { os->bound_addr_valid = 1; os->bound_addr = (u64)L->num; next(L); }
    while (parse_specifier(L, os)) { }
    return os;
}

static OSec *parse_group(Lexer *L)
{
    OSec *g = xmalloc(sizeof *g); os_init(g);
    g->is_group = 1;
    g->is_union = is_kw(L, "UNION");
    strcpy(g->name, g->is_union ? "UNION" : "GROUP");
    next(L);
    if (L->tok == ':') next(L);
    if (L->tok == T_NUM) { g->bound_addr_valid = 1; g->bound_addr = (u64)L->num; next(L); }
    int seen_body = 0;
    for (;;) {
        if (L->tok == '{' && !seen_body) {
            seen_body = 1; next(L);
            while (L->tok != '}' && L->tok != T_EOF) {
                if (L->tok == T_NAME) { OSec *k = parse_scnspc(L); k->parent = g; VPUSH(g->kids, k); }
                else if (L->tok == ',' || L->tok == ';') next(L);
                else { lex_error(L, "syntax error in GROUP"); next(L); }
            }
            if (L->tok == '}') next(L);
            if (L->tok == '=' && peek_tok(L) == T_NUM) { next(L); g->has_fill = 1; g->fill = (u32)L->num; next(L); }
            continue;
        }
        if (L->tok == '{') break;
        if (!parse_specifier(L, g)) break;
    }
    return g;
}

static void parse_sections(Lexer *L)
{
    next(L);
    if (L->tok != '{') { lex_error(L, "syntax error: '{' expected after SECTIONS"); return; }
    next(L);
    g_have_sections = 1;
    while (L->tok != '}' && L->tok != T_EOF) {
        if (is_kw(L, "GROUP") || is_kw(L, "UNION")) { OSec *g = parse_group(L); VPUSH(g_sections, g); }
        else if (L->tok == T_NAME) { OSec *s = parse_scnspc(L); VPUSH(g_sections, s); }
        else if (L->tok == '-') { lnk_error("illegal option within SECTIONS"); next(L); if (L->tok == T_NAME) next(L); }
        else if (L->tok == ',' || L->tok == ';') next(L);
        else { lex_error(L, "syntax error in SECTIONS"); next(L); }
    }
    if (L->tok == '}') next(L);
}

/* ---------------------------------------------------------------- MEMORY */
static u32 parse_attr(Lexer *L)
{
    u32 a = 0;
    if (L->tok == '(') {
        next(L);
        if (L->tok == T_NAME) {
            for (const char *p = L->text; *p; p++) {
                switch (toupper((unsigned char)*p)) {
                case 'R': a |= 1; break; case 'W': a |= 2; break;
                case 'X': a |= 4; break; case 'I': a |= 8; break;
                default: lnk_error("illegal memory attributes for %s", L->text); break;
                }
            }
            next(L);
        }
        if (L->tok == ')') next(L);
    }
    return a;
}

static void parse_memory(Lexer *L)
{
    next(L);
    if (L->tok != '{') { lex_error(L, "syntax error: '{' expected after MEMORY"); return; }
    next(L);
    int ignore = g_have_memory;
    if (ignore) lnk_warn("MEMORY specification ignored");
    int page = 0;
    while (L->tok != '}' && L->tok != T_EOF) {
        if (is_kw(L, "PAGE") && peek_tok(L) == T_NUM) {
            next(L); page = (int)L->num; next(L);
            if (L->tok == ':') next(L);
            continue;
        }
        if (L->tok != T_NAME) { lex_error(L, "syntax error in MEMORY"); next(L); continue; }
        Memory *m = xcalloc(1, sizeof *m);
        strncpy(m->name, L->text, 8); m->page = page; m->attr = 15;
        next(L);
        if (L->tok == '(') { u32 at = parse_attr(L); if (at) m->attr = at; }
        if (L->tok == ':') next(L);
        int have_org = 0, have_len = 0;
        for (;;) {
            if (L->tok == ',') { next(L); continue; }
            if (is_kw(L, "ORIGIN") || is_kw(L, "ORG") || is_kw(L, "O")) {
                next(L); if (L->tok == '=') next(L); m->org = (u64)const_expr(L); have_org = 1;
            } else if (is_kw(L, "LENGTH") || is_kw(L, "LEN") || is_kw(L, "L")) {
                next(L); if (L->tok == '=') next(L); m->len = (u64)const_expr(L); have_len = 1;
            } else if (is_kw(L, "FILL") || is_kw(L, "F")) {
                next(L); if (L->tok == '=') next(L); m->fill = (u32)const_expr(L); m->has_fill = 1;
            } else if (is_kw(L, "ATTR") || is_kw(L, "A")) {
                next(L); if (L->tok == '=') next(L); u32 at = parse_attr(L); if (at) m->attr = at;
            } else break;
        }
        if (!have_org) lnk_error("origin missing for memory area %.8s", m->name);
        if (!have_len || m->len == 0) lnk_error("zero or missing length for memory area %.8s", m->name);
        if (!ignore) VPUSH(g_mems, m);
    }
    if (L->tok == '}') next(L);
    g_have_memory = 1;
}

/* ------------------------------------------------------- command file body */
static void parse_cmdfile_tokens(Lexer *L)
{
    next(L);
    while (L->tok != T_EOF) {
        if (L->tok == '-') { handle_option(L); continue; }
        if (is_kw(L, "MEMORY") && peek_tok(L) == '{') { parse_memory(L); continue; }
        if (is_kw(L, "SECTIONS") && peek_tok(L) == '{') { parse_sections(L); continue; }
        if (is_assign_start(L)) { Assign as; parse_assign(L, &as); VPUSH(g_top_assigns, as); continue; }
        if (L->tok == T_NAME) { char *t = xstrdup(L->text); next(L); add_input(t); free(t); continue; }
        if (L->tok == ',' || L->tok == ';') { next(L); continue; }
        { char m[80]; snprintf(m,sizeof m,"syntax error near token %d (%s)",L->tok,L->text?L->text:""); lex_error(L,m); } next(L);
    }
}

static char *read_whole(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = xmalloc((size_t)n + 1);
    if (n > 0 && fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f);
    b[n] = 0; *len = (size_t)n;
    return b;
}

void cmd_parse_file(const char *path)
{
    size_t len;
    char *rp = resolve_path_ci(path);
    char *b = read_whole(rp ? rp : path, &len);
    free(rp);
    if (!b) { lnk_error("can't open file %s for input", path); return; }
    if (g_nest > 64) { lnk_error("command file nesting limit exceeded with file %s", path); free(b); return; }
    g_nest++;
    Lexer L; memset(&L, 0, sizeof L);
    L.fname = path; L.buf = b; L.len = len; L.line = 1;
    parse_cmdfile_tokens(&L);
    if (L.text) free(L.text);
    if (L.peeked && L.save_text) free(L.save_text);
    g_nest--;
    free(b);
}

/* An input name: object/archive -> remembered in order; anything else is a
 * command file, read right now so that its contents land in order.       */
static void add_input(const char *name)
{
    char *rp = resolve_path_ci(name);
    if (rp) {
        FILE *f = fopen(rp, "rb");
        if (f) {
            unsigned char hd[8] = {0}; size_t n = fread(hd, 1, 8, f); fclose(f);
            int is_obj = n >= 2 && hd[0] == 0x90 && hd[1] == 0x00;
            int is_ar = n >= 7 && !memcmp(hd, "!<arch>", 7);
            if (!is_obj && !is_ar) { free(rp); cmd_parse_file(name); return; }
        }
        free(rp);
    }
    VPUSH(g_input_names, xstrdup(name));
}

void cmd_parse_args(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (a[0] == '-' && a[1]) {
            char *name = a + 1;
            char nm[16]; char *arg = NULL;
            if (!strncasecmp(name, "heap", 4) || !strncasecmp(name, "stack", 5)) {
                int l = lc(name[0]) == 'h' ? 4 : 5; for (int k = 0; k < l; k++) nm[k] = lc(name[k]);
                nm[l] = 0;
                arg = name[l] ? name + l : (i + 1 < argc ? argv[++i] : NULL);
                if (!arg) { lnk_error("missing argument on -%s", nm); continue; }
                opt_apply(nm, arg);
            } else if (!strcasecmp(name, "ar") || !strcasecmp(name, "cr")) opt_apply(lc(name[0]) == 'a' ? "ar" : "cr", NULL);
            else if (strchr(k_arg_opts, lc(name[0]))) {
                nm[0] = lc(name[0]); nm[1] = 0;
                if (name[1]) arg = name + 1;
                else if (i + 1 < argc) arg = argv[++i];
                else { lnk_error("missing argument on -%s", nm); continue; }
                opt_apply(nm, arg);
            } else {
                for (const char *p = name; *p; p++) { char one[2] = { lc(*p), 0 }; opt_apply(one, NULL); }
            }
        } else add_input(a);
    }
}
