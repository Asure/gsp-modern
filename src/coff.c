/* SPDX-License-Identifier: GPL-2.0-or-later */
/* COFF object + archive reading, global symbol resolution */
#include "gsplnk.h"
#include <stdlib.h>
#include <ctype.h>

ObjVec g_objs;

static inline u16 rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static inline u32 rd32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static inline u32 rdbe32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

/* ------------------------------------------------------------ global syms */
static GSym **g_tab; static size_t g_tabsz, g_tabn;

static u32 hash_str(const char *s)
{
    u32 h = 2166136261u;
    while (*s) { h ^= (u8)*s++; h *= 16777619u; }
    return h;
}

static void tab_grow(void)
{
    size_t nsz = g_tabsz ? g_tabsz * 2 : 4096;
    GSym **nt = xcalloc(nsz, sizeof *nt);
    for (size_t i = 0; i < g_tabsz; i++)
        for (GSym *g = g_tab[i]; g;) {
            GSym *nx = g->next;
            size_t k = hash_str(g->name) & (nsz - 1);
            g->next = nt[k]; nt[k] = g; g = nx;
        }
    free(g_tab); g_tab = nt; g_tabsz = nsz;
}

GSym *gsym_lookup(const char *name)
{
    if (!g_tabsz) return NULL;
    for (GSym *g = g_tab[hash_str(name) & (g_tabsz - 1)]; g; g = g->next)
        if (!strcmp(g->name, name)) return g;
    return NULL;
}

GSym *gsym_enter(const char *name)
{
    GSym *g = gsym_lookup(name);
    if (g) return g;
    if (g_tabn * 2 >= g_tabsz) tab_grow();
    g = xcalloc(1, sizeof *g);
    g->name = xstrdup(name);
    size_t k = hash_str(name) & (g_tabsz - 1);
    g->next = g_tab[k]; g_tab[k] = g; g_tabn++; g->seq = (u32)g_tabn;
    return g;
}

void gsym_foreach(void (*fn)(GSym *, void *), void *arg)
{
    for (size_t i = 0; i < g_tabsz; i++)
        for (GSym *g = g_tab[i]; g; g = g->next) fn(g, arg);
}
size_t gsym_count(void) { return g_tabn; }

static int cmp_gsym_name(const void *a, const void *b)
{
    return strcmp((*(GSym *const *)a)->name, (*(GSym *const *)b)->name);
}
GSym **gsym_sorted(size_t *n)
{
    GSym **v = xmalloc((g_tabn + 1) * sizeof *v);
    size_t k = 0;
    for (size_t i = 0; i < g_tabsz; i++) for (GSym *g = g_tab[i]; g; g = g->next) v[k++] = g;
    qsort(v, k, sizeof *v, cmp_gsym_name);
    *n = k; return v;
}

/* ------------------------------------------------------------ obj parsing */
static Obj *obj_from_buffer(u8 *buf, size_t len, const char *path, const char *member, const char *disp)
{
    if (len < 20 || rd16(buf) != F_MAGIC_TMS340) return NULL;
    Obj *o = xcalloc(1, sizeof *o);
    o->path = xstrdup(path);
    o->member = member ? xstrdup(member) : NULL;
    o->disp = xstrdup(disp);
    o->data = buf; o->len = len;
    o->nscns = rd16(buf + 2);
    o->timdat = rd32(buf + 4);
    o->symptr = rd32(buf + 8);
    o->nsyms = rd32(buf + 12);
    o->opthdr = rd16(buf + 16);
    o->flags = rd16(buf + 18);
    size_t shoff = 20 + o->opthdr;
    if (shoff + (size_t)o->nscns * 40 > len) { lnk_error("fail to read section headers of file %s", disp); free(o); return NULL; }
    o->secs = xcalloc(o->nscns ? o->nscns : 1, sizeof(ISec));
    for (int i = 0; i < o->nscns; i++) {
        const u8 *h = buf + shoff + 40 * i;
        ISec *s = &o->secs[i];
        s->obj = o; s->idx = i + 1;
        memcpy(s->name, h, 8); s->name[8] = 0;
        s->paddr = rd32(h + 8);
        if (s->paddr) o->relocated = 1;
        s->size = rd32(h + 16);
        s->scnptr = rd32(h + 20);
        s->relptr = rd32(h + 24);
        s->lnnoptr = rd32(h + 28);
        s->nreloc = rd16(h + 32);
        s->nlnno = rd16(h + 34);
        s->flags = rd32(h + 36);
        if (s->relptr + (u64)s->nreloc * 10 > len)
            lnk_error("fail to read the relocation entries of section %s, file %s", s->name, disp);
        if (s->scnptr && (s->flags & STYP_BSS) == 0 && s->scnptr + ((s->size + 7) >> 3) > len)
            lnk_error("fail to copy data from section %s, file %s", s->name, disp);
    }
    /* string table */
    if (o->nsyms) {
        u64 so = o->symptr + (u64)o->nsyms * 18;
        if (so > len) { lnk_error("fail to read symbol table of file %s", disp); return o; }
        if (so + 4 <= len) { o->strlen_ = rd32(buf + so); if (so + o->strlen_ <= len && o->strlen_ >= 4) o->strtab = (const char *)buf + so; else o->strlen_ = 0; }
    }
    o->syms = xcalloc(o->nsyms ? o->nsyms : 1, sizeof(Sym));
    for (u32 i = 0; i < o->nsyms; ) {
        const u8 *r = buf + o->symptr + (u64)i * 18;
        Sym *s = &o->syms[i];
        if (rd32(r) == 0 && o->strtab) {
            u32 off = rd32(r + 4);
            s->name = (off < o->strlen_) ? xstrdup(o->strtab + off) : xstrdup("?");
        } else s->name = xstrndup((const char *)r, strnlen((const char *)r, 8));
        s->value = rd32(r + 8);
        s->scn = (int16_t)rd16(r + 12);
        s->type = rd16(r + 14);
        s->outidx = -1;
        s->scl = r[16];
        s->naux = r[17];
        for (u32 k = 1; k <= s->naux && i + k < o->nsyms; k++) o->syms[i + k].is_aux = 1;
        i += 1 + s->naux;
    }
    return o;
}

void obj_free_data(Obj *o) { (void)o; }

/* ---------------------------------------------------------------- archives */
typedef struct ArMember { u32 off; char *name; size_t size; } ArMember;
typedef struct Archive {
    char *path; u8 *buf; size_t len;
    u32 nsyms; u32 *symoff; char **symname;       /* from the symbol directory */
    VEC(u8) dummy;
    u8 *loaded;                                    /* per-symoff? use member table */
    ArMember *mem; size_t nmem;
    char *lname; size_t lnlen;                     /* long-name table */
} Archive;
static VEC(Archive *) g_libs;

static char *ar_member_name(Archive *a, const u8 *h)
{
    char nm[17]; memcpy(nm, h, 16); nm[16] = 0;
    if (nm[0] == '/' && isdigit((unsigned char)nm[1]) && a->lname) {
        size_t off = (size_t)atol(nm + 1);
        if (off < a->lnlen) {
            const char *s = a->lname + off; size_t e = 0;
            while (off + e < a->lnlen && s[e] != '/' && s[e] != '\n' && s[e]) e++;
            return xstrndup(s, e);
        }
    }
    int e = 15; while (e >= 0 && (nm[e] == ' ')) e--;
    if (e >= 0 && nm[e] == '/') e--;
    return xstrndup(nm, (size_t)(e + 1));
}

static Archive *archive_open(const char *path, u8 *buf, size_t len)
{
    Archive *a = xcalloc(1, sizeof *a);
    a->path = xstrdup(path); a->buf = buf; a->len = len;
    size_t pos = 8;
    int first = 1;
    while (pos + 60 <= len) {
        const u8 *h = buf + pos;
        char szs[11]; memcpy(szs, h + 48, 10); szs[10] = 0;
        size_t sz = (size_t)strtoull(szs, NULL, 10);
        if (pos + 60 + sz > len) { lnk_error("invalid archive size for member of %s", path); break; }
        const u8 *body = h + 60;
        if (h[0] == '/' && h[1] == ' ' && first) {                     /* symbol directory */
            first = 0;
            if (sz >= 4) {
                a->nsyms = rdbe32(body);
                a->symoff = xcalloc(a->nsyms + 1, sizeof(u32));
                a->symname = xcalloc(a->nsyms + 1, sizeof(char *));
                const u8 *np = body + 4 + 4 * (size_t)a->nsyms;
                const u8 *end = body + sz;
                if (np > end) { lnk_error("can't read archive symbol directory of archive %s", path); a->nsyms = 0; }
                for (u32 i = 0; i < a->nsyms; i++) {
                    a->symoff[i] = rdbe32(body + 4 + 4 * (size_t)i);
                    const u8 *e = np; while (e < end && *e) e++;
                    a->symname[i] = xstrndup((const char *)np, (size_t)(e - np));
                    np = e + 1;
                }
            }
        } else if (h[0] == '/' && h[1] == '/') {                        /* long names */
            a->lname = (char *)body; a->lnlen = sz;
        } else {
            first = 0;
            a->mem = xrealloc(a->mem, (a->nmem + 1) * sizeof *a->mem);
            a->mem[a->nmem].off = (u32)pos;
            a->mem[a->nmem].name = ar_member_name(a, h);
            a->mem[a->nmem].size = sz;
            a->nmem++;
        }
        pos += 60 + sz + (sz & 1);
    }
    if (!a->nsyms) {
        lnk_error("archive symbol directory is missing from archive %s", path);
    }
    return a;
}

/* per-member loaded flag, keyed by header offset */
static VEC(u32) g_loaded_members_dummy;
typedef struct LoadedKey { Archive *a; u32 off; } LoadedKey;
static VEC(LoadedKey) g_loaded;
static int member_loaded(Archive *a, u32 off)
{
    for (size_t i = 0; i < g_loaded.n; i++) if (g_loaded.v[i].a == a && g_loaded.v[i].off == off) return 1;
    return 0;
}

/* ------------------------------------------------------------ symbol entry */
static void enter_obj_symbols(Obj *o)
{
    for (u32 i = 0; i < o->nsyms; i += 1 + o->syms[i].naux) {
        Sym *s = &o->syms[i];
        if (!IS_EXT(s->scl)) continue;
        GSym *g = gsym_enter(s->name);
        s->g = g;
        if (s->scn > 0 || s->scn == N_ABS) {
            if (g->defined) {
                if (s->scl == C_DOTLABEL) continue;
                if (s->scn == N_ABS && g->absolute && g->value == s->value) continue;
                if (s->scn == N_ABS && g->absolute) lnk_error("absolute symbol %s being redefined", s->name);
                else lnk_error("symbol %s from file %s being redefined", s->name, o->disp);
                continue;
            }
            g->defined = 1; g->obj = o;
            if (s->scn == N_ABS) { g->absolute = 1; g->sec = NULL; }
            else { if (s->scn > o->nscns) { lnk_error("bad section number in symbol %s of %s", s->name, o->disp); continue; } g->sec = &o->secs[s->scn - 1]; }
            g->value = s->value; g->type = s->type; g->scl = s->scl;
        } else {
            if (!g->refed) { g->refed = 1; g->ref = o; }
        }
    }
}

static void add_object(Obj *o)
{
    o->idx = (int)g_objs.n;
    VPUSH(g_objs, o);
    enter_obj_symbols(o);
}

/* ------------------------------------------------------------- file search */
static char *try_open_path(const char *dir, const char *name)
{
    size_t n = (dir ? strlen(dir) : 0) + strlen(name) + 2;
    char *p = xmalloc(n);
    if (dir && *dir) {
        size_t dl = strlen(dir);
        sprintf(p, "%s%s%s", dir, (dir[dl - 1] == '/' || dir[dl - 1] == '\\') ? "" : "/", name);
    } else strcpy(p, name);
    char *r = resolve_path_ci(p);
    free(p);
    return r;
}

static char *find_file(const char *name)
{
    char *r = try_open_path(NULL, name);
    if (r) return r;
    for (size_t i = 0; i < g_incdirs.n; i++) { r = try_open_path(g_incdirs.v[i], name); if (r) return r; }
    const char *envs[] = { "GSP_C_DIR", "A_DIR", "GSP_A_DIR", NULL };
    for (int e = 0; envs[e]; e++) {
        const char *v = getenv(envs[e]);
        if (!v) continue;
        char *cp = xstrdup(v);
        for (char *t = strtok(cp, ";:"); t; t = strtok(NULL, ";:")) { r = try_open_path(t, name); if (r) { free(cp); return r; } }
        free(cp);
    }
    return NULL;
}

static u8 *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = xmalloc((size_t)n + 8);
    if (n > 0 && fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f);
    memset(b + n, 0, 8);
    *len = (size_t)n;
    return b;
}

static void pull_archive_members(void)
{
    int changed;
    do {
        changed = 0;
        for (size_t li = 0; li < g_libs.n; li++) {
            Archive *a = g_libs.v[li];
            for (u32 i = 0; i < a->nsyms; i++) {
                GSym *g = gsym_lookup(a->symname[i]);
                if (!g || g->defined || !g->refed) continue;
                u32 off = a->symoff[i];
                if (member_loaded(a, off)) continue;
                const u8 *h = a->buf + off;
                char szs[11]; memcpy(szs, h + 48, 10); szs[10] = 0;
                size_t sz = (size_t)strtoull(szs, NULL, 10);
                char *mn = ar_member_name(a, h);
                char disp[1024];
                snprintf(disp, sizeof disp, "%s : %s", a->path, mn);
                Obj *o = obj_from_buffer((u8 *)h + 60, sz, a->path, mn, disp);
                free(mn);
                LoadedKey k = { a, off }; VPUSH(g_loaded, k);
                if (!o) { lnk_error("library %s, member is of unknown type", a->path); continue; }
                o->in_archive = 1;
                add_object(o);
                changed = 1;
            }
        }
    } while (changed);
}

void load_inputs(void)
{
    for (size_t i = 0; i < g_input_names.n; i++) {
        const char *nm = g_input_names.v[i];
        char *path; const char *show = nm;
        if (nm[0] == '-' && nm[1] == 'l') {
            show = nm + 2;
            path = find_file(show);
            if (!path) { char *t = xmalloc(strlen(show) + 5); sprintf(t, "%s.lib", show); path = find_file(t); free(t); }
        } else path = find_file(nm);
        if (!path) { lnk_error("can't find input file %s", show); continue; }
        size_t len;
        u8 *buf = read_file(path, &len);
        if (!buf) { lnk_error("can't read file %s", nm); free(path); continue; }
        if (len >= 8 && !memcmp(buf, "!<arch>\n", 8)) {
            Archive *a = archive_open(nm[0] == '-' && nm[1] == 'l' ? show : nm, buf, len);
            VPUSH(g_libs, a);
            pull_archive_members();           /* resolve against what we have so far */
        } else {
            Obj *o = obj_from_buffer(buf, len, nm, NULL, nm);
            if (!o) {
                if (len >= 2) lnk_error("file %s is of unknown type: magic number = %04x", nm, rd16(buf));
                else lnk_error("can't read file header of file %s", nm);
                free(buf); free(path); continue;
            }
            add_object(o);
        }
        free(path);
    }
    pull_archive_members();
    /* -u symbols force library extraction too */
    for (size_t i = 0; i < g_undef_syms.n; i++) {
        GSym *g = gsym_enter(g_undef_syms.v[i]);
        g->user_u = 1; if (!g->refed) g->refed = 1;
    }
    pull_archive_members();
}
