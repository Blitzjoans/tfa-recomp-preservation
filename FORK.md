# What this fork changes

[Español](FORK.es.md) · [README, with pictures](README.md) · [Every change, for developers](docs/CHANGES_FOR_THE_DECOMP.md)

This is a fork of [kayliox/transformers-armada-recomp](https://github.com/kayliox/transformers-armada-recomp), the static
recompilation of *Transformers* (PlayStation 2, 2004). It starts from the original's version 1.0.9. The recompilation, the
renderer and the sound are the original project's work. This page lists what was added or changed here.

The aim is to keep the game playable as it was, on the machines people own today: a faithful PS2 mode beside the PC one, a
Steam Deck mode, an Android version and the first steps of a PS Vita one.

**There is no game here**, nor in the downloads: they hold the program, and what comes from the disc is made on each device from its
owner's disc ([game_module/README.md](game_module/README.md)). A program built by hand, with `setup.ps1` or `android/build_apk.py`,
does hold the game's code and is only for whoever builds it.

## At a glance

| Where | State |
|---|---|
| Windows PC | Works. Direct3D 12 as in the original, Vulkan as an option |
| Steam Deck | Works through Proton, with a mode of its own |
| Steam Machine | Has a mode of its own, never tried on a real one |
| Android | Works on the one phone it was tried on (Snapdragon 8 Gen 5, Adreno 829) |
| PS Vita | An experiment, not playable: the headquarters drawn in an emulator, about one picture a second |
| Native Linux | As in the original. The scripts now take the European disc; not compiled since these changes |

Everything here was made and tested with the **European disc (SLES-52388)**. The American one (SLUS-20668) should build as before,
but nobody has tried it with these changes.

## Play modes

The **Mode** row, at the top of F1's first page, changes between them during the game: it starts again in the other mode and goes on at the same place. Each mode keeps
its own settings, and all of them share the saved games.

- **PC** (called *Mobile* on Android): the original port's look, with the additions below.
- **PS2:** as on the console. 30 frames a second, 4:3, the disc's own textures, letters, trees, distances, crosshair, controls and
  sound, with the port's extras off. F1 > Display > *Main menu extras* takes the added rows out of the main menu too, *Quit Game*
  among them: the disc's four are left.
- **PS2 original**, in F1 > Graphics > Render scale, draws with the console's own pixels (512x448) in any mode. In the PS2 mode the
  automatic scale starts there and only goes down.
- **PS2 at 50 Hz:** the disc's own 50 / 60 Hz question counts again. At 50 Hz the European game runs at 25 frames a second with its
  own films, and the game's speed stays the same.
- **Steam Deck:** chosen by itself on a Deck. 1280x800 (16:10) on its own screen, any monitor or TV as on a PC, changed while you
  play. Shows the pad's buttons, never keys.
- **Steam Machine:** full screen, high quality, FSR 3 / 4 on a 4K screen.

## Android

- The whole game as an app: Vulkan, gamepads by Bluetooth or USB, touch controls, five languages.
- The frame rate follows the phone's screen, with fixed limits and no limit as other choices. It goes back to 60 when the phone
  gets warm or cannot keep up.
- The picture's size follows what the graphics chip manages, and each pass loads only the part of the picture it touches.
- It asks less of the phone when it gets warm, before the phone slows itself down.
- The touch controls show the PS2 pad's buttons. A connected gamepad shows its own.
- With a keyboard and a mouse connected it plays as on the PC, in the PS2 mode too: the touch controls go away, the mouse turns
  the view and points in the menus, and the hints show the keys. A finger on the screen brings the touch controls back.
- The game is installed inside the app from your disc's image, or from a `.zip` that holds it.
- Sound up to 200 % with a limiter, and a log you can share after a crash.
- Needs Android 13 and a GPU with the Vulkan features listed in [android/README.md](android/README.md). Most Mali GPUs lack one.

## Graphics

Each of these has its own row in F1.

- **Scenery that changes its detail** (bridges, temples, ruins, stairs): it no longer jumps from one model to the other. Three
  choices: *Original*, *Dithered* (light, always solid) and *Morph* (one shape turns into the other).
- **Trees** go from picture to 3D model pixel by pixel.
- **Motion blur:** the PS2's own, which the port's renderer did not draw, and an optional short one when you transform.
- **CRT filter:** a TV by AV cable, a TV by SCART, a studio monitor or a computer monitor, with strength, curved glass, the size of the
  dots (by itself larger on a phone, where they were too small to see) and thick lines.
- **Soft particles:** spray, mist, smoke, shots, flashes and explosions fade where they meet a wall, the ground or the water instead
  of being cut in a straight line. One row for all of them, in F1 > Graphics > Effects.
- **FSR** explains itself: which one runs now, which ones your graphics card can use, and a button to turn it on. FSR 1 also works
  under Vulkan.

## Speed

- **Grass** grown on the GPU under Vulkan too, and only the grass in view.
- **Hidden objects** behind walls and hills are not drawn (an option).
- **Horizontal resolution:** fewer pixels across and every line kept, sharper than lowering both.
- Exact internal buffers, tiny distant objects left out, no margin beyond the picture's edges (options).
- *Low* turns all of these on, and each can be put back alone. On an AMD built-in GPU at 1280x800 and full render scale, *Low* went
  from about 13 to 8 ms of GPU time a frame.

## Controls and menus

- Button pictures for Nintendo Switch and keyboard. Those of the Steam Deck and current Xbox pads are read from your own Steam, and
  are not in this repository.
- The game's own crosshair no longer shakes with the mouse, and the small cross has an adjustable gap and dot.
- **Third-person zoom** with the right mouse button (an option): the camera comes over the robot's shoulder, with a click in and a
  click out or while the button is held, and you walk, jump and shoot as always. The crosshair stays on what it was on. The game's first
  person goes to the wheel's click. On a controller the zoom is R3, and the first person stays on Circle. F1 > Controls > *Aim*.
- **Improved Powerlinx** (an option, off by default): it uses 15% less health, gives all of it back up to where you were, and your hits
  do 20% more damage while it lasts (from 0 to 50%, as you choose). Transform while linked and the car charges: 1.5 seconds of turbo and three
  times the ramming damage. Off in the PS2 mode unless you turn it on there. F1 > Gameplay > *Powerlinx*.
- **One key for each thing** on the keyboard, as in today's shooters: Shift transforms, F acts, Q and E are the Mini-Cons.
- F1 works with a pad and with a finger, begins its Graphics page with the preset, marks what differs from it and puts it back.
- Every menu the port added, *Quit Game* too, in English, French, Spanish, German and Italian.
- *Invert Y axis* in every mode.
- When the game starts: straight to the main menu, as on the PS2, or as on the PS2 without the 50 / 60 Hz question.

## Installing and extras

- **Downloads for Windows, Steam Deck and Android** in [Releases](https://github.com/Blitzjoans/tfa-recomp-preservation/releases), with no
  need for Visual Studio, Python or Git. The program brings a translator and a compiler of its own and makes the game's part with them,
  on the PC or on the phone itself. Cut short, it goes on from where it was.
- **One setup screen on all of them**, which looks like the game's main menu. It finds the disc's image, the video and the manual lying
  near, inside a `.zip` too, and takes the backgrounds, the sharp letters and the icon from the disc as soon as it has it.
- **From the PC** it can also get a folder ready for the Steam Deck or the phone.
- **On the Steam Deck** it adds itself to Steam, with Proton chosen.
- **It updates itself.** The main menu says when a newer version is out, and *Update now* downloads it from this fork's releases, checks it
  and puts it over the old one, on Windows and on Android. On a Steam Deck it only says so.
- **Uninstalling from the program**, with your saved games kept if you want.
- **Two new rows in the main menu**, only if you bring the files: the *making of* from the Director's Cut (with a time line) and the
  printed *manual*. Neither is included.

## Bugs fixed that the original has too

Written apart, since they may be useful there as well:

- Films in any language but English played two sound tracks at once, so they crackled (patch 1014).
- Vulkan: after a hitch, only every other picture reached the screen for the rest of the session.
- Vulkan: FSR 1 closed the game.
- Vulkan: objects could go missing for a moment (two likely causes fixed; the fault itself was never reproduced).
- The Amazon's water looked blocky with the PS2's textures.
- *Main menu* as the starting screen also skipped the story's film after *New Game*.
- Each restart from F1 left one more process open.

## What is different without touching anything

Compared with the original's PC mode: trees change by pixels, scenery morphs, shots and explosions are soft (from *Medium* up),
transforming has a light blur, the crosshair is steady and the keyboard has [other keys](docs/PLAYING.md#keyboard-and-mouse). F1 turns
each one off and changes any key. The PS2 mode has none of the changes to the picture.

## Installing it

With the downloads: the steps are in the [README](README.md#install). To build it by hand, [docs/BUILDING.md](docs/BUILDING.md) and
[android/README.md](android/README.md). The [PS Vita](vita/README.md) has only that way, for now.

The original's `tfa-setup.exe` installs and updates the original, without these changes. This fork's own number is in
[EDITION](EDITION) and in F1 > About.

## Known limits

- Tested by very few people: a PC, a Steam Deck and one phone.
- The American disc, native Linux and the Steam Machine are untested with these changes.
- Loose objects that appear in the distance (huts, barrels) still come in by a pattern of pixels: there is no other model to change
  from.
- No HD textures or HD films on Android. Under Proton the setup screen cannot open a PDF.

## Credits and licence

The recompilation and the port are by **kayliox** and the people named in the [original README](README-ORIGINAL.md#credits), on
[PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j. This fork's changes were written with an AI assistant (Claude) and
directed and tried by the fork's owner. Same licence: GPL-3.0. Unofficial, and not connected with Hasbro, Atari, Melbourne House or
Sony.
