/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * gsplnk - modern replacement for the TI TMS340 COFF linker (GSPLNK.EXE v6.10)
 *
 * All sizes/addresses are 64-bit internally and every table is heap allocated
 * and grows on demand: there are no fixed limits on number of input files,
 * symbols, sections, relocations, or size of the output file.
 *
 * TMS340 addresses are BIT addresses.  All "size"/"origin"/"length" quantities
 * in this program are in bits unless noted otherwise.
 */
#ifndef GSPLNK_H
#define GSPLNK_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t  i64;

/* ------------------------------------------------------------------ util */
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);

/* Growable arrays: declare with VEC(type) name; */
#define VEC(T) struct { T *v; size_t n, cap; }
#define VPUSH(vec, item) do { \
    if ((vec).n == (vec).cap) { \
        (vec).cap = (vec).cap ? (vec).cap * 2 : 8; \
        (vec).v = xrealloc((vec).v, (vec).cap * sizeof(*(vec).v)); \
    } \
    (vec).v[(vec).n++] = (item); } while (0)

/* diagnostics (all go to stdout like the original, so redirection works) */
extern int g_errors;
extern int g_quiet;
void lnk_error(const char *fmt, ...);   /* ">> msg" and counts an error */
void lnk_warn(const char *fmt, ...);    /* ">> warning: msg"            */
void lnk_fatal(const char *fmt, ...);   /* ">> msg" then exit(1)        */

/* bit-addressed buffer access (little endian bit order, LSB first) */
u32  bits_get(const u8 *buf, u64 bitoff, int nbits);          /* nbits <= 32 */
void bits_put(u8 *buf, u64 bitoff, int nbits, u32 val);
void bits_copy(u8 *dst, u64 dstoff, const u8 *src, u64 srcoff, u64 nbits);
void bits_fill16(u8 *dst, u64 dstoff, u64 nbits, u32 pattern, int pbits);

/* case-insensitive compare (DOS file names) */
int  ci_cmp(const char *a, const char *b);
char *resolve_path_ci(const char *path);   /* case-insensitive, '\\' aware; malloc'd or NULL */

/* ------------------------------------------------------------------ COFF */
#define F_MAGIC_TMS340 0x0090
#define STYP_TEXT   0x0020
#define STYP_DATA   0x0040
#define STYP_BSS    0x0080
#define STYP_COPY   0x0010
#define STYP_DSECT  0x0001
#define STYP_NOLOAD 0x0002
#define STYP_ALIGN_SHIFT 8
#define STYP_ALIGN_MASK  0x0f00

#define C_EXT   2
#define C_STAT  3
#define C_DOTLABEL 21                 /* a .label symbol: global like C_EXT, keeps its class in outputs */
#define IS_EXT(c) ((c) == C_EXT || (c) == C_DOTLABEL)
#define C_FILE  103
#define N_UNDEF 0
#define N_ABS   (-1)
#define N_DEBUG (-2)

/* relocation types (TMS340) */
#define R_ABS      0
#define R_RELWORD  0x10   /* 020 */
#define R_RELLONG  0x11   /* 021 */
#define R_PCRWORD  0x13
#define R_GSPPCR16 0x18   /* 030 */
#define R_GSPOPR32 0x19   /* 031 */

typedef struct Reloc { u32 vaddr; u32 symndx; u16 type; } Reloc;

struct Obj;
struct OSec;

typedef struct ISec {
    struct Obj *obj;
    int      idx;            /* 1-based section number in its object        */
    char     name[9];
    u64      size;           /* bits                                        */
    u32      flags;
    u32      scnptr, relptr, lnnoptr;
    u32      nreloc, nlnno;
    u32      paddr;          /* section address recorded in the object (non-zero in -r outputs) */
    struct OSec *os;         /* output section it was placed in             */
    u64      off;            /* bit offset within the output section        */
    int      assigned;
} ISec;

typedef struct GSym GSym;

typedef struct Sym {
    char *name;
    u32   value;
    int   scn;
    u16   type;
    u8    scl, naux;
    int   is_aux;            /* raw slot is an aux entry (name unused)      */
    int   outidx;            /* index in output symbol table (-1 none)      */
    GSym *g;                 /* resolved global (externals)                 */
} Sym;

typedef struct Obj {
    char  *path;             /* as given on the command line / archive path  */
    char  *member;           /* archive member name or NULL                  */
    char  *disp;             /* name displayed in maps / messages            */
    u8    *data;             /* whole file image                             */
    size_t len;
    u32    timdat, symptr, nsyms;
    u16    nscns, opthdr, flags;
    ISec  *secs;             /* nscns entries (index 0 == section 1)         */
    Sym   *syms;             /* nsyms raw entries                            */
    const char *strtab;      /* string table (points into data) or NULL      */
    u32    strlen_;
    int    idx;              /* load order                                   */
    int    in_archive;
    int    relocated;        /* produced by an earlier link (-r): sections carry absolute addresses */
} Obj;

/* address of a section-relative thing in an object: -r outputs hold absolute values, so
 * take the section's recorded base away */
static inline u32 isec_adj(const ISec *s) { return s->obj->relocated ? s->paddr : 0; }

u64 stack_heap_bytes(const char *name);   /* alloc.c; 0 for other sections */

struct GSym {
    u8       scl;
    char *name;
    int   defined;
    int   absolute;          /* defined by number (abs or assignment)        */
    int   from_assign;
    Obj  *obj;               /* defining object                              */
    ISec *sec;               /* defining section (NULL if absolute)          */
    u32   value;             /* value in obj (offset in sec or absolute)     */
    u64   addr;              /* final address                                */
    int   addr_valid;
    Obj  *ref;               /* first referencing object                     */
    int   refed;
    int   user_u;            /* from -u                                      */
    int   outidx;            /* output symbol table index                    */
    int   linker_defined;
    int   reported;
    u32   seq;               /* order of first appearance */
    u16   type;
    struct OSec *los;        /* output section for linker-defined symbols */
    GSym *next;              /* hash chain                                   */
};

/* ------------------------------------------------------------------ cmd */
typedef enum { ALLOC_NONE, ALLOC_MEM, ALLOC_ADDR } AllocKind;

typedef struct Alloc {
    AllocKind kind;
    char     *mem;           /* memory area name                            */
    u64       addr;          /* binding address                             */
    u64       align, block;  /* 0 == unspecified                            */
    int       page;          /* -1 == unspecified                           */
    int       is_align_only; /* location was only align/block/page          */
} Alloc;

enum { E_NUM, E_NAME, E_DOT, E_NEG, E_LNOT, E_BNOT, E_ALIGN, E_PHY, E_BIN };
enum { OP_ADD='+', OP_SUB='-', OP_MUL='*', OP_DIV='/', OP_MOD='%', OP_AND='&', OP_OR='|',
       OP_LSH=256, OP_RSH, OP_LT, OP_GT, OP_LE, OP_GE, OP_NE, OP_EQ, OP_LAND, OP_LOR };
typedef struct Expr Expr;
struct Expr { int kind, op; i64 num; char *name; Expr *a, *b; };

typedef struct Assign {
    char *name;              /* NULL == DOT                                 */
    int   op;                /* '=', '+', '-', '*', '/' (op=)               */
    Expr *e;
} Assign;

typedef struct InItem {
    int      is_assign;
    Assign   as;
    char    *file;           /* NULL for '*' ; may be "-name" => exclude    */
    int      exclude;
    VEC(char *) names;       /* section names listed in (...)               */
    int      has_fill;
    u32      fill;
    int      explicit_sects; /* parenthesised list present                  */
} InItem;

#define ST_REG    0
#define ST_DSECT  1
#define ST_COPY   2
#define ST_NOLOAD 3

typedef struct OSec {
    char   name[9];
    int    is_group, is_union;
    int    has_braces;
    Alloc  load, run;
    int    have_load, have_run;
    u64    align, block;     /* explicit align/block on the section itself  */
    int    page;
    int    type;
    int    has_fill; u32 fill;  /* fill specified on the section          */
    int    bound_addr_valid; u64 bound_addr;     /* "opt_org"             */
    VEC(InItem) items;
    VEC(struct OSec *) kids; /* members of a GROUP/UNION                    */
    struct OSec *parent;
    /* --- computed --- */
    VEC(ISec *) inputs;
    u64    size;             /* bits (including holes/alignment)            */
    u64    ualign;           /* effective alignment (bits)                  */
    u32    flags;            /* output header flags                         */
    u64    paddr, vaddr;     /* load / run address                          */
    int    allocated;
    int    mempage;
    char  *memname_load, *memname_run;
    int    spec_order;
    int    is_default;       /* created for unspecified input sections      */
    int    scnum;            /* output section number (1-based) or 0        */
    u64    scnptr;           /* file offset                                 */
    int    initialized;      /* has raw data                                */
    int    odd_checked;
    void  *plan;             /* layout plan (alloc.c) */
    u8    *img;              /* section image while linking */
    u64    off_in_group;
    struct OSec *group;      /* enclosing GROUP/UNION for leaves */
} OSec;

typedef struct Memory {
    char  name[9];
    int   page;
    u64   org, len;
    u32   attr;              /* R=1 W=2 X=4 I=8                             */
    int   has_fill; u32 fill;
    /* free list */
    VEC(u64) free_lo;        /* parallel arrays: free ranges [lo,hi)        */
    VEC(u64) free_hi;
    int   defined;
} Memory;


typedef VEC(char *) StrVec;
typedef VEC(Obj *) ObjVec;
typedef VEC(OSec *) OSecVec;
typedef VEC(Memory *) MemVec;
typedef VEC(Assign) AssignVec;
/* ---------------------------------------------------------------- linker */
typedef struct Options {
    char *outfile;
    char *mapfile;
    char *entry;
    int   strip;             /* -s */
    int   absolute;          /* -a: with -r, keep the output linked */
    int   hide;              /* -h */
    int   noalign;           /* -k */
    int   reloc_out;         /* -r */
    int   have_fill; u32 fill;
    int   list_c_int00;      /* -c with no _c_int00: it is still listed, undefined */
    int   auto_init;         /* -c / -cr */
    int   quiet;
    u64   stack_size, heap_size;
    int   have_stack, have_heap;
    int   unresolved_ok;     /* -r implies */
    int   use_now;
    u32   timestamp;
    int   have_timestamp;
} Options;

extern Options g_opt;
extern ObjVec g_objs;
extern StrVec g_incdirs;
extern StrVec g_undef_syms;

/* cmd.c */
void cmd_parse_args(int argc, char **argv);
void cmd_parse_file(const char *path);
extern OSecVec g_sections;       /* SECTIONS directive top level        */
extern int   g_have_sections;
extern MemVec g_mems;
extern int   g_have_memory;
extern AssignVec g_top_assigns;    /* assignments outside SECTIONS        */
extern StrVec g_input_names;    /* input files in order (path or -lname) */

/* coff.c */
Obj  *obj_load_file(const char *path, int *kind);   /* returns NULL on failure */
void  load_inputs(void);
void  obj_free_data(Obj *o);

/* sym.c */
GSym *gsym_lookup(const char *name);
GSym *gsym_enter(const char *name);
void  gsym_foreach(void (*fn)(GSym *, void *), void *arg);
size_t gsym_count(void);
GSym **gsym_sorted(size_t *n);       /* sorted by name (for -u etc.)        */
void  resolve_symbols(void);

/* alloc.c */
void  do_allocation(void);
extern OSecVec g_outsecs;        /* flat list of real output sections   */
extern OSec *g_text, *g_data, *g_bss;
extern MemVec g_memlist;
OSec *find_osec_by_name(const char *name);
u64 isec_runaddr(const ISec *s);
u64 isec_loadaddr(const ISec *s);
i64 expr_eval_ctx(Expr *e, u64 *dot, int syms_ok, int *err);
int  osec_pieces(const OSec *os, void (*cb)(void *, ISec *, u64 off, u64 size), void *arg);

/* eval.c */
i64   expr_eval(Expr *e, int *err);
void  run_assignments_post_alloc(void);
void  eval_set_dot(u64 *dot);

/* link.c */
void  compute_symbols(void);

/* reloc.c / output.c */
void  do_relocs_and_write(void);
void  write_map(void);

#endif
