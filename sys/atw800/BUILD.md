# Building NetHack 5.0.1 for ATW800/2

The base is `NetHack-5.0.1_Release` (`08eef34d844507c0da7366bb3d06edfd60bedc28`).
The ATW800 changes come from the port's delta between `ef168375c` and
`817f9a391`. The 29 December 2026 build keeps the release's configuration
file handling and uses ASCII defaults on GEM, since the Atari font lacks
the DOS line-drawing glyphs. The help viewer reads both the packed pages
in `nhdat` and the separate license and port instructions.

## Linux build

This build used GNU Make 4.4.1, the lpclabs Transputer SDK 1.0-rc1
(Clang 24.0.0git, `4fe6da464`) and MiNT GCC 15.2.0 with GEMlib and
E_GEM 2.2. The SDK supplies the Atari host library, linker script and
boot loaders. The source archive includes Lua and Henry Spencer's regex
library in `sys/amiga/regex`. From a Git checkout without that directory,
the fetch step downloads the library.

Run these commands at the root of a fresh source tree.

```sh
export PATH=/opt/llvm-t800/bin:/opt/cross-mint/bin:$PATH
sys/unix/setup.sh sys/unix/hints/linux.501
make CROSS_TO_ATW800=1 fetch-regex
make -j12 CROSS_TO_ATW800=1 GUIDECMD='cat Guidebook.txt' all
make -j12 CROSS_TO_ATW800=1 package
cp build-atw/nethack-atw.zip NH501ATW.ZIP
```

For a clean rebuild, run `make CROSS_TO_ATW800=1 spotless` after setup.
The package uses the preformatted release Guidebook. The GEM host is
compiled with `-m68000` and `-DT8_RELEASE`. The transputer uses the
generic instruction set and a 4 MiB memory layout with a 128 KiB stack
reserve. Both boot formats use the same `targets/atw800/nethack.bin`.

Repackaging creates a clean ZIP in a temporary directory. The working
copy in `build-atw/NETHACK` retains saves, checkpoints, settings and
scores. Explicitly extract the ZIP elsewhere to test factory defaults.

Version 6 of the GEM interface adds display settings, paged menu results,
numeric answers, keyboard polling and saved messages. Install the PRG and
both boot files together. The SDK terminal retains its version 5 interface
and 256-row menu limit. The GEM history holds 20 to 60 messages.

## Smoke test

Run `sh sys/atw800/test-help.sh` after packaging to check the eight
file-backed help pages, saving and restoring on both emulated CPUs.
Run `sh sys/atw800/test-recovery.sh` for a ten-level interruption,
recovery, damaged files and a cross-CPU save and restore. Both scripts
use disposable directories.

Extract the ZIP into a temporary directory. In its writable `NETHACK`
folder, run the following to play through the emulator's terminal.

```sh
t4 -s4 -sm 22 -sr -se -ss -sb nethack.btl
```

Use `-s8` for the T800. Check the version with uppercase V, save with
uppercase S, relaunch and enter the same name to verify restoration.
See `sys/atw800/README.txt` for Atari launch instructions.
