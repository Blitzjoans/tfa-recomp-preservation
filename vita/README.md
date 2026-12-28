# PS Vita (test port)

The PC port's own runtime and game code, built for the console with [VitaSDK](https://github.com/vitasdk). It needs a
console with homebrew enabled (HENkaku / Ensō) and the player's own disc. The VPK holds code made from that disc: it is
for the player's own console, never to be passed on.

## What is different from the other builds

- **The recompiled code is made lean first** (`lean_codegen.py`): registers are written back only where somebody may read
  them, a stack access is a plain access, and a call, a loop's checkpoint and the rare kinds of memory go through one short
  call each (`include/ps2_lean_vita.h`, `lean_vita.cpp`, `lean_vita_calls.S`). For the Vita's processor the game's code is
  28 MB that way instead of 59 MB. The same lean code built for the PC (`include/ps2_lean.h` alone) is how it is compared
  with the normal one: same saved state, same buttons, same memory.
- **Main RAM is the PS2's 32 MB** (`PS2X_RAM_32MB`), the scratchpad right behind it.
- **The picture** is the emulated GS's, on the processor, shown by SDL3. The port's own renderer has no Vita device yet. It
  is far slower than the game, so frames are left out (`PS2X_GS_SKIP_FRAMES`): the game keeps its pace, the picture does not.
- **Sound** goes to the console's own output (`ps2_audio_stream.cpp`).

## Building it

1. VitaSDK in `<tools>/sdk/vitasdk` with the packages SDL3, zlib, libpng, vitaGL, kubridge, taihen; `sse2neon` in
   `<tools>` or beside Android's.
2. The recompiler's output made lean, then the batches, outside the repository:

       python vita/lean_codegen.py <recompiled> <lean>
       python transformers/tools/sync_generated.py <lean> <work>/generated <work>/batches

   with `vu1_grass47dd.inc` and `vita/include/ps2_lean.h` copied into `<work>/generated`.
3. `python vita/build_vpk.py --configure`, then `python vita/build_vpk.py`: `out/build-vita/vpk/TransformersArmada.vpk`.

## On the console

- Install the VPK with VitaShell (it asks first: the program reads `ur0:` to look for `libshacccg.suprx`), and copy the PC's `game` folder to `ux0:data/TransformersArmada/game`. `FMV` may stay
  behind: the game stops with its error screen when a film's file is missing, so the program writes a short black one (49 KB)
  for each that is not there (`app0:films`, `fillFilms`), and never touches a real one.
- The first page says what the console has (memory, `libshacccg.suprx`, `kubridge`) and which files are missing.
- `ux0:data/TransformersArmada/runs/vita.txt` is the log. After a crash the console also writes
  `ux0:data/psp2core-*.psp2dmp`.
- `ux0:data/TransformersArmada/env.txt`, one `KEY=value` a line, sets a run's variables (`PS2X_GS_SKIP_FRAMES=0`: every
  frame drawn). The defaults are in `vita_main.cpp`, `prepare()`. `TF_VITA_START=1` starts the game with no button pressed on
  the first page.
- What has run so far, in the emulator Vita3K on a PC and not on a console: the start screens, the main menu, a new game and
  the HQ, drawn right and very slowly.
- When the game shows its own "fatal error" screen, the log has the game's calls that led to it.
- Memory: 42 MB of program, a heap of 208 MB (`_newlib_heap_size_user`) and the threads' stacks, of the 365 MB a program
  can have. The log says every ten seconds how much is in use.
