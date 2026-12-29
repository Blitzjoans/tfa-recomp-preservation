# The game's part, made on the player's device

A recompilation's program holds the game's own code, translated and compiled, so it cannot be passed on. Here it is in two:

- **The program**: the renderer, the sound, the menus, the setup screen. Built from this repository alone (`-DTF_GAME_MODULE=ON`), with
  nothing of the disc in it. It is what a release holds.
- **The game module**: `game.dll`, or `libgame.so` on Android. The game's executable translated to C++ and compiled, on the player's
  device, from the player's disc. The setup screen makes it while it installs the game, and again when a new version needs it.

What a player sees is in the [README](../README.md#install). This page is how it works.

## Making it

`tf-make-game` (`maker/`) does what `build.ps1` does with Python and Visual Studio, without either. The program starts it and reads its
lines (`@ stage done total`, or `! why` when it could not go on):

1. It checks the game's executable against `config/<serial>/release.txt`. Only the disc a folder there is for can be used: today
   `SLES-52388`.
2. It translates it with PS2Recomp's recompiler, with the settings in `config/<serial>/` (where each function starts and ends, and where
   the jump tables are: addresses, nothing of the contents), and the grass's VU1 microcode with `maker/vu1_translate.cpp`.
3. It compiles the result, some 330 files, with the clang that comes with it, as many at once as the processor and the memory allow.
4. It links them into the module and writes `code.txt` beside it, which says what it was made from.

Cut short, it goes on from the last file compiled. The module goes in the game's folder, in `CODE`; on Android in the app's own storage,
the only place a library may be loaded from. With it, the program makes the menus' pictures and the sharp letters out of the disc's
(`transformers/src/disc_art.h`), in `ART`.

| On | The time it takes |
|---|---|
| A PC with 16 threads | 2 to 3 minutes |
| A phone | Not measured yet |

## What the two say to each other

`game_module_api.h`: two tables of plain functions, one each way. They are made by different compilers, so nothing of the C++ library
crosses. The translated code includes only what is in `include/` and PS2Recomp's small headers (patch 1019), and links with no library at
all: `module.cpp` has the few functions a compiler takes for granted.

`kTfGameModuleApi` (`game_module_number.h`) is raised whenever something both sides share changes: a table, `R5900Context`, or the
translation's options. A module of another number is not loaded, and the setup screen makes a new one.

## Building it all

| | |
|---|---|
| The program | `cmake -S . -B out/build-host -A x64 -DTF_GAME_MODULE=ON -DTF_GAME_VERSION=SLES-52388` and build `TransformersRecomp` |
| The maker | `cmake -S game_module/maker -B out/maker -A x64` and build `tf-make-game` |
| The folder a player gets | `tools/make_package.py` |
| The one file it is downloaded as | `installer/one_file/` |
| The Android app | `python android/build_apk.py --without-game --compiler FOLDER` |
| The compiler the app carries | `.github/workflows/android-compiler.yml` |
| All of it, for a release | `.github/workflows/release.yml` |

`tools/make_module_config.py` writes `config/<serial>/` from the `work/` folder a normal build leaves. For another disc: build the game
from it once, run that, and give the program its serial.

`tf-make-game --try-compiler` compiles one of the module's own files and needs no disc: a release's workflow runs it on Windows, and on an
ARM64 machine with the two programs taken out of the app.
