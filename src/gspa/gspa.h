/*
 * gspa - modern TMS340 (TMS34010) COFF macro assembler, compatible with TI GSPA.EXE v6.10
 * Copyright (C) 2026  gsplnk authors.  Licensed under the GNU GPL v2 or later.
 */
#ifndef GSPA_H
#define GSPA_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int64_t i64;

#define MAXSECT_ 64
/* ---------- util ---------- */
void *xmalloc(size_t n); void *xcalloc(size_t n, size_t m); void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s); char *xstrndup(const char *s, size_t n);
typedef struct { char *s; int n, cap; } Str;
void st_init(Str *s); void st_putc(Str *s, int c); void st_puts(Str *s, const char *t); void st_putn(Str *s, const char *t, int n);
char *st_take(Str *s);

/* ---------- statements (output of the pre-processor) ---------- */
typedef struct Stmt {
    char *label;          /* may be NULL */
    char *op;             /* opcode / directive, original case; NULL if label-only or blank */
    char *args;           /* operand field text (after substitution) */
    const char *file; int line;
    char *text;           /* source text for listing */
    int  szmode;          /* sticky size decision for relaxable instructions */
    int  hide;            /* listing: from macro expansion etc */
    int  in_struct;       /* a .struct line; soff is the offset the listing shows */
    i64  soff;
    const char *diag;     /* listing: the error or warning this statement raised */
    int  warned;
    /* results of last walk */
    int  sect; u64 addr, paddr;  /* section + bit address at start */
    u64  size;            /* bits emitted */
} Stmt;

/* one line of the listing: what the pre-processor read, in the order it read it */
typedef struct LRec {
    int line, depth;      /* source line; macro / loop nesting level */
    int stmt;             /* statement this line produced, or -1 */
    int call;             /* a macro call: only its address is shown */
    int limit;            /* .option: directives that show only their first value */
    const char *diag;     /* diagnostic raised while pre-processing the line */
    char *text;
} LRec;
#define LIM_BYTE 1
#define LIM_STRING 2
#define LIM_LONG 4
#define LIM_WORD 8
extern LRec *lrecs; extern int nlrecs;

/* ---------- sections / symbols ---------- */
typedef struct Reloc { u32 vaddr; u32 symndx; u16 type; int tsect; struct Sym *tsym, *lab; } Reloc;
typedef struct {
    char name[16]; int used, is_bss;
    u64 bits;                     /* location counter (bits) */
    u8 *data; size_t cap;         /* bit-packed image */
    Reloc *rel; int nrel, caprel;
    u32 flags;
    int symidx;                   /* output section symbol index */
} Section;

struct Sym;
typedef enum { SY_NONE = 0, SY_LABEL, SY_EQU } SymKind;
typedef struct Sym {
    char *name; SymKind kind;
    int sect; i64 val;            /* label: section index + bit offset; equ: value */
    int rel;                      /* equ: 1 if relocatable (sect valid) */
    i64 pval; int undef_err, is_def, is_ref, is_glob, order, outidx, stamp, undef_used, defidx, oset;
    int dpos, dseq;               /* where first defined: statement position, then order */
    int nosym;                    /* tag.member: not written to the symbol table */
    int is_tag; i64 tagsize;      /* a structure tag: its symbol table value is the size */
    int dotlabel;                 /* defined with .label: storage class 21, relocations name the symbol */
    struct Sym *next, *hnext, *alias;
} Sym;

typedef enum { V_ABS = 0, V_REL, V_EXT } VKind;
typedef struct { VKind k; i64 v; int sect; Sym *sym; } Val;

/* ---------- globals ---------- */
extern Stmt *stmts; extern int nstmts;
extern Section sects[]; extern int nsects;
extern int cur_sect;
extern int g_errors, g_warnings; extern int g_quiet_err;
extern int g_v20;
extern int g_icase;            /* -c: case of symbols does not matter */
void sym_predefine(const char *name, i64 val);
extern int g_oldhex;           /* -h: old-style hex literals, >803F */
extern int g_pass_emit;           /* 1 during final emit walk */
extern Stmt *cur_stmt;
extern char *g_filename;          /* .file name */
extern int g_quiet, g_listing, g_symtab;

extern int g_ndefs;
extern int g_block;               /* current local-label block, for $1..$9 */
int struct_stmt(Stmt *st, int pre);
void add_reloc(u32 vaddr, int tsect, Sym *tsym, u16 type); int g_walk_emit_get(void);
#define DEFINED_AT(s, pos) do { if (!(s)->dseq) { (s)->dseq = ++g_ndefs; (s)->dpos = (pos); } } while (0)
#define DEFINED(s) DEFINED_AT(s, 2 * g_cur_idx + 1)

void err(const char *msg); void warn(const char *msg);

/* symbols */
Sym *sym_find(const char *name); Sym *sym_get(const char *name); Sym *sym_decl(const char *name);
extern Sym **sym_order; extern int nsyms_total;
int is_ident_start(int c); int is_ident_char(int c); int is_ident_cont(int c);
void equ_now(const char *label, const char *args);
void emit_value_neg(Val *v); void emit_pcrel(Val *v, u64 next_pc);

/* expressions */
#define EV_NOUNDEF 1
int expr_eval(const char *s, const char **end, Val *out, int flags);
int expr_abs(const char *s, i64 *out); int g_quiet_err_get(void); void g_quiet_err_set(int v);       /* full string must be absolute constant; 0 on failure */
extern int expr_undef_seen;                  /* set when an undefined symbol was referenced */
extern int expr_stale_seen;
extern int expr_fwd_seen;                    /* set when a not-yet-defined (this walk) symbol was used */
int split_args(const char *s, char **out, int max);     /* top-level comma split (allocates) */

/* instruction encoder */
typedef struct { u32 w[4]; int nw; int nbits[4]; } Enc;
int insn_lookup(const char *op);
void insn_emit(int id, const char *args, Stmt *st);       /* layout+emit in current walk */

/* emission helpers */
void sec_put(int sect, u64 bitpos, u64 value, int nbits);
void emit_bits(u64 value, int nbits);
void emit_reloc(Val *v, int nbits, int pcrel, u16 type);
void emit_value(Val *v, int nbits);

/* pre-processor / driver */
void pre_run(const char *srcfile);
void walk(int emit);
void coff_write(const char *path);
void list_write(const char *path);
#endif
