/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gsplnk.h"
#include <stdlib.h>
#include <time.h>

void do_allocation(void);
void set_timestamp(u32 t);
void write_map(void);

int main(int argc, char **argv)
{
    cmd_parse_args(argc, argv);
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
