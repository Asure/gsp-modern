/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Output symbol table construction */
#include "gsplnk.h"
#include <stdlib.h>

typedef struct OutSym {
    char *name; u32 value; int scn; u16 type; u8 scl, naux; u8 aux[18];
} OutSym;
static struct { OutSym *v; size_t n, cap; } g_syms;

static void push(OutSym s) { VPUSH(g_syms, s); }

static int cmp_seq(const void *a, const void *b)
{
    u32 x = (*(GSym *const *)a)->seq, y = (*(GSym *const *)b)->seq;
    return x < y ? -1 : x > y;
}

static int scnum_of(ISec *s) { return s->os ? s->os->scnum : 0; }

static const u8 *raw_aux(Obj *o, u32 i) { return o->data + o->symptr + (u64)(i + 1) * 18; }

/* named with -u: listed even when nothing defines it */
static int forced(const char *name)
{
    for (size_t i = 0; i < g_undef_syms.n; i++)
        if (!strcmp(g_undef_syms.v[i], name)) return 1;
    return 0;
}

void symtab_build(int include_undefined)
{
    g_syms.n = 0;
    VEC(size_t) files = {0};
    size_t slot = 0;
    for (size_t oi = 0; oi < g_objs.n; oi++) {
        Obj *o = g_objs.v[oi];
        for (u32 i = 0; i < o->nsyms; i += 1 + o->syms[i].naux) {
            Sym *sy = &o->syms[i];
            if (sy->scl != C_FILE && sy->scl != C_STAT) continue;
            OutSym os; memset(&os, 0, sizeof os);
            os.name = sy->name; os.type = sy->type; os.scl = sy->scl; os.naux = sy->naux;
            os.scn = sy->scn; os.value = sy->value;
            if (sy->scl == C_STAT && sy->scn > 0 && sy->scn <= o->nscns) {
                ISec *s = &o->secs[sy->scn - 1];
                os.value = (u32)(isec_runaddr(s) + (u32)(sy->value - isec_adj(s))); os.scn = scnum_of(s);
            }
            if (sy->naux) memcpy(os.aux, raw_aux(o, i), 18);
            sy->outidx = (int)slot; slot += 1 + sy->naux;
            if (sy->scl == C_FILE) VPUSH(files, g_syms.n);
            push(os);
        }
    }
    size_t nloc = 0; for (size_t k = 0; k < g_syms.n; k++) nloc += 1 + g_syms.v[k].naux;
    for (size_t f = 0; f < files.n; f++) {
        size_t nextidx = nloc;
        if (f + 1 < files.n) { nextidx = 0; for (size_t k = 0; k < files.v[f + 1]; k++) nextidx += 1 + g_syms.v[k].naux; }
        g_syms.v[files.v[f]].value = (u32)nextidx;
    }
    free(files.v);
    /* globals in order of first appearance */
    size_t tot; GSym **all = gsym_sorted(&tot);
    qsort(all, tot, sizeof *all, cmp_seq);
    size_t idx = nloc;
    for (size_t i = 0; i < tot; i++) {
        GSym *g = all[i];
        OutSym os; memset(&os, 0, sizeof os);
        os.name = g->name; os.scl = g->defined && g->scl == C_DOTLABEL ? C_DOTLABEL : g->defined && g_opt.hide ? C_STAT : C_EXT; os.type = g->type;
        if (g->defined) {
            os.value = (u32)g->addr;
            if (g->los) os.scn = g->los->scnum;
            else if (g->absolute || !g->sec) os.scn = N_ABS;
            else os.scn = scnum_of(g->sec);
        } else if ((include_undefined && g->refed) || forced(g->name) || (g_opt.list_c_int00 && !strcmp(g->name, "_c_int00"))) { os.value = 0; os.scn = 0; }
        else { g->outidx = -1; continue; }
        g->outidx = (int)idx; idx++;
        push(os);
    }
    free(all);
}

size_t symtab_count(void) { size_t n = 0; for (size_t k = 0; k < g_syms.n; k++) n += 1 + g_syms.v[k].naux; return n; }

/* serialise: returns malloc'd buffer (symbols + string table) */
u8 *symtab_serialize(size_t *len)
{
    size_t nslots = symtab_count();
    size_t strsz = 4;
    for (size_t k = 0; k < g_syms.n; k++) { size_t l = strlen(g_syms.v[k].name); if (l > 8) strsz += l + 1; }
    u8 *b = xcalloc(nslots * 18 + strsz, 1);
    size_t keep = strsz > 4 ? strsz : 0;      /* no long names: no string table */
    size_t p = 0, so = 4;
    u8 *str = b + nslots * 18;
    for (size_t k = 0; k < g_syms.n; k++) {
        OutSym *s = &g_syms.v[k];
        u8 *r = b + p * 18;
        size_t l = strlen(s->name);
        if (l <= 8) memcpy(r, s->name, l);
        else { r[4] = (u8)so; r[5] = (u8)(so >> 8); r[6] = (u8)(so >> 16); r[7] = (u8)(so >> 24); memcpy(str + so, s->name, l + 1); so += l + 1; }
        r[8] = (u8)s->value; r[9] = (u8)(s->value >> 8); r[10] = (u8)(s->value >> 16); r[11] = (u8)(s->value >> 24);
        r[12] = (u8)s->scn; r[13] = (u8)((u32)s->scn >> 8);
        r[14] = (u8)s->type; r[15] = (u8)(s->type >> 8);
        r[16] = s->scl; r[17] = s->naux;
        if (s->naux) memcpy(r + 18, s->aux, 18);
        p += 1 + s->naux;
    }
    str[0] = (u8)strsz; str[1] = (u8)(strsz >> 8); str[2] = (u8)(strsz >> 16); str[3] = (u8)(strsz >> 24);
    *len = nslots * 18 + keep;
    return b;
}
