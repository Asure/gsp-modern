# Original DOS tools (not included)

The test suite uses the original TI/Midway DOS tools as an oracle, run headless
under DOSBox-X (`tests/oracle.py`). They are third-party binaries and are **not**
part of this repository. To run the oracle tests, copy your own copies here:

| File | Description |
|------|-------------|
| `GSPA.EXE` | TMS340 COFF assembler 6.10 |
| `GSPLNK.EXE` | TMS340 COFF linker 6.10 |
| `BIGSREC.EXE` | BigSREC ROM splitter 5.20 |
| `GMAKE.EXE` | GNU make (DOS port), only needed for whole-project builds |

The new tools (`gspa`, `gsplnk`, `bigsrec`) do not need any of these.
