/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Linker expression evaluation */
#include "gsplnk.h"
#include <stdlib.h>

static u64 *g_dot;            /* current location counter (section relative, bits) */
static int g_syms_ok;         /* symbol lookups allowed (post allocation)          */
static int g_in_assign_ctx;

void eval_set_context(u64 *dot, int syms_ok) { g_dot = dot; g_syms_ok = syms_ok; }

OSec *find_osec_by_name(const char *name);

static i64 ev(Expr *e, int *err)
{
    switch (e->kind) {
    case E_NUM: return e->num;
    case E_DOT:
        if (!g_dot) { lnk_error("misuse of DOT symbol in assignment instruction"); *err = 1; return 0; }
        return (i64)*g_dot;
    case E_NAME: {
        if (!g_syms_ok) { lnk_error("undefined symbol in expression"); *err = 1; return 0; }
        GSym *g = gsym_lookup(e->name);
        if (!g || !g->defined || !g->addr_valid) { lnk_error("symbol %s is undefined", e->name); *err = 1; return 0; }
        return (i64)g->addr;
    }
    case E_NEG: return -ev(e->a, err);
    case E_LNOT: return !ev(e->a, err);
    case E_BNOT: return ~ev(e->a, err);
    case E_ALIGN: {
        i64 n = ev(e->a, err);
        if (!g_dot) { lnk_error("ALIGN illegal in this context"); *err = 1; return 0; }
        if (n <= 0) return (i64)*g_dot;
        return (i64)((*g_dot + (u64)n - 1) / (u64)n * (u64)n);
    }
    case E_PHY: {
        OSec *o = find_osec_by_name(e->name);
        if (!o) { lnk_error("phy of absolute symbol %s is illegal", e->name); *err = 1; return 0; }
        return (i64)o->paddr;
    }
    case E_BIN: {
        i64 a = ev(e->a, err), b = ev(e->b, err);
        switch (e->op) {
        case OP_ADD: return a + b;
        case OP_SUB: return a - b;
        case OP_MUL: return a * b;
        case OP_DIV: if (!b) { lnk_error("division by zero in expression"); *err = 1; return 0; } return a / b;
        case OP_MOD: if (!b) { lnk_error("division by zero in expression"); *err = 1; return 0; } return a % b;
        case OP_AND: return a & b;
        case OP_OR:  return a | b;
        case OP_LSH: return a << b;
        case OP_RSH: return (i64)((u64)a >> b);
        case OP_LT:  return a < b;
        case OP_GT:  return a > b;
        case OP_LE:  return a <= b;
        case OP_GE:  return a >= b;
        case OP_NE:  return a != b;
        case OP_EQ:  return a == b;
        case OP_LAND: return a && b;
        case OP_LOR:  return a || b;
        }
    }
    }
    return 0;
}

i64 expr_eval(Expr *e, int *err)
{
    u64 *sd = g_dot; int ss = g_syms_ok;
    if (!g_in_assign_ctx) { g_dot = NULL; g_syms_ok = 0; }   /* parse-time constants only */
    i64 v = ev(e, err);
    g_dot = sd; g_syms_ok = ss;
    return v;
}

/* evaluate with explicit context (used by allocator / assignment pass) */
i64 expr_eval_ctx(Expr *e, u64 *dot, int syms_ok, int *err)
{
    u64 *sd = g_dot; int ss = g_syms_ok;
    g_dot = dot; g_syms_ok = syms_ok;
    i64 v = ev(e, err);
    g_dot = sd; g_syms_ok = ss;
    return v;
}
