/* gspa: TMS34010 instruction encoder.  GPL-2.0-or-later */
#include "gspa.h"

extern u64 g_pc; extern int g_pc_sect;
extern int g_walk_emit;
extern int g_changed;

enum { C_RR, C_R1, C_NONE, C_SHIFT, C_KADD, C_IMMI, C_JR, C_JA, C_DSJ, C_CALLR, C_CALLA, C_MOVE, C_MOVB, C_MOVI,
       C_PIXT, C_MMTM, C_PIXBLT, C_FILL, C_SETF, C_TRAP, C_RETS, C_LINE, C_EXTF, C_BTST, C_BLMOVE };
typedef struct { const char *name; int cls; unsigned base, aux, aux2; } Ins;

static const Ins itab[] = {
    {"add", C_RR, 0x4000}, {"addc", C_RR, 0x4200}, {"sub", C_RR, 0x4400}, {"subb", C_RR, 0x4600}, {"cmp", C_RR, 0x4800},
    {"and", C_RR, 0x5000}, {"andn", C_RR, 0x5200}, {"or", C_RR, 0x5400}, {"xor", C_RR, 0x5600},
    {"divs", C_RR, 0x5800}, {"divu", C_RR, 0x5a00}, {"mpys", C_RR, 0x5c00}, {"mpyu", C_RR, 0x5e00},
    {"lmo", C_RR, 0x6a00}, {"mods", C_RR, 0x6c00}, {"modu", C_RR, 0x6e00},
    {"cmpxy", C_RR, 0xe400}, {"cpw", C_RR, 0xe600}, {"cvxyl", C_RR, 0xe800}, {"drav", C_RR, 0xf600},
    {"addxy", C_RR, 0xe000}, {"subxy", C_RR, 0xe200}, {"movx", C_RR, 0xec00}, {"movy", C_RR, 0xee00},
    {"btst", C_BTST, 0x4a00, 0x1c00},
    {"abs", C_R1, 0x0380}, {"neg", C_R1, 0x03a0}, {"negb", C_R1, 0x03c0}, {"not", C_R1, 0x03e0},
    {"rev", C_R1, 0x0020}, {"getpc", C_R1, 0x0140}, {"getst", C_R1, 0x0180}, {"putst", C_R1, 0x01a0},
    {"exgpc", C_R1, 0x0120}, {"jump", C_R1, 0x0160}, {"call", C_R1, 0x0920},
    {"sext", C_EXTF, 0x0500}, {"zext", C_EXTF, 0x0520}, {"exgf", C_EXTF, 0xd500},
    {"nop", C_NONE, 0x0300}, {"emu", C_NONE, 0x0100}, {"clrc", C_NONE, 0x0320}, {"setc", C_NONE, 0x0de0},
    {"dint", C_NONE, 0x0360}, {"eint", C_NONE, 0x0d60}, {"popst", C_NONE, 0x01c0}, {"pushst", C_NONE, 0x01e0},
    {"reti", C_NONE, 0x0940},
    {"rets", C_RETS, 0x0960}, {"trap", C_TRAP, 0x0900}, {"setf", C_SETF, 0x0540}, {"line", C_LINE, 0xdf1a},
    {"sla", C_SHIFT, 0x6000, 0x2000, 0}, {"sll", C_SHIFT, 0x6200, 0x2400, 0}, {"sra", C_SHIFT, 0x6400, 0x2800, 1},
    {"srl", C_SHIFT, 0x6600, 0x2c00, 1}, {"rl", C_SHIFT, 0x6800, 0x3000, 0},
    {"addk", C_KADD, 0x1000}, {"subk", C_KADD, 0x1400}, {"movk", C_KADD, 0x1800},
    {"addi", C_IMMI, 0x0b00, 0x0b20, 0}, {"subi", C_IMMI, 0x0be0, 0x0d00, 1}, {"cmpi", C_IMMI, 0x0b40, 0x0b60, 1},
    {"andi", C_IMMI, 0, 0x0b80, 1}, {"andni", C_IMMI, 0, 0x0b80, 0}, {"ori", C_IMMI, 0, 0x0ba0, 0}, {"xori", C_IMMI, 0, 0x0bc0, 0},
    {"movi", C_MOVI, 0x09c0, 0x09e0}, {"clr", C_R1, 0x5600, 1}, {"inc", C_R1, 0x1020}, {"dec", C_R1, 0x1420},
    {"move", C_MOVE}, {"movb", C_MOVB}, {"pixt", C_PIXT}, {"mmtm", C_MMTM, 0x0980}, {"mmfm", C_MMTM, 0x09a0},
    {"pixblt", C_PIXBLT}, {"fill", C_FILL},
    {"callr", C_CALLR, 0x0d3f}, {"calla", C_CALLA, 0x0d5f},
    /* 34020 additions (only with -v20); encodings checked against GSPA.EXE -v20 */
    {"cmpk", C_KADD, 0x3400}, {"clrs", C_R1, 0x4400, 1}, {"rpix", C_R1, 0x0280}, {"addxyi", C_IMMI, 0, 0x0c00, 0},
    {"blmove", C_BLMOVE, 0x00f0}, {"setcdp", C_NONE, 0x0273}, {"setcsp", C_NONE, 0x0251}, {"setcmp", C_NONE, 0x02fb},
    {"dsj", C_DSJ, 0x0d80, 1}, {"dsjeq", C_DSJ, 0x0da0, 0}, {"dsjne", C_DSJ, 0x0dc0, 0}, {"dsjs", C_DSJ, 0x3800, 2},
};
#define NITAB ((int)(sizeof itab / sizeof itab[0]))

static const struct { const char *n; int cc; } cctab[] = {
    {"uc",0},{"p",1},{"lo",8},{"hi",3},{"ls",2},{"hs",9},{"lt",4},{"gt",7},{"le",6},{"ge",5},{"eq",10},{"ne",11},
    {"c",8},{"nc",9},{"b",8},{"nb",9},{"z",10},{"nz",11},{"v",12},{"nv",13},{"n",14},{"nn",15},
    {"xgt",5},{"xle",4},{"xn",12},{"xnn",13},{"xnz",15},{"xz",14},{"ygt",3},{"yle",2},{"yn",8},{"ynn",9},{"ynz",11},{"yz",10},{"xlt",12},{"xge",13},{"xeq",14},{"xne",15},{"ylt",8},{"yge",9},{"yeq",10},{"yne",11},
};
#define NCC ((int)(sizeof cctab / sizeof cctab[0]))

#define ID_JR 1000
#define ID_JA 2000

static int is_v20_only(const char *b) {
    static const char *const n[] = {"cmpk", "clrs", "rpix", "addxyi", "blmove", "setcdp", "setcsp", "setcmp"};
    for (size_t i = 0; i < sizeof n / sizeof n[0]; i++) if (!strcmp(n[i], b)) return 1;
    return 0;
}

int insn_lookup(const char *op) {
    char b[16]; size_t n = strlen(op);
    if (n >= sizeof b) return -1;
    for (size_t i = 0; i <= n; i++) b[i] = (char)tolower((unsigned char)op[i]);
    for (int i = 0; i < NITAB; i++) if (!strcmp(itab[i].name, b)) return !g_v20 && is_v20_only(b) ? -1 : i;
    if (b[0] == 'j' && b[1] == 'r' && !b[2]) { for (int i = 0; i < NCC; i++) if (!strcmp(cctab[i].n, "uc")) return ID_JR + i; }   /* bare JR = JRUC */
    if (b[0] == 'j' && b[1] == 'r') for (int i = 0; i < NCC; i++) if (!strcmp(cctab[i].n, b + 2)) return ID_JR + i;
    if (b[0] == 'j' && b[1] == 'a' && !b[2]) { for (int i = 0; i < NCC; i++) if (!strcmp(cctab[i].n, "uc")) return ID_JA + i; }   /* bare JA = JAUC */
    if (b[0] == 'j' && b[1] == 'a') for (int i = 0; i < NCC; i++) if (!strcmp(cctab[i].n, b + 2)) return ID_JA + i;
    return -1;
}

/* ---------------- operands ---------------- */
typedef enum { O_NONE, O_REG, O_IND, O_POST, O_PRE, O_DISP, O_XY, O_ABS, O_IMM } OK;
typedef struct { OK k; int file, reg; char *e; } Opd;

static int parse_reg(const char *s, int *file, int *reg, int *len) {
    const char *p = s;
    if ((p[0] == 's' || p[0] == 'S') && (p[1] == 'p' || p[1] == 'P') && !is_ident_char((unsigned char)p[2])) { *file = -1; *reg = 15; *len = 2; return 1; }
    if (p[0] == 'a' || p[0] == 'A' || p[0] == 'b' || p[0] == 'B') {
        int f = (p[0] == 'b' || p[0] == 'B');
        if (isdigit((unsigned char)p[1])) {
            int n = p[1] - '0', l = 2;
            if (isdigit((unsigned char)p[2])) { n = n * 10 + p[2] - '0'; l = 3; }
            if (isalnum((unsigned char)p[l]) || p[l] == '_' || p[l] == '$') return 0;
            if (n > 15) return 0;
            *file = f; *reg = n; *len = l; return 1;
        }
    }
    return 0;
}

static int parse_opd(const char *s, Opd *o) {
    memset(o, 0, sizeof *o);
    int l;
    if (!*s) { o->k = O_NONE; return 1; }
    if (parse_reg(s, &o->file, &o->reg, &l) && (!s[l] || (s[l] == ':' && !s[l + 1]))) { o->k = O_REG; return 1; }
    if (s[0] == '@') { o->k = O_ABS; o->e = xstrdup(s + 1); return 1; }
    if (s[0] == '*' || (s[0] == '-' && s[1] == '*')) {
        const char *p = s + 1; int pre = 0;
        if (s[0] == '-') { pre = 1; p++; }
        else if (*p == '-') { pre = 1; p++; }
        if (!parse_reg(p, &o->file, &o->reg, &l)) return 0;
        p += l;
        if (pre) { if (*p) return 0; o->k = O_PRE; return 1; }
        if (!*p) { o->k = O_IND; return 1; }
        if (*p == '+' && !p[1]) { o->k = O_POST; return 1; }
        if (!strcasecmp(p, ".xy")) { o->k = O_XY; return 1; }
        if (*p == '(') {
            size_t n = strlen(p);
            if (p[n - 1] != ')') return 0;
            o->k = O_DISP; o->e = xstrndup(p + 1, n - 2); return 1;
        }
        return 0;
    }
    o->k = O_IMM; o->e = xstrdup(s); return 1;
}

static void put16(unsigned w) { emit_bits(w & 0xffff, 16); }

static int eval_abs_val(const char *e, i64 *v) {
    Val x; const char *end;
    if (!expr_eval(e, &end, &x, 0)) return 0;
    if (*end) { err("EXPRESSION NOT TERMINATED PROPERLY"); return 0; }
    if (x.k != V_ABS) { err("ABSOLUTE VALUE REQUIRED"); return 0; }
    *v = x.v; return 1;
}

static void put_val32(const char *e) {
    Val x; const char *end;
    if (!expr_eval(e, &end, &x, 0)) { emit_bits(0, 32); return; }
    if (*end) { err("EXPRESSION NOT TERMINATED PROPERLY"); emit_bits(0, 32); return; }
    emit_value(&x, 32);
}

static int disp16(const char *e, i64 *d) {
    i64 v; if (!eval_abs_val(e, &v)) return 0;
    if (v < -32768 || v > 32767) { err("INDIRECT DISPLACEMENT OUT OF BOUNDS"); return 0; }
    *d = v; return 1;
}

#define NEEDOP(n) do { if (nargs < (n)) { err("OPERAND MISSING"); goto done; } } while (0)
#define FILEBIT(o) (((o).file < 0 ? 0 : (o).file) << 4)

static int is_mem(OK k) { return k == O_IND || k == O_POST || k == O_PRE || k == O_DISP; }

static void do_move(Opd *a, Opd *b, int fs, int byte, int nargs) {
    unsigned w = 0; i64 d1 = 0, d2 = 0; int nd = 0; int absA = 0, absB = 0;
    if (a->k == O_REG && b->k == O_REG && !byte) {
        if (fs) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); return; }
        if (a->file == b->file) w = 0x4c00 | a->reg << 5 | FILEBIT(*a) | b->reg;
        else w = 0x4e00 | a->reg << 5 | FILEBIT(*a) | b->reg;
        put16(w); return;
    }
    if (is_mem(a->k) && b->k == O_REG) {
        if (a->file != b->file) { err("REGISTERS IN OPPOSITE FILES"); return; }
        unsigned base;
        if (byte) {
            if (a->k == O_IND) base = 0x8e00; else if (a->k == O_DISP) base = 0xae00; else { err("INVALID OPERAND COMBINATION - CHECK VERSION"); return; }
        } else base = a->k == O_IND ? 0x8400 : a->k == O_POST ? 0x9400 : a->k == O_PRE ? 0xa400 : 0xb400;
        w = base | a->reg << 5 | FILEBIT(*a) | b->reg;
        if (a->k == O_DISP) { if (!disp16(a->e, &d1)) return; nd = 1; }
        if (fs && !byte) w |= 0x200;
    } else if (a->k == O_REG && is_mem(b->k)) {
        if (a->file != b->file) { err("REGISTERS IN OPPOSITE FILES"); return; }
        unsigned base;
        if (byte) {
            if (b->k == O_IND) base = 0x8c00; else if (b->k == O_DISP) base = 0xac00; else { err("INVALID OPERAND COMBINATION - CHECK VERSION"); return; }
        } else base = b->k == O_IND ? 0x8000 : b->k == O_POST ? 0x9000 : b->k == O_PRE ? 0xa000 : 0xb000;
        w = base | a->reg << 5 | FILEBIT(*a) | b->reg;
        if (b->k == O_DISP) { if (!disp16(b->e, &d1)) return; nd = 1; }
        if (fs && !byte) w |= 0x200;
    } else if (is_mem(a->k) && is_mem(b->k)) {
        if (a->file != b->file) { err("REGISTERS IN OPPOSITE FILES"); return; }
        unsigned base;
        if (!byte && a->k == O_PRE && b->k == O_PRE) base = 0xa800;
        else if (!byte && a->k == O_DISP && b->k == O_POST) { base = 0xd000; }
        else if (byte) {
            if (a->k == O_IND && b->k == O_IND) base = 0x9c00; else if (a->k == O_DISP && b->k == O_DISP) base = 0xbc00; else { err("INVALID OPERAND COMBINATION - CHECK VERSION"); return; }
        } else {
            if (a->k == O_IND && b->k == O_IND) base = 0x8800;
            else if (a->k == O_POST && b->k == O_POST) base = 0x9800;
            else if (a->k == O_DISP && b->k == O_DISP) base = 0xb800;
            else { err("INVALID OPERAND COMBINATION - CHECK VERSION"); return; }
        }
        w = base | a->reg << 5 | FILEBIT(*a) | b->reg;
        if (a->k == O_DISP && b->k == O_POST) { if (!disp16(a->e, &d1)) return; nd = 1; }
        else if (a->k == O_DISP) { if (!disp16(a->e, &d1) || !disp16(b->e, &d2)) return; nd = 2; }
        if (fs && !byte) w |= 0x200;
    } else if (a->k == O_ABS && b->k == O_POST && !byte) {
        w = 0xd400 | FILEBIT(*b) | b->reg; absA = 1; if (fs) w |= 0x200;
    } else if (a->k == O_PRE && b->k == O_PRE && !byte) {
        if (a->file != b->file) { err("REGISTERS IN OPPOSITE FILES"); return; }
        w = 0xa800 | a->reg << 5 | FILEBIT(*a) | b->reg; if (fs) w |= 0x200;
    } else if (a->k == O_DISP && b->k == O_POST && !byte) {
        if (a->file != b->file) { err("REGISTERS IN OPPOSITE FILES"); return; }
        w = 0xd000 | a->reg << 5 | FILEBIT(*a) | b->reg; if (fs) w |= 0x200;
        if (!disp16(a->e, &d1)) return;
        nd = 1;
    } else if (a->k == O_ABS && b->k == O_REG) {
        w = (byte ? 0x07e0 : 0x05a0) | FILEBIT(*b) | b->reg; absA = 1;
        if (fs && !byte) w |= 0x200;
    } else if (a->k == O_REG && b->k == O_ABS) {
        w = (byte ? 0x05e0 : 0x0580) | FILEBIT(*a) | a->reg; absB = 1;
        if (fs && !byte) w |= 0x200;
    } else if (a->k == O_ABS && b->k == O_ABS) {
        w = byte ? 0x0340 : 0x05c0; absA = absB = 1;
        if (fs && !byte) w |= 0x200;
    } else { err("INVALID OPERAND COMBINATION - CHECK VERSION"); return; }
    (void)nargs;
    put16(w);
    if (nd >= 1) put16((unsigned)d1 & 0xffff);
    if (nd == 2) put16((unsigned)d2 & 0xffff);
    if (absA) put_val32(a->e);
    if (absB) put_val32(b->e);
    (void)d2;
}

/* resolve a branch target: returns 1 and sets *disp_bits relative to 'from' if ok; *known=0 if undefined this walk */
static int branch_target2(const char *e, u64 from, i64 *rel, int *known, Val *vout);
static int plain_sym(const char *e) {   /* auto-short branches need a bare symbol operand */
    while (isspace((unsigned char)*e)) e++;
    if (!is_ident_start((unsigned char)*e) || (*e == '$' && !is_ident_char((unsigned char)e[1]))) return 0;
    const char *p = e; while (is_ident_cont((unsigned char)*p)) p++;
    if (p - e > 2 && p[-2] == '.' && (p[-1] == 's' || p[-1] == 'S' || p[-1] == 'l' || p[-1] == 'L')) {}
    while (isspace((unsigned char)*p)) p++;
    return !*p;
}
int g_walk_id_get(void); extern int g_szchg, g_szimm; int g_jumps_seen; int g_sechg[64], g_secjmp[64];
int g_br_force;     /* 1 = operand had .S suffix, 2 = .L */
static int is_local_label(const char *a) {   /* $1 .. $9, with an optional .s/.l */
    while (*a == ' ' || *a == '\t') a++;
    return a[0] == '$' && isdigit((unsigned char)a[1]) && (!a[2] || a[2] == '.' || isspace((unsigned char)a[2]));
}
static int branch_target(const char *e0, u64 from, i64 *rel, int *known, Val *vout) {

    char *ebuf = xstrdup(e0); const char *e = ebuf; g_br_force = 0;
    { size_t l = strlen(ebuf); while (l && isspace((unsigned char)ebuf[l - 1])) ebuf[--l] = 0;
      if (l > 2 && ebuf[l - 2] == '.' && (ebuf[l - 1] == 's' || ebuf[l - 1] == 'S')) { g_br_force = 1; ebuf[l - 2] = 0; }
      else if (l > 2 && ebuf[l - 2] == '.' && (ebuf[l - 1] == 'l' || ebuf[l - 1] == 'L')) { g_br_force = 2; ebuf[l - 2] = 0; } }
    int rc = branch_target2(e, from, rel, known, vout);
    free(ebuf); return rc;
}
static int branch_target2(const char *e, u64 from, i64 *rel, int *known, Val *vout) {
    Val v; const char *end;
    expr_undef_seen = 0; expr_stale_seen = 0;
    if (!expr_eval(e, &end, &v, 0)) { *known = 0; return 0; }
    if (*end) { err("EXPRESSION NOT TERMINATED PROPERLY"); *known = 0; return 0; }
    *vout = v;
    if (v.k == V_EXT) { *known = 1; return -1; }                 /* external */
    *known = !expr_undef_seen;
    if (!g_walk_emit && cur_stmt && v.k == V_REL && g_walk_id_get() >= 2 && plain_sym(e)) {
        /* the original relaxes Jacobi-style: every distance is measured in the previous pass's layout */
        Sym *ts = sym_find(e);
        if (ts && ts->is_def && ts->kind == SY_LABEL && v.sect == g_pc_sect) {
            i64 tgt = ts->stamp == g_walk_id_get() ? ts->pval : ts->val;
            *rel = tgt - (i64)(cur_stmt->paddr + 16); return 1;
        }
    }
    if (expr_stale_seen && !g_walk_emit && cur_stmt) from = from - g_pc + cur_stmt->paddr;   /* forward label: compare in the previous walk's coordinates */
    if (v.k == V_ABS) { *rel = v.v - (i64)from; return 2; }      /* absolute target */
    if (v.sect != g_pc_sect) { *known = 1; return sects[v.sect].is_bss ? -2 : -1; }   /* other code section: long form + section-relative PC reloc */
    *rel = v.v - (i64)from;
    return 1;
}

void insn_emit(int id, const char *argstr, Stmt *st) {
    char *args[40]; int nargs = split_args(argstr, args, 40);
    Opd o[3]; int nopd = 0;
    memset(o, 0, sizeof o);
    if (nargs > 40) nargs = 40;
    /* trailing-operand warning handled per class */
    int bad = 0;
    for (int i = 0; i < nargs && i < 3; i++) { if (!parse_opd(args[i], &o[i])) { bad = 1; break; } nopd++; }
    if (bad) { err("SYNTAX ERROR"); goto done; }
    if (id < NITAB && itab[id].cls == C_MOVE && nopd >= 2 && o[0].k == O_REG && o[1].k == O_REG)
        for (int i = 0; i < 2; i++) if (o[i].file < 0) o[i].file = 0;   /* register to register: SP is A15 */
    {   /* SP is file-neutral: adopt the register file of the other operands */
        int f = -1;
        for (int i = 0; i < nopd; i++) if (o[i].k != O_NONE && o[i].k != O_ABS && o[i].k != O_IMM && o[i].file >= 0) { f = o[i].file; break; }
        if (f < 0 && id < NITAB && itab[id].cls == C_MMTM)
            for (int i = 1; i < nargs; i++) { Opd r; if (parse_opd(args[i], &r) && r.k == O_REG && r.file >= 0) { f = r.file; break; } }
        for (int i = 0; i < nopd; i++) if (o[i].file < 0 && o[i].k != O_NONE && o[i].k != O_ABS && o[i].k != O_IMM) o[i].file = f < 0 ? 0 : f;
    }

    if (id >= ID_JA) {
        int cc = cctab[id - ID_JA].cc; NEEDOP(1);
        put16(0xc080 | cc << 8); put_val32(args[0]); goto done;
    }
    if (id >= ID_JR) {
        g_jumps_seen = 1;
        int cc = cctab[id - ID_JR].cc; NEEDOP(1);
        i64 rel = 0; int known = 0; Val tv;
        int r = branch_target(args[0], g_pc + 16, &rel, &known, &tv);
        int local = is_local_label(args[0]);   /* the original: always long, with a relocation */
        if (!local) g_secjmp[cur_sect] = 1;      /* local jumps are not relaxed: no PASS 1.n for them */
        int longf = st->szmode == 2 || g_br_force == 2 || (g_br_force != 1 && (local || !plain_sym(args[0])));
        if (r == -2) { err("NO JUMPS TO SYMBOLS NOT IN CURRENT SECTION"); goto done; }
        if (r == -1) {
            put16(0xc000 | cc << 8);
            emit_pcrel(&tv, (u64)g_pc + 32);
            if (st->szmode != 2) { st->szmode = 2; g_changed = 1, g_szchg++, g_sechg[cur_sect]++; }
            goto done;
        }
        if (r > 0 && known) {
            if (rel % 16) { err("TARGET ADDRESS NOT WORD ALIGNED"); goto done; }
            i64 d = rel / 16;
            if (!longf && !(g_walk_id_get() == 1 && !g_walk_emit) && (d < -127 || d > 127)) { longf = 1; st->szmode = 2; g_changed = 1, g_szchg++, g_sechg[cur_sect]++; }
        }
        if (st->szmode == 0) st->szmode = 1;
        if (!longf) {
            if (r > 0 && known && rel == 0) put16(0x0300);   /* jump to next insn assembles as NOP */
            else put16(0xc000 | cc << 8 | ((unsigned)(r > 0 && known ? rel / 16 : 1) & 0xff));
        } else {
            put16(0xc000 | cc << 8);
            i64 d = (r > 0 && known) ? (rel - 16) / 16 : 0;
            if (r == 2 && known) warn("WARNING - BRANCH ADDRESS IS ABSOLUTE");
            if (local && r == 1 && g_walk_emit_get()) add_reloc((u32)sects[cur_sect].bits, cur_sect, NULL, 031);
            put16((unsigned)d & 0xffff);
        }
        goto done;
    }
    const Ins *in = &itab[id];
    switch (in->cls) {
    case C_NONE: put16(in->base); if (nargs) warn("WARNING - TRAILING OPERAND(S)"); break;
    case C_RR: {
        NEEDOP(2);
        if (o[0].k != O_REG || o[1].k != O_REG) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        if (o[0].file != o[1].file) { err("REGISTERS IN OPPOSITE FILES"); break; }
        put16(in->base | o[0].reg << 5 | FILEBIT(o[0]) | o[1].reg);
        if (nargs > 2) warn("WARNING - TRAILING OPERAND(S)");
        break; }
    case C_BLMOVE: {
        NEEDOP(2);
        i64 src, dst; if (o[0].k != O_IMM || o[1].k != O_IMM) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        if (!eval_abs_val(o[0].e, &src) || !eval_abs_val(o[1].e, &dst)) break;
        if (src < 0 || src > 1 || dst < 0 || dst > 1) { err("VALUE IS OUT OF RANGE"); break; }
        put16(in->base | (unsigned)src << 1 | (unsigned)dst);
        break; }
    case C_BTST: {
        NEEDOP(2);
        if (o[1].k != O_REG) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        if (o[0].k == O_REG) {
            if (o[0].file != o[1].file) { err("REGISTERS IN OPPOSITE FILES"); break; }
            put16(in->base | o[0].reg << 5 | FILEBIT(o[0]) | o[1].reg);
        } else if (o[0].k == O_IMM) {
            i64 k; if (!eval_abs_val(o[0].e, &k)) break;
            if (k < 0 || k > 31) { err("VALUE IS OUT OF RANGE"); break; }
            put16(in->aux | (unsigned)((~k) & 31) << 5 | FILEBIT(o[1]) | o[1].reg);
        } else err("INVALID OPERAND COMBINATION - CHECK VERSION");
        break; }
    case C_R1: {
        NEEDOP(1);
        if (o[0].k != O_REG) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        put16(in->base | FILEBIT(o[0]) | o[0].reg | (in->aux ? (unsigned)o[0].reg << 5 : 0));
        if (nargs > 1) warn("WARNING - TRAILING OPERAND(S)");
        break; }
    case C_EXTF: {
        NEEDOP(1);
        if (o[0].k != O_REG) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        i64 f = 0; if (nargs > 1 && !eval_abs_val(args[1], &f)) break;
        if (f < 0 || f > 1) { err("VALUE IS OUT OF RANGE"); break; }
        put16(in->base | (unsigned)f << 9 | FILEBIT(o[0]) | o[0].reg);
        break; }
    case C_SHIFT: {
        NEEDOP(2);
        if (o[1].k != O_REG) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        if (o[0].k == O_REG) {
            if (o[0].file != o[1].file) { err("REGISTERS IN OPPOSITE FILES"); break; }
            put16(in->base | o[0].reg << 5 | FILEBIT(o[0]) | o[1].reg);
        } else {
            i64 k; if (!eval_abs_val(o[0].e, &k)) break;
            if (k < 0 || k > 31) { err("ILLEGAL SHIFT COUNT"); break; }
            if (in->aux2) k = (-k) & 31;
            put16(in->aux | (unsigned)k << 5 | FILEBIT(o[1]) | o[1].reg);
        }
        break; }
    case C_KADD: {
        NEEDOP(2);
        if (o[1].k != O_REG || o[0].k != O_IMM) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        i64 k; if (!eval_abs_val(o[0].e, &k)) break;
        k &= 0xffff;                                   /* the original range-checks the low 16 bits only */
        if (k < 1 || k > 32) { err("VALUE IS OUT OF RANGE"); break; }
        put16(in->base | (unsigned)(k & 31) << 5 | FILEBIT(o[1]) | o[1].reg);
        break; }
    case C_IMMI: case C_MOVI: {
        NEEDOP(2);
        if (o[1].k != O_REG || o[0].k != O_IMM) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        int force = 0;
        if (nargs > 2) {                 /* only an upper-case L or W (optionally followed by more text) forces the size; anything else is ignored */
            const char *a2 = args[2]; while (isspace((unsigned char)*a2)) a2++;
            if (a2[0] == 'L') force = 2; else if (a2[0] == 'W') force = 1;
        }
        Val x; const char *end;
        expr_undef_seen = 0;
        if (!expr_eval(o[0].e, &end, &x, 0)) break;
        if (*end) { err("EXPRESSION NOT TERMINATED PROPERLY"); break; }
        int known = !expr_undef_seen && x.k == V_ABS;
        if (x.k == V_ABS) x.v = (i64)(int32_t)(u32)x.v;
        int comp = in->cls == C_IMMI ? (int)in->aux2 : 0;
        int canw = in->base != 0;
        int mode = st->szmode;
        if (force) mode = force == 1 ? 1 : 2;
        if (mode == 0) mode = (canw && known && x.v >= -32768 && x.v <= 32767) ? 1 : 2;
        else if (mode == 1 && !(known && x.v >= -32768 && x.v <= 32767) && !force) { mode = 2; g_changed = 1, g_szimm++; }
        if (!canw) mode = 2;
        st->szmode = mode;
        if (mode == 1) {
            if (x.k != V_ABS && comp) { err("VALUE IS OUT OF RANGE"); break; }
            i64 v = comp ? ~x.v : x.v;
            put16(in->base | FILEBIT(o[1]) | o[1].reg);
            if (x.k != V_ABS) emit_value(&x, 16); else put16((unsigned)v & 0xffff);
        } else {
            put16(in->aux | FILEBIT(o[1]) | o[1].reg);
            if (comp) { if (x.k != V_ABS) emit_value_neg(&x); else emit_bits((u32)~x.v, 32); }
            else emit_value(&x, 32);
        }
        break; }
    case C_MOVE: case C_MOVB: {
        NEEDOP(2);
        i64 fs = 0;
        if (nargs > 2 && in->cls == C_MOVE) { if (!eval_abs_val(args[2], &fs)) break; if (fs < 0 || fs > 1) { err("VALUE IS OUT OF RANGE"); break; } }
        do_move(&o[0], &o[1], (int)fs, in->cls == C_MOVB, nargs);
        break; }
    case C_PIXT: {
        NEEDOP(2);
        unsigned base = 0, S = 0, D = 0, R = 0;
        Opd *a = &o[0], *b = &o[1];
        int ok = 1;
        if (a->k == O_REG && (b->k == O_IND)) base = 0xf800;
        else if (a->k == O_IND && b->k == O_REG) base = 0xfa00;
        else if (a->k == O_IND && b->k == O_IND) base = 0xfc00;
        else if (a->k == O_REG && b->k == O_XY) base = 0xf000;
        else if (a->k == O_XY && b->k == O_REG) base = 0xf200;
        else if (a->k == O_XY && b->k == O_XY) base = 0xf400;
        else ok = 0;
        if (!ok) { err("INCOMPATIBLE ADDRESSING MODES"); break; }
        if (a->file != b->file) { err("REGISTERS IN OPPOSITE FILES"); break; }
        S = a->reg; D = b->reg; R = a->file;
        put16(base | S << 5 | R << 4 | D);
        break; }
    case C_MMTM: {
        NEEDOP(2);
        if (o[0].k != O_REG) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        unsigned mask = 0; int rev = in->base == 0x09a0;
        for (int i = 1; i < nargs; i++) {
            Opd r; if (!parse_opd(args[i], &r) || r.k != O_REG) { err("REGISTER REQUIRED"); goto done; }
            if (r.file >= 0 && r.file != o[0].file) { err("REGISTERS IN OPPOSITE FILES"); goto done; }
            mask |= rev ? 1u << r.reg : 0x8000u >> r.reg;
        }
        put16(in->base | FILEBIT(o[0]) | o[0].reg); put16(mask);
        break; }
    case C_PIXBLT: {
        NEEDOP(2);
        char *s0 = args[0], *s1 = args[1]; unsigned w = 0;
        int a = !strcasecmp(s0, "l") ? 0 : !strcasecmp(s0, "xy") ? 1 : !strcasecmp(s0, "b") ? 2 : -1;
        int b = !strcasecmp(s1, "l") ? 0 : !strcasecmp(s1, "xy") ? 1 : -1;
        if (a < 0 || b < 0 || (a == 2 && 0)) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        w = a == 2 ? 0x0f80 | b << 5 : 0x0f00 | a << 6 | b << 5;
        put16(w); break; }
    case C_FILL: {
        NEEDOP(1);
        int a = !strcasecmp(args[0], "l") ? 0 : !strcasecmp(args[0], "xy") ? 1 : -1;
        if (a < 0) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        put16(0x0fc0 | a << 5); break; }
    case C_SETF: {
        NEEDOP(2); i64 fs, fe, f = 0;
        if (!eval_abs_val(args[0], &fs) || !eval_abs_val(args[1], &fe) || (nargs > 2 && !eval_abs_val(args[2], &f))) break;
        if (fs < 1 || fs > 32 || fe < 0 || fe > 1 || f < 0 || f > 1) { err("VALUE IS OUT OF RANGE"); break; }
        put16(0x0540 | (unsigned)f << 9 | (unsigned)fe << 5 | (unsigned)(fs & 31)); break; }
    case C_TRAP: {
        NEEDOP(1); i64 n; if (!eval_abs_val(args[0], &n)) break;
        if (n < 0 || n > 31) { err("INVALID TRAP NUMBER"); break; }
        put16(0x0900 | (unsigned)n); break; }
    case C_RETS: {
        i64 n = 0; if (nargs && !eval_abs_val(args[0], &n)) break;
        if (n < 0 || n > 31) { err("VALUE IS OUT OF RANGE"); break; }
        put16(0x0960 | (unsigned)n); break; }
    case C_LINE: {
        NEEDOP(1); i64 n; if (!eval_abs_val(args[0], &n)) break;
        if (n < 0 || n > 1) { err("VALUE IS OUT OF RANGE"); break; }
        put16(0xdf1a | (unsigned)n << 7); break; }
    case C_CALLA: NEEDOP(1); put16(in->base); put_val32(args[0]); break;
    case C_CALLR: {
        NEEDOP(1);
        i64 rel = 0; int known = 0; Val tv;
        int r = branch_target(args[0], g_pc + 32, &rel, &known, &tv);
        if (r == -2) { err("NO JUMPS TO SYMBOLS NOT IN CURRENT SECTION"); break; }
        put16(in->base);
        if (r == -1) { emit_pcrel(&tv, (u64)g_pc + 32); break; }
        if (is_local_label(args[0]) && r == 1 && g_walk_emit_get()) add_reloc((u32)sects[cur_sect].bits, cur_sect, NULL, 031);
        put16((unsigned)(r > 0 && known ? rel / 16 : 0) & 0xffff);
        break; }
    case C_DSJ: {
        NEEDOP(2);
        if (o[0].k != O_REG) { err("INVALID OPERAND COMBINATION - CHECK VERSION"); break; }
        i64 rel = 0; int known = 0; Val tv;
        int auto_short = in->aux == 1, force_short = in->aux == 2;
        int r = branch_target(args[1], g_pc + 16, &rel, &known, &tv);
        if (r == -2) { err("NO JUMPS TO SYMBOLS NOT IN CURRENT SECTION"); break; }
        if (r == -1) { put16((in->aux == 2 ? 0x0d80 : in->base) | FILEBIT(o[0]) | o[0].reg); emit_pcrel(&tv, (u64)g_pc + 32); if (st->szmode != 2) { st->szmode = 2; g_changed = 1, g_szchg++, g_sechg[cur_sect]++; } break; }
        int longf = !(auto_short || force_short) || st->szmode == 2 || (auto_short && g_br_force != 1 && !plain_sym(args[1]));
        if ((auto_short || force_short) && r > 0 && known && !longf) {
            i64 d = rel / 16;
            if (!(g_walk_id_get() == 1 && !g_walk_emit) && (d == 0 || d < -31 || d > 31)) {
                if (force_short) { err("INVALID BRANCH DISPLACEMENT"); break; }
                longf = 1; st->szmode = 2; g_changed = 1, g_szchg++, g_sechg[cur_sect]++;
            }
        }
        if (st->szmode == 0) st->szmode = longf ? 2 : 1;
        if (!longf) {
            i64 d = (r > 0 && known) ? rel / 16 : 1;
            unsigned back = d < 0; if (d < 0) d = -d;
            put16(0x3800 | back << 10 | (unsigned)d << 5 | FILEBIT(o[0]) | o[0].reg);
        } else {
            i64 d = (r > 0 && known) ? (rel - 16) / 16 : 0;
            put16((in->aux == 2 ? 0x0d80 : in->base) | FILEBIT(o[0]) | o[0].reg);
            put16((unsigned)d & 0xffff);
        }
        break; }
    default: err("INVALID OPCODE");
    }
done:
    for (int i = 0; i < nargs && i < 40; i++) free(args[i]);
    for (int i = 0; i < 3; i++) free(o[i].e);
    (void)nopd; (void)st;
}
