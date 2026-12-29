NetHack 5.0.1 for the Atari ATW800/2
====================================

This port runs the game on the transputer. The Atari handles the GEM
interface and files. Allow at least 4 MiB of program RAM on the card.

  FPGA T425    Use the 2 MiB video jumper setting (5 MiB program RAM).
               The 4 MiB video setting leaves too little program RAM.
  T800 TRAM    Use a 4 MiB or larger module and link boot.

Unzip to a fresh, writable directory with binary files unchanged. Keep
the NETHACK folder together, including the empty SAVE directory. Keep
older versions and their saves separate.

Cold-boot the Atari and double-click NETHACK.PRG. The launcher sends
NETHACK.BTL over the link. To select the plug-in T800 TRAM explicitly,
start NETHACK.PRG with the arguments -a 0xFFFAC0.

On the FPGA only, you can use shared-memory boot. Create an empty file
named MEMBOOT with no extension next to NETHACK.PRG and cold-boot.
The launcher will load NETHACK.BTZ. Remove MEMBOOT to return to link boot.

Press F2 to switch between tiles and ASCII. Use hjkl or yubn to move.
Press uppercase S to save, then enter the same name next time to resume.
Press ? for help or read GUIDEBK.TXT. Ctrl-P recalls earlier messages.
Game > Quit asks before ending a game without saving.

If play was interrupted, copy the entire game directory for safekeeping.
Start with the same name. Answer Y to recover the last checkpoint or N
to exit with the checkpoint unchanged. Long player names use a short
filename on disk. Keep entering the original name.

Use -l for link boot or -m for memory boot. An explicit image or mode
takes priority over flag files. Keep only one of LINKBOOT and MEMBOOT.
Delete the generated .CCH files at any time while the game is closed
to rebuild the tile cache on the next launch.

This is a port of the 23 December 2026 NetHack 5.0.1 release, built
with the ATW800 changes from 817f9a391 and Atari text-mode defaults.
See LICENSE.TXT for the NetHack license, LUA.TXT for the Lua license
and REGEX.TXT for Henry Spencer's regular expression library.
