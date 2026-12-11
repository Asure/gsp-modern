# gsp-modern — native replacements for the DOS TMS340 (GSP) toolchain

Modern, dependency-free C replacements for the four DOS tools used to build
Midway-style TMS34010 arcade games, plus a test suite that proves them against the
real originals (run headless under DOSBox-X, outputs diffed byte for byte):

| Tool | Replaces | Status |
|------|----------|--------|
| `preasm` | Williams' `PREASM.EXE` (local `#labels`) | no original to compare with; checked through the ROMs it builds |
| `gspa` | `GSPA.EXE` 6.10 assembler | objects byte-identical, listings and console logs identical on 188 sources; whole projects checked (see below) |
| `gsplnk` | `GSPLNK.EXE` 6.10 linker | 20/20 real link jobs byte-identical; no "out of memory" limit |
| `bigsrec` | `BIGSREC.EXE` 5.20 ROM splitter | 10/10 real learn files byte-identical; no 256 KB chip limit |

Builds on Linux, macOS (Apple Silicon and Intel) and, by cross-compiling, for Windows x64.
See [Building](#building).

## Download

Ready-built binaries for Windows x64, macOS (Apple Silicon, Intel) and Linux (x86-64, ARM64)
are on the [releases page](https://github.com/Asure/gsp-modern/releases). The macOS binaries are
not notarised; if macOS refuses to run them, clear the download flag:

    xattr -d com.apple.quarantine gspa gsplnk bigsrec preasm

## Building

You need a C compiler and `make`; there are no other dependencies.

**Linux**

    sudo apt install build-essential git      # Debian, Ubuntu
    sudo dnf install gcc make git             # Fedora

**macOS**

    xcode-select --install                    # Apple's command line tools: clang, make, git

**Then, on either**

    git clone https://github.com/Asure/gsp-modern.git
    cd gsp-modern
    make                                      # builds ./gspa ./gsplnk ./bigsrec ./preasm
    make test                                 # assembles, links and splits a sample, checks the bytes

To use the tools from anywhere, add the folder to your `PATH` or copy them into it:

    sudo cp gspa gsplnk bigsrec preasm /usr/local/bin/

Use `make CC=clang` (or any other compiler) to choose one.

**Windows x64** (cross-compiled from Linux, with `sudo apt install mingw-w64`)

    make win64                                # gspa.exe gsplnk.exe bigsrec.exe preasm.exe

Real projects (NARC, Mortal Kombat 3, WWF, Open Ice, NBA Jam SE, NBA Hangtime, smashwolf,
carn-wolf, Revolution X and others) assemble to byte-identical objects, link to byte-identical `.out`
files and split to identical ROM images — about 50-80x faster than the DOS tools:

![Assembly time, DOSBox-X vs native gspa](benchmark.svg)

Linking drops from 2.6-5.7 s to ~0.01-0.02 s (Revolution X: 9.1 s to 0.03 s). DOSBox-X was run headless with `cycles=max`;
`gspa` natively on 12 cores.

## TMS34020 projects: Revolution X

`gspa -v20` assembles for the TMS34020 (Midway X-unit). It adds `CMPK`, `CLRS`, `RPIX`,
`ADDXYI`, `BLMOVE`, `SETCDP`, `SETCSP` and `SETCMP`, pads `.align` to 1024 bits and sets the
34020 flag in the object header.

Revolution X: 92 of 93 objects are byte-identical to `GSPA.EXE -v20` (the original runs out of
memory on the 93rd, `GXUNIJAP`), and `GX.OUT`, `GXSYSTEM.RLO` and `GXDIAG.RLO` are
byte-identical to `GSPLNK.EXE`'s, timestamps aside.

[NBA Jam Tournament Edition SE](https://github.com/Asure/nba-jam-tournament-edition-SE): all 43 objects
of the game code, `BB.OUT` and the four ROM chips from `bigsrec` are byte-identical to the DOS
toolchain's. Assembling takes 75 s under DOSBox-X and 1.2 s natively (0.21 s on 12 cores), linking
4.0 s and 0.02 s, splitting 3.5 s and 0.004 s. Two of its files are assembled with no `-v` option,
which is why the default matters.

Every tool prints its options with `-?` or `/?`, or when run with no arguments (in zsh, quote
them).

## preasm: local labels

Several Midway/Williams games use `#name` for labels that are private to a block of code, and
`>803F` for hex. `GSPA` 6.10 accepts neither (5.01 takes the old hex with `-h`), so their
makefiles run each source through `PREASM` first:

    preasm BB.ASM BB.axx        # output name optional: BB.axx
    gspa BB.axx BB.OBJ -v10

`preasm` is a C port of [midway-preasm-powershell](https://github.com/Asure/midway-preasm-powershell).
Blocks start at lines beginning `#*`. A label reused in a block takes the nearest definition, a
name defined in another block follows it there, `.if 0` code is ignored, strings and comments are
left alone, and no lines are removed, so listing line numbers match the source.

## NBA Hangtime

From [historicalsource/nba-hangtime](https://github.com/historicalsource/nba-hangtime),
`BACKUP/CODExxx` with `BACKUP/ARTxxx`, built with `preasm`, `gspa`, `gsplnk`, `bigsrec` and
[midway-loadimg](https://github.com/Asure/midway-loadimg) (`/LOAD2` mode): the two program ROMs
are byte-identical to the shipped ones for releases 11L, 11M, 12L, 12M, 13L, 13M, X10L and X10M.
No folder in the repository reproduces X09L.

## License

GPL-2.0-or-later, see [LICENSE](LICENSE). All code here is original; the DOS tools
were studied only as black boxes (inputs and outputs) and are not included. This
project is not affiliated with Texas Instruments or Midway. Console banners
intentionally imitate the originals so existing build logs stay comparable.

Alfred Arnold's AS macro assembler was consulted for ideas only; no code was copied.

The original DOS binaries are only needed to run the oracle tests; put your own
copies in `tools/` (see `tools/README.md`).

---

## gsplnk — modern TMS340 COFF linker

A drop-in replacement for TI's DOS `GSPLNK.EXE` (v6.10) for Midway-style
TMS34010 builds. Native code, 64-bit internals, every table
heap-allocated: no more *"out of memory, aborting"* on big games.

    gsplnk BB.CMD                      # same usage as GSPLNK: command files, objects, -options
    gsplnk -o game.out -m game.map -e init_prog -f 0xFFFF a.obj b.obj cmdfile.cmd

Supported: `-e -f -o -m -s -r -a -c -i -l -u -heap -stack -q -w`, MEMORY (PAGEs, attrs,
fill), SECTIONS (GROUP / UNION / `load=`/`run=` / ALIGN / BLOCK / PAGE / DSECT-COPY-NOLOAD /
`. =` and symbol assignments / expressions / `PHY()`), archives (`.lib`), `-r`
relocatable output, symbol tables, map files. Output (OUT/REL, MAP, console log) is
**byte-identical** to the original except the header timestamp (set `SOURCE_DATE_EPOCH`
to make builds reproducible).

## Verified against the original

`tests/oracle.py` runs the real `tools/GSPLNK.EXE` headless under DOSBox-X;
`tests/make_corpus.py` records its output for real link jobs; `tests/run_corpus.sh`
diffs `gsplnk` against it. 20 jobs from real game repositories (CARN, MK1/MK2/UMK3,
NARC, NBA Jam SE, `-r` relocatable links, undefined-symbol/overflow diagnostics) are
byte-exact. The NBA Hangtime XCODE101L link, which kills the DOS tool, completes in ~40 ms.

## Known differences
* Map "GLOBAL SYMBOLS" tie/prefix ordering differs cosmetically (the original uses an
  unstable MS-C `qsort` with a prefix-equal comparator); the set of symbols is identical.
* Section data/size fields are 32-bit (COFF0): a section needing >65535 relocations in `-r`
  mode is reported as an error (`nreloc` is 16-bit in the format).
* Rarely used paths (`UNION`, `load/run`, `-c` auto-init, archives) are implemented from the
  grammar/messages in the original but not yet covered by corpus jobs.

## bigsrec — modern BIGSREC replacement

`bigsrec` splits a linked `.OUT` (plus optional `.IRW`/`.LOD` raw images and S-records)
into interleaved EPROM files, like the DOS `BIGSREC.EXE` (v5.20), but without its limits:
the DOS tool rejects any chip size above 256 KB and only holds one 256 KB-per-chip window,
so 27C040 (512 KB) images and >1 MB ROM sets were impossible. `bigsrec` accepts any chip size.

    bigsrec < ff8.lrn                              # existing learn files work unchanged
    bigsrec game.out -b ff000000 -i 4 -k 512 -n GAME -a   # command-line mode
    bigsrec --interactive                          # answer the questions by hand

Verified byte-exact against the real BIGSREC.EXE (under DOSBox-X) on 10 real learn files
(2/4-way interleave, IRW images, auto mode, FF8/FFC/FFE bases); a 1.8 MB test image split
into four 512 KB chips matches an independent reconstruction.
S-record addresses (and `-b` / the EPROM address for S-record input) are byte addresses,
as in the original; for `.OUT` and raw images they are bit addresses.

Checksum patching (`-c PART`, or the learn file's "Checksum calculation" answer) matches the
original's ROMs byte for byte for `34010` and the pinball parts `4 19 20 21 22 26 27`.
`34010` needs both files of an interleave of 2. In the pinball `.PAT` listing the addresses
are written in full and advance bank by bank, where the original drops leading zeros of the
low word (`$20` for `$20000`) and repeats the second U21/U22 address.

Not implemented: LIF/MonoBoard inputs. File-name tags follow the original's rule up to its
256 KB chip limit; the tags for larger chips are our own.

## gspa — modern GSPA replacement (TMS340 COFF assembler)

`gspa src.axx out.obj out.lst [-c] [-dNAME[=N]] [-h] [-l] [-q] [-s] [-v10|-v20]` (default `-v20`, as in the original;
`-v10` selects the TMS34010; `-h` accepts old-style `>803F` hex, as `GSPA` 5.01 does, and
`-s` puts all defined symbols in
the object, `-c` ignores the case of symbols, `-dNAME[=N]` defines a symbol, `-q` prints only
errors and warnings, and `/?` lists the options; the original's `-a`, `-e` and `-x` are not
supported) assembles preprocessed `.axx`
sources (macros, `.asg`, `.if`/`.loop`, `.include`, TI symbol/relocation
conventions) into COFF0 objects and TI-style listings. Standalone C, no code taken from other assemblers.

Where it differs from the original on purpose: long source lines are not truncated,
`movi $1,a0` keeps its relocation (the original drops it, so the address is wrong after
linking), `dsj` to a `$n` label assembles (the original rejects it), and with `-h` shifts
and comparisons still work (5.01 `-h` breaks them).

Listings follow the original: macro and `.loop` expansions with their nesting level, one line per
value of a data directive unless `.option` limits it, and the error and warning lines. Two things
differ there: a statement with a bad operand shows no code (the assembly has failed anyway), and
the original's quirk of carrying a minus sign on to the later values of a `.float` list is not
copied.

Verified against the original GSPA.EXE under DOSBox-X on three real corpora
(190 sources): objects byte-exact on 189 (the exception is an oracle output that
is itself broken), `-l` listings identical on 188/188 (`tests/ga_lstall.sh`) and
console logs, including the `PASS 1.n ON SECTION` relaxation passes and the error
output of a broken source, identical on 188/188 (`tests/ga_logall.sh`).
Branch relaxation is Jacobi-style: each pass measures all distances in the
previous pass's layout. `GSPA_DUMP=1` prints per-statement addresses to stderr
(used by `tests/ga_addr.py` / `ga_lab.py`).

Whole-project check (`tests/proj_cmp.py <root> <subdir>` runs each project's
MAKEFILE objects through the original under DOSBox-X and through `gspa`, then
compares): every object both tools can build is byte-identical across the
projects tried (T-Unit, carn-wolf, ice, mk3 REV13/REV21/UMK3, narcwolf incl.
NARC, smashwolf, nbajamse and others). Files that fail in both tools (for
example missing generated includes) are reported as "(no orig)(no mine)".
Windows x64: assembling and linking Revolution X and splitting 8 real ROM sets gives the
same output as the Linux build (226 files compared, Windows 11).
Some `-l` listings of Revolution X (`-v20`) differ cosmetically from the original's, for
example the opcode column of X/Y conditional jumps; the objects are identical.
Not yet validated: booting ROMs built end to end by gspa -> gsplnk -> bigsrec.
