# Android (a first try)

The same game as an app for a 64-bit phone: the C++ of the port and the runtime built for ARM with the NDK, SDL3's
activity for the window, the sound and the pads, and the Vulkan renderer. Nothing of it is part of the PC's builds.

**For your own phone only.** The APK holds code made from your disc: do not pass it on.

## What the phone needs

- A 64-bit Snapdragon with an Adreno 700 or 800 GPU, Android 13 or later. The renderer asks Vulkan for 1.3 with dynamic
  rendering, `shaderDemoteToHelperInvocation`, `shaderClipDistance` and BC textures; most Mali GPUs have no
  `shaderClipDistance` and draw nothing.
- About 4.5 GB free.

## Making it

1. The PC's Vulkan build first (`build.ps1 -SkipRecompile -Vulkan -BuildDir build-vulkan`): SDL3, volk and the shaders
   as SPIR-V are taken from `out/build-vulkan`.
2. The tools, unpacked in one folder (`../herramientas/android`, or `TF_ANDROID_TOOLS`): `ndk` (r28c), `platform`
   (android-36), `build-tools` (36), `platform-tools`, `jdk` (17), `sse2neon` (v1.9.1).
3. `python android/build_apk.py` - the APK is `out/build-android/TransformersArmada.apk`.

## Putting it on the phone

    adb install -r out/build-android/TransformersArmada.apk

Or send the APK to the phone and open it there. The first time it asks for the game's files, in either way:

- **From a .zip on the phone** (its own button): any zip with the `game` folder in it, wherever in the zip - the PC's whole
  folder will do. Only that folder is taken; a copy cut short goes on where it was, and the phone's saved games are never
  replaced.
- **From the PC**, once the app has been opened:

      adb push game /sdcard/Android/data/org.tfarmada.recomp/files/

  By USB without adb: `Internal storage/Android/data/org.tfarmada.recomp/files/game`. 

Uninstalling the app deletes the folder, the saved games in it too. A new APK over the old one keeps it.

After a crash the app offers its log to share; a long press on its icon ("Registro") does too, at any time.

In that folder:

| | |
|---|---|
| `settings.ini` | the settings, as on the PC (F1's menu writes it) |
| `env.txt` | made by hand: `NAME=value` lines, variables for a test |
| `runs/play_<date>.err` | the game's log |
| `runs/crash.txt` | the last crash: its signal and addresses (`llvm-addr2line -e out/build-android/transformers/libmain.so 0x...`) |

## Playing

A gamepad by Bluetooth or USB, or the touch controls, which hide while a gamepad is connected. The left stick comes under
the thumb in the lower left; a drag in the free right half turns the view. The button at the top, the phone's back
gesture, or Select + Start opens the port's menu.

## What is different from the PC

- VU1's microcode runs without its translator to machine code (x86 only), and the emulated GS - the menus, the movies -
  is drawn by the CPU.
- No FFmpeg: the game's movies are decoded by the runtime's own small MPEG-2 decoder (`Mpeg2Decoder.cpp`, PS2Recomp patch
  1010; `PS2X_MPEG_DECODER=own` tries it on the PC). No HD movies, no updater, no Discord.
- Off the screen the game stands still; folding or opening the phone makes the window's surface again.
