/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Relocation, COFF output, map file */
#include "gsplnk.h"
#include <stdlib.h>
#include <time.h>

static inline void w16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static inline void w32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static inline u32 r16(const u8 *p) { return (u32)(p[0] | (p[1] << 8)); }
static inline u32 r32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

static u32 g_timestamp;

/* --------------------------------------------------------- relocations */
static int reloc_target(Obj *o, ISec *s, const Reloc *r, u64 *target)
{
    if (r->symndx == 0xffff) { *target = isec_runaddr(s) - isec_adj(s); return 1; }
    if (r->symndx >= o->nsyms || o->syms[r->symndx].is_aux) {
        lnk_error("relocation symbol not found: index %ld, section %s, file %s", (long)r->symndx, s->name, o->disp);
        return 0;
    }
    Sym *sy = &o->syms[r->symndx];
    /* in a relocated (-r) object the data already holds the old absolute address of a symbol defined there */
    /* the same in any object for a .label defined there: the field holds the label's offset */
    u32 old = ((o->relocated || sy->scl == C_DOTLABEL) && sy->scn > 0 && sy->scn <= o->nscns) ? sy->value : 0;
    if (IS_EXT(sy->scl)) {
        GSym *g = gsym_lookup(sy->name);
        if (!g || !g->defined) { *target = 0; return 1; }   /* reported as undefined elsewhere */
        *target = g->addr - old; return 1;
    }
    if (sy->scn > 0 && sy->scn <= o->nscns) { *target = isec_runaddr(&o->secs[sy->scn - 1]) + (u32)(sy->value - isec_adj(&o->secs[sy->scn - 1])) - old; return 1; }
    if (sy->scn == N_ABS) { *target = sy->value; return 1; }
    *target = sy->value;
    return 1;
}

static void apply_relocs(Obj *o, ISec *s, u8 *buf)
{
    if (!s->nreloc) return;
    const u8 *rp = o->data + s->relptr;
    u64 base = isec_runaddr(s) - isec_adj(s);
    for (u32 i = 0; i < s->nreloc; i++, rp += 10) {
        Reloc r = { r32(rp), r32(rp + 4), (u16)r16(rp + 8) };
        u64 target;
        if (!reloc_target(o, s, &r, &target)) continue;
        u64 fo = s->off + (u32)(r.vaddr - isec_adj(s));
        switch (r.type) {
        case R_ABS: break;
        case R_RELLONG: { u32 v = bits_get(buf, fo, 32); bits_put(buf, fo, 32, v + (u32)target); break; }
        case R_RELWORD: { u32 v = bits_get(buf, fo, 16); bits_put(buf, fo, 16, (v + (u32)target) & 0xffff); break; }
        case R_GSPPCR16 /* 030: 32-bit, target subtracted */: { u32 v = bits_get(buf, fo, 32); bits_put(buf, fo, 32, v - (u32)target); break; }
        case R_GSPOPR32 /* 031: 16-bit PC-relative displacement in words */: {
            i64 old = (int16_t)bits_get(buf, fo, 16);
            i64 d = ((i64)target - (i64)base);
            i64 nv = old + d / 16;
            if (nv < -32768 || nv > 32767) {
                lnk_error("PC-relative displacement overflow at %08lx in section %s, file %s", (unsigned long)r.vaddr, o->disp, s->name);
            }
            bits_put(buf, fo, 16, (u32)nv & 0xffff);
            break;
        }
        default:
            lnk_error("illegal relocation type 0%o found in section %s, file %s", (unsigned)r.type, s->name, o->disp);
        }
    }
}

/* -------------------------------------------------------- section images */
static u8 *build_image(OSec *os)
{
    u64 nbytes = (os->size + 7) >> 3;
    u8 *buf = xcalloc((size_t)nbytes + 8, 1);
    u32 fill = os->has_fill ? os->fill : (g_opt.have_fill ? g_opt.fill : 0);
    if (fill) {
        /* the original restarts the 32-bit fill pattern at the start of every gap */
        u64 pos = 0;
        for (;;) {
            u64 nxt = os->size; int found = 0;
            for (size_t i = 0; i < os->inputs.n; i++) {
                ISec *s = os->inputs.v[i];
                if (!s->size || (s->flags & STYP_BSS) || !s->scnptr || s->off < pos) continue;
                if (!found || s->off < nxt) { nxt = s->off; found = 1; }
            }
            if (nxt > pos) { unsigned r = (unsigned)(pos % 32); u32 rot = r ? (fill << r) | (fill >> (32 - r)) : fill; bits_fill16(buf, pos, nxt - pos, rot, 32); }
            if (!found) break;
            u64 e = pos;
            for (size_t i = 0; i < os->inputs.n; i++) {
                ISec *s = os->inputs.v[i];
                if (!s->size || (s->flags & STYP_BSS) || !s->scnptr || s->off != nxt) continue;
                if (s->off + s->size > e) e = s->off + s->size;
            }
            pos = e > nxt ? e : nxt + 1;
        }
    }
    for (size_t i = 0; i < os->inputs.n; i++) {
        ISec *s = os->inputs.v[i];
        if (!s->size || (s->flags & STYP_BSS) || !s->scnptr) continue;
        bits_copy(buf, s->off, s->obj->data + s->scnptr, 0, s->size);
    }
    return buf;
}

/* Per object (load order): report its undefined symbols, then relocate it. */
static int link_objects(void)
{
    int n = 0;
    for (size_t i = 0; i < g_objs.n; i++) {
        Obj *o = g_objs.v[i];
        for (u32 k = 0; k < o->nsyms; k += 1 + o->syms[k].naux) {
            Sym *sy = &o->syms[k];
            if (!IS_EXT(sy->scl) || sy->scn != N_UNDEF || (g_opt.reloc_out && !g_opt.absolute)) continue;
            GSym *g = gsym_lookup(sy->name);
            if (!g || g->defined || g->reported) continue;
            if (n == 0)
                printf("\nundefined                        first referenced\n symbol                              in file\n---------                        ----------------\n");
            g->reported = 1; n++;
            printf("%-32.32s %s\n", sy->name, o->disp);
        }
        for (int k = 0; k < o->nscns; k++) {
            ISec *s = &o->secs[k];
            if (!s->size || (s->flags & STYP_BSS) || !s->os || !s->os->img) continue;
            apply_relocs(o, s, s->os->img);
        }
    }
    return n;
}

/* -------------------------------------------------------------- the writer */
static u32 out_hdr_flags(void)
{
    u32 base = 0, hv = 0;
    for (size_t i = 0; i < g_objs.n; i++) {
        u32 f = g_objs.v[i]->flags;
        base |= f & 0x100;
        if ((f & 0x30) > hv) hv = f & 0x30;
    }
    u32 fl = base | hv | 0x3;
    if (g_opt.strip) fl |= 0xc;
    return fl;
}

void symtab_build(int include_undefined);
size_t symtab_count(void);
u8 *symtab_serialize(size_t *len);

static u32 reloc_new_index(Obj *o, const Reloc *r)
{
    if (r->symndx == 0xffff) return 0xffff;
    if (r->symndx >= o->nsyms) return 0;
    Sym *sy = &o->syms[r->symndx];
    if (IS_EXT(sy->scl)) { GSym *g = gsym_lookup(sy->name); return g && g->outidx >= 0 ? (u32)g->outidx : 0; }
    return sy->outidx >= 0 ? (u32)sy->outidx : 0;
}

void do_relocs_and_write(void)
{
    compute_symbols();
    if (g_errors) { lnk_error("errors in input - %s not built", g_opt.outfile ? g_opt.outfile : "a.out"); return; }

    for (size_t i = 0; i < g_outsecs.n; i++) {
        OSec *os = g_outsecs.v[i];
        if (os->allocated && (os->paddr & 7) && !(os->flags & STYP_DSECT))
            lnk_warn("section %.8s starts on an odd byte boundary!", os->name);
    }

    size_t nsc = g_outsecs.n;
    u8 **img = xcalloc(nsc ? nsc : 1, sizeof *img);
    u64 off = 20 + 28 + 40 * (u64)nsc;
    for (size_t i = 0; i < nsc; i++) {
        OSec *os = g_outsecs.v[i];
        if (os->initialized && os->size && !(os->type == ST_DSECT) && !(os->type == ST_NOLOAD)) {
            img[i] = os->img = build_image(os);
            os->scnptr = off;
            off += (os->size + 7) >> 3;
        }
    }
    int nundef = link_objects();
    if (g_opt.reloc_out) g_errors = 0;      /* relocation diagnostics are not fatal for -r */
    if (nundef && !g_opt.reloc_out) { lnk_error("symbol referencing errors - %s not built", g_opt.outfile); return; }
    if (g_errors) { lnk_error("errors in input - %s not built", g_opt.outfile); return; }

    int want_syms = !g_opt.strip || g_opt.reloc_out;
    if (want_syms) symtab_build(g_opt.reloc_out);

    /* relocation entries (for -r) */
    u8 **relbuf = xcalloc(nsc ? nsc : 1, sizeof *relbuf);
    u32 *nrel = xcalloc(nsc ? nsc : 1, sizeof *nrel);
    u64 *relptr = xcalloc(nsc ? nsc : 1, sizeof *relptr);
    if (g_opt.reloc_out) {
        for (size_t i = 0; i < nsc; i++) {
            OSec *os = g_outsecs.v[i];
            if (!img[i]) continue;
            size_t cnt = 0;
            for (size_t k = 0; k < os->inputs.n; k++) cnt += os->inputs.v[k]->size ? os->inputs.v[k]->nreloc : 0;
            if (cnt > 0xffff) { lnk_error("too many relocation entries (%zu) in section %.8s for COFF0 output", cnt, os->name); continue; }
            u8 *rb = xcalloc(cnt * 10 + 1, 1); size_t n = 0;
            for (size_t k = 0; k < os->inputs.n; k++) {
                ISec *s = os->inputs.v[k];
                if (!s->size) continue;
                const u8 *rp = s->obj->data + s->relptr;
                for (u32 j = 0; j < s->nreloc; j++, rp += 10) {
                    Reloc r = { r32(rp), r32(rp + 4), (u16)r16(rp + 8) };
                    w32(rb + n * 10, (u32)(isec_runaddr(s) + (u32)(r.vaddr - isec_adj(s))));
                    w32(rb + n * 10 + 4, reloc_new_index(s->obj, &r));
                    w16(rb + n * 10 + 8, r.type);
                    n++;
                }
            }
            relbuf[i] = rb; nrel[i] = (u32)n;
        }
        for (size_t i = 0; i < nsc; i++) if (relbuf[i] && nrel[i]) { relptr[i] = off; off += (u64)nrel[i] * 10; }
    }
    if (g_errors) return;

    u8 *symbuf = NULL; size_t symlen = 0, nslots = 0;
    if (want_syms) { symbuf = symtab_serialize(&symlen); nslots = symtab_count(); }

    /* entry point */
    u64 entry = 0;
    const char *en = g_opt.entry ? g_opt.entry : "_c_int00";
    GSym *eg = gsym_lookup(en);
    if (!eg || !eg->defined) eg = gsym_lookup("_main");      /* the original's second choice */
    if (eg && eg->defined) entry = eg->addr;

    FILE *f = fopen(g_opt.outfile, "wb");
    if (!f) { lnk_error("can't create output file %s", g_opt.outfile); return; }
    u8 hdr[20 + 28];
    memset(hdr, 0, sizeof hdr);
    w16(hdr, F_MAGIC_TMS340); w16(hdr + 2, (u32)nsc);
    w32(hdr + 4, g_timestamp);
    w32(hdr + 8, want_syms ? (u32)off : 0); w32(hdr + 12, (u32)nslots);
    w16(hdr + 16, 28);
    /* -r output is not executable; -a -r is, unless symbols are still unresolved */
    u32 hflags = out_hdr_flags();
    if (g_opt.reloc_out) hflags &= g_opt.absolute && !nundef ? ~0xdu : ~0xfu;
    w16(hdr + 18, hflags);
    if (nundef && g_opt.absolute) lnk_warn("output file %s not executable", g_opt.outfile);
    u8 *oh = hdr + 20;
    w16(oh, 0x108); w16(oh + 2, 0x262);
    w32(oh + 4, g_text ? (u32)g_text->size : 0);
    w32(oh + 8, g_data ? (u32)g_data->size : 0);
    w32(oh + 12, g_bss ? (u32)g_bss->size : 0);
    w32(oh + 16, (u32)entry);
    w32(oh + 20, g_text ? (u32)g_text->vaddr : 0);
    w32(oh + 24, g_data ? (u32)g_data->vaddr : 0);
    fwrite(hdr, 1, 48, f);
    for (size_t i = 0; i < nsc; i++) {
        OSec *os = g_outsecs.v[i];
        u8 sh[40]; memset(sh, 0, sizeof sh);
        memcpy(sh, os->name, strnlen(os->name, 8));
        w32(sh + 8, (u32)os->vaddr); w32(sh + 12, (u32)os->paddr);   /* as GSPLNK: s_paddr = run, s_vaddr = load */
        w32(sh + 16, (u32)os->size); w32(sh + 20, (u32)os->scnptr);
        w32(sh + 24, (u32)relptr[i]);
        w16(sh + 32, nrel[i]);
        w32(sh + 36, os->flags);
        fwrite(sh, 1, 40, f);
    }
    for (size_t i = 0; i < nsc; i++) {
        if (!img[i]) continue;
        fwrite(img[i], 1, (size_t)((g_outsecs.v[i]->size + 7) >> 3), f);
        free(img[i]);
    }
    for (size_t i = 0; i < nsc; i++) if (relbuf[i]) { fwrite(relbuf[i], 1, (size_t)nrel[i] * 10, f); free(relbuf[i]); }
    if (symbuf) { fwrite(symbuf, 1, symlen, f); free(symbuf); }
    free(img); free(relbuf); free(nrel); free(relptr);
    if (fclose(f) != 0) lnk_error("cannot complete output file %s. write error.", g_opt.outfile);
}

void set_timestamp(u32 t) { g_timestamp = t; }
