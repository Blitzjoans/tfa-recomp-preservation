# Android (a first try)

The same game as an app for a 64-bit phone: the C++ of the port and the runtime built for ARM with the NDK, SDL3's
activity for the window, the sound and the pads, and the Vulkan renderer. Nothing of it is part of the PC's builds.

Two apps come out of the same sources:

- **The one in the [releases](https://github.com/Blitzjoans/tfa-recomp-preservation/releases)**, with none of the game's files in it. It makes the
  game's code on the phone from your disc ([game_module/README.md](../game_module/README.md)): no PC needed.
- **One with the game's code inside**, made on your PC as told below. It installs sooner, and it is **for your own phone only**: it holds
  code made from your disc, so do not pass it on.

## What the phone needs

- A 64-bit Snapdragon with an Adreno 700 or 800 GPU, Android 13 or later. The renderer asks Vulkan for 1.3 with dynamic
  rendering, `shaderDemoteToHelperInvocation`, `shaderClipDistance` and BC textures; most Mali GPUs have no
  `shaderClipDistance` and draw nothing.
- About 4.5 GB free, and as much again while the disc's image is still in Downloads.

## Making the one with the game inside

1. The PC's Vulkan build first (`build.ps1 -SkipRecompile -Vulkan -BuildDir build-vulkan`): SDL3, volk and the shaders
   as SPIR-V are taken from `out/build-vulkan`.
2. The tools, unpacked in one folder (`../herramientas/android`, or `TF_ANDROID_TOOLS`): `ndk` (r28c), `platform`
   (android-36), `build-tools` (36), `platform-tools`, `jdk` (17), `sse2neon` (v1.9.1).
3. The setup screen's pictures, from your disc, if you want them: `tools/setup_screen/README.md`.
4. `python android/build_apk.py` - the APK is `out/build-android/TransformersArmada.apk`.

## Putting it on the phone

    adb install -r out/build-android/TransformersArmada.apk

Or send the APK to the phone and open it there. The first time it shows the setup screen (`transformers/src/setup_screen.h`),
the same as the PC's: INSTALL THE GAME opens the phone's file picker for the image of your European disc (`.iso`, about 4 GB).
The screen can add the making of (an MP4, made into the game's format with the phone's own codecs) and the manual (a PDF) too, or
later from the port's menu > About. A copy cut short goes on where it was.

Android does not let an app see the files beside its APK. So the screen offers to look in Downloads (it asks for the permission
to see all files, only for that, and can be told no): a disc image, a film, a manual or a `.zip` with them that names the game is
found there and installed in one go. Without the permission, choose the `.zip` in the picker: the image inside is read as it is.

Two other ways in:

- **A .zip** with the `game` folder in it, wherever in the zip, chosen in the same place. The phone's saved games are never replaced.
- **From the PC**, once the app has been opened:

      adb push game /sdcard/Android/data/org.tfarmada.recomp/files/

  By USB without adb: `Internal storage/Android/data/org.tfarmada.recomp/files/game`. 

Uninstalling the app deletes the folder, the saved games in it too, unless Android's question about keeping its data is ticked
(`hasFragileUserData`). A new APK over the old one keeps it. The app of the releases gets it by itself (`transformers/src/updates.h`):
the main menu asks, it is downloaded to `runs/update/`, and Android's installer asks again; the first time Android also wants to be
told that this app may install others. That is what its internet and "install unknown apps" permissions are for, and nothing else.
The one made on your PC never looks for a new version. The setup screen (the port's menu > About) can delete only the game's
files, with the saves or without.

After a crash the app offers its log to share; a long press on its icon ("Log") does too, at any time.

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

With a keyboard or a mouse connected the game plays as on the PC (`java/org/libsdl/app/Desk.java`), in the PS2 mode too: the touch
controls go away, the mouse turns the view as soon as it is moved (Esc gives it back, a click takes it again) and points in the
game's menus, and the hints show the keys. A finger on the screen brings the touch controls back until a key or the mouse is used
again. When a mouse does nothing, the log's `[desk]` lines say what Android has told the app: the devices, whether the pointer is
captured, what has the focus, and how much has arrived.

## What is different from the PC

- VU1's microcode runs without its translator to machine code (x86 only), and the emulated GS - the menus, the movies -
  is drawn by the CPU.
- No FFmpeg: the game's movies are decoded by the runtime's own small MPEG-2 decoder (`Mpeg2Decoder.cpp`, PS2Recomp patch
  1010; `PS2X_MPEG_DECODER=own` tries it on the PC). No HD movies, no updater, no Discord.
- Off the screen the game stands still; folding or opening the phone makes the window's surface again.
