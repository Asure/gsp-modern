/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gsplnk.h"
#include <stdlib.h>
#include <time.h>

void do_allocation(void);
void set_timestamp(u32 t);
void write_map(void);

static const char help[] =
    "gsplnk - TMS340 COFF linker (replaces GSPLNK.EXE 6.10)\n"
    "\n"
    "usage: gsplnk [options] file...\n"
    "\n"
    "  file       object file, library, or linker command file (the usual .cmd:\n"
    "             file names, options, MEMORY and SECTIONS); they can be mixed\n"
    "\n"
    "output:\n"
    "  -o FILE    output file (default a.out)\n"
    "  -m FILE    write a map file\n"
    "  -s         strip the symbol table (ignored with -r)\n"
    "  -stack N   size in bytes of the .stack section (default 0x400)\n"
    "  -heap N    size in bytes of the .sysmem section (default 0x400)\n"
    "  -a         absolute output (the default); with -r, also define the linker\n"
    "             symbols and mark the file executable (same as -ar)\n"
    "  -h         make the global symbols static\n"
    "  -k         ignore the alignment of the input sections\n"
    "  -r         relocatable output, which can be linked again (also -ar)\n"
    "\n"
    "symbols and memory:\n"
    "  -e SYMBOL  entry point\n"
    "  -u SYMBOL  treat SYMBOL as undefined, to pull it out of a library\n"
    "  -f VALUE   fill value for gaps (0x or h = hex, leading 0 or q = octal)\n"
    "\n"
    "libraries:\n"
    "  -l NAME    link library NAME\n"
    "  -i DIR     search DIR for libraries and files; GSP_C_DIR, A_DIR and\n"
    "             GSP_A_DIR are searched too\n"
    "  -x         accepted (libraries are always rescanned)\n"
    "\n"
    "C programs:\n"
    "  -c         auto-initialise at load time from .cinit (ROM model)\n"
    "  -cr        auto-initialise by the loader (.cinit is not loaded)\n"
    "\n"
    "Accepted without effect: -q (there is no banner to silence), -d -n -v -x\n"
    "\n"
    "  /?, -?     show this help (also --help, or no arguments)\n"
    "\n"
    "SOURCE_DATE_EPOCH, if set, fixes the time stamp in the output.\n";

int main(int argc, char **argv)
{
    int ask = argc < 2;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "/?") || !strcmp(argv[i], "-?") || !strcmp(argv[i], "--help")) ask = 1;
    if (ask) { fputs(help, stdout); return argc < 2; }
    cmd_parse_args(argc, argv);
    if (g_opt.reloc_out && g_opt.strip) { lnk_warn("-r incompatible with -s (-s ignored)"); g_opt.strip = 0; }
    if (g_input_names.n == 0 && !g_errors) lnk_fatal("no input files");
    if (!g_opt.outfile) g_opt.outfile = xstrdup("a.out");

    const char *sde = getenv("SOURCE_DATE_EPOCH");
    set_timestamp(sde ? (u32)strtoul(sde, NULL, 10) : (u32)time(NULL));

    load_inputs();
    if (g_errors) { lnk_error("errors in input - %s not built", g_opt.outfile); return 1; }
    do_allocation();
    do_relocs_and_write();
    write_map();
    return g_errors ? 1 : 0;
}
