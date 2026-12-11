/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Symbol addresses, assignments, relocation */
#include "gsplnk.h"
#include <stdlib.h>

/* ---------------------------------------------------- symbol addresses */
static void sym_addr_cb(GSym *g, void *arg)
{
    (void)arg;
    if (!g->defined || g->from_assign) return;
    if (g->absolute || !g->sec) { g->addr = g->value; g->addr_valid = 1; return; }
    if (!g->sec->os || !g->sec->os->allocated) { g->addr = g->value; g->addr_valid = 1; return; }
    /* a .label names the load-time address (code that copies itself to its run address uses it) */
    g->addr = (g->scl == C_DOTLABEL ? isec_loadaddr(g->sec) : isec_runaddr(g->sec)) + (u32)(g->value - isec_adj(g->sec));
    g->addr_valid = 1;
}

static void define_abs(const char *name, u64 v)
{
    GSym *g = gsym_enter(name);
    if (g->defined) return;
    g->defined = 1; g->absolute = 1; g->from_assign = 1; g->addr = v; g->addr_valid = 1; g->value = (u32)v;
    g->linker_defined = 1;
}

static void do_assign(Assign *as, u64 *dot, int in_section)
{
    int err = 0;
    i64 v = expr_eval_ctx(as->e, dot, 1, &err);
    if (err) return;
    GSym *g = gsym_enter(as->name);
    if (as->op != '=') {
        if (!g->defined) { lnk_error("symbol %s is undefined", as->name); return; }
        i64 o = (i64)g->addr;
        switch (as->op) { case '+': v = o + v; break; case '-': v = o - v; break; case '*': v = o * v; break; case '/': v = v ? o / v : o; break; }
    }
    if (g->defined && !g->from_assign) {
        if (g->absolute) lnk_error("absolute symbol %s being redefined", as->name);
        else lnk_error("symbol %s from file %s being redefined", as->name, g->obj ? g->obj->disp : "?");
        return;
    }
    (void)in_section;
    g->defined = 1; g->absolute = 1; g->from_assign = 1; g->addr = (u64)v; g->addr_valid = 1; g->value = (u32)v; g->sec = NULL;
}

void compute_symbols(void)
{
    gsym_foreach(sym_addr_cb, NULL);
    /* the C stack and heap sizes, for whichever of the two sections the inputs have */
    static const char *const cs[2][2] = { { ".stack", "__STACK_SIZE" }, { ".sysmem", "__SYSMEM_SIZE" } };
    for (int k = 0; k < 2; k++)
        for (size_t i = 0; i < g_outsecs.n; i++) {
            OSec *os = g_outsecs.v[i];
            if (os->size && !strcmp(os->name, cs[k][0])) define_abs(cs[k][1], stack_heap_bytes(cs[k][0]));
        }
    /* linker-provided symbols (not in relocatable output) */
    if (!g_opt.reloc_out || g_opt.absolute) {
    /* in output-section order, as the original lists them */
    for (size_t i = 0; i < g_outsecs.n; i++) {
        OSec *os = g_outsecs.v[i];
        const char *n1 = NULL, *n2 = NULL;
        if (os == g_text) { n1 = ".text"; n2 = "etext"; }
        else if (os == g_data) { n1 = ".data"; n2 = "edata"; }
        else if (os == g_bss) { n1 = ".bss"; n2 = "end"; }
        else if (g_opt.auto_init == 1 && !strcmp(os->name, ".cinit")) n1 = "cinit";
        else continue;
        GSym *x;
        define_abs(n1, os->vaddr);
        if ((x = gsym_lookup(n1)) && x->linker_defined) x->los = os;
        if (n2) { define_abs(n2, os->vaddr + os->size); if ((x = gsym_lookup(n2)) && x->linker_defined) x->los = os; }
    }
    if (g_opt.auto_init) {
        int table = 0;
        for (size_t i = 0; i < g_outsecs.n; i++) table |= !strcmp(((OSec *)g_outsecs.v[i])->name, ".cinit");
        if (g_opt.auto_init == 2 || !table) define_abs("cinit", (u64)(i64)-1);
    }
    }
    if (g_opt.auto_init) {
        if (g_opt.entry && strcmp(g_opt.entry, "_c_int00")) lnk_warn("entry point other than _c_int00 specified");
        else { GSym *e = gsym_lookup("_c_int00"); if (!e || !e->defined) { lnk_warn("entry point symbol _c_int00 undefined"); g_opt.list_c_int00 = 1; } }
    }
    /* assignments in SECTIONS (in output order), then top-level ones */
    for (size_t i = 0; i < g_outsecs.n; i++) {
        OSec *os = g_outsecs.v[i];
        if (!os->has_braces) continue;
        u64 dot = 0;
        /* walk items in order; need dot positions: replicate layout simply by section offsets */
        size_t pi = 0;
        (void)pi;
        for (size_t k = 0; k < os->items.n; k++) {
            InItem *ii = &os->items.v[k];
            if (!ii->is_assign) {
                /* advance dot past inputs matched by this item: use max end of its sections */
                continue;
            }
            /* dot at this point = end of all sections placed so far by earlier items */
            u64 end = 0;
            for (size_t j = 0; j < os->inputs.n; j++) { ISec *s = os->inputs.v[j]; if (s->size && s->off + s->size > end) end = s->off + s->size; }
            dot = os->vaddr + end;
            if (ii->as.name) do_assign(&ii->as, &dot, 1);
        }
    }
    for (size_t i = 0; i < g_top_assigns.n; i++) {
        u64 dot = 0;
        if (g_top_assigns.v[i].name) do_assign(&g_top_assigns.v[i], &dot, 0);
    }
}
