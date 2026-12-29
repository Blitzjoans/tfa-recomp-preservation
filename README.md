<p align="center">
  <img src="docs/images/fork-hero-en.jpg" alt="The same place in the PS2 mode with the CRT filter and in the PC mode" width="100%">
</p>

<h1 align="center">Transformers (PS2, 2004): preservation edition</h1>

<p align="center">
  <a href="README.es.md"><b>Español</b></a> &nbsp;·&nbsp;
  <a href="#install">Install</a> &nbsp;·&nbsp;
  <a href="#before-and-after">Before and after</a> &nbsp;·&nbsp;
  <a href="FORK.md">Full list of changes</a> &nbsp;·&nbsp;
  <a href="README-ORIGINAL.md">The original project's README</a>
</p>

This is an alternative version of
[kayliox/transformers-armada-recomp](https://github.com/kayliox/transformers-armada-recomp), the project that brings
*Transformers* for PlayStation 2 to the PC. All of that work is still here. This version looks at two other things:

- **Preservation.** A mode that plays like the console, down to its 50 Hz European version, its 512x448 picture and the
  television it was seen on.
- **Adjustments.** Details of the original game that stood out on a modern screen (scenery that jumps, smoke cut in a straight
  line) are smoothed without replacing them. Each one has a row in the menu, and turning it off brings the original back.

> [!IMPORTANT]
> **There is no game here and nothing to download ready to play.** You build it from your own disc. A finished program or APK would
> hold code taken from the game, so none is shared. The `tfa-setup.exe` of the original project installs the original, without
> any of this.

## Where it runs

| | State |
|---|---|
| **Windows PC** | Works. Direct3D 12, with Vulkan as an option |
| **Steam Deck** | Works through Proton, with its own mode |
| **Android** | Works on the one phone it was tried on (Snapdragon 8 Gen 5) |
| **Steam Machine** | Has its own mode, not tried on a real one |
| **PS Vita** | An experiment, not playable yet |
| **Linux without Proton** | As in the original project, not compiled again since these changes |

Everything was made and tested with the **European disc (SLES-52388)**. The American one (SLUS-20668) should work, but nobody has tried
it with these changes.

## Two ways to play, changed from the menu

![PS2 mode and PC mode in the same fight](docs/images/fork-modes-en.jpg)

**F1** opens the settings, also with View + Menu on a pad. Its first row changes the mode. The game starts again in the other
one, in the same place. Each mode keeps its own settings and they all share your saved games.

| | PS2 mode | PC mode |
|---|---|---|
| Picture | 4:3, the disc's textures and letters | 16:9, 21:9 and wider, sharp letters, HD textures if you make them |
| Frames per second | 30, or 25 at 50 Hz | Up to your screen's rate |
| Trees, grass and distances | Those of the console | Much further |
| Crosshair, controls and sound | Those of the console | Adjustable |
| The adjustments on this page | Off | On, one row each |

*Steam Deck* and *Steam Machine* are two more modes. The first is chosen by itself on a Deck.

![The first page of the settings](docs/images/fork-f1-display-en.jpg)

## Install

You need Windows 10 or 11 (64-bit), a graphics card with DirectX 12, about 15 GB free and **your own disc as an `.iso` file**.

**1. Get the code.** With [Git](https://git-scm.com/download/win) installed, open PowerShell in the folder where you want the game:

```powershell
git clone --recursive -b modos-ps2-pc https://github.com/Blitzjoans/tfa-recomp-preservation
```

```powershell
cd tfa-recomp-preservation
```

**2. Build it from your disc.** Change the path to your own:

```powershell
powershell -ExecutionPolicy Bypass -File .\setup.ps1 -Iso "D:\Games\Transformers.iso" -InstallPrerequisites -SkipHdTextures
```

It checks the disc, copies its files, translates the game's code and builds the program. `-InstallPrerequisites` installs the
tools you lack (Python and Microsoft's C++ tools, several GB). The first time takes about 15 to 25 minutes.

**3. Play** with `Play.bat`.

### The setup screen

On another PC, a Deck or a phone, the program can arrive without the game's files. It then opens this screen, looks for your disc's image beside itself
and asks before copying it:

![The setup screen: found, ready, installing, installed](docs/images/fork-setup-en.jpg)

It can also uninstall the game later, and keeps your saved games if you want.

### On a Steam Deck

1. Build it on a PC and copy the whole folder to the Deck.
2. In desktop mode, add `out\build\transformers\RelWithDebInfo\TransformersRecomp.exe` to Steam as a non-Steam game.
3. In its properties, under Compatibility, choose Proton Experimental.

### On Android

You make the APK on your PC, from your disc. It asks for several tools installed by hand: [android/README.md](android/README.md)
has the steps and the phones that can run it. The game's files go in from the app itself, with the screen above.

### Extras

| What | How |
|---|---|
| **HD textures**, made on your graphics card from your disc | In the game, F1 > Graphics > *Make HD textures*, or leave `-SkipHdTextures` out in step 2. Ten minutes to an hour or more |
| **Sharp letters and button pictures** only | Step 2 already makes them. Again: `.\tools\make_hd_textures.ps1 -FontsOnly` |
| **The setup screen's background** | [tools/setup_screen/README.md](tools/setup_screen/README.md) |
| **Vulkan version** | `.\build.ps1 -SkipRecompile -Vulkan -BuildDir build-vulkan` |
| **Making of and printed manual** in the main menu | Bring your own files: [docs/PLAYING.md](docs/PLAYING.md) |

If Windows refuses to run a `.ps1`, put `powershell -ExecutionPolicy Bypass -File` in front of it, as in step 2.

More about building: [docs/BUILDING.md](docs/BUILDING.md). If something fails: [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md).

## Before and after

The "before" pictures are this same program with the change switched off, which leaves the picture as it was.

### Scenery that changes its detail

The game swaps far, simple models for detailed ones as you come closer. On the console the swap is a jump. Walk through the water
towards the bridge and watch its pillars and slabs:

![Walking to the bridge with the three choices](docs/images/fork-bridge.gif)

The same change up close, on a temple's ruined corner. In *Morph* the stones grow out of the simple shape:

![The temple's corner with the three choices](docs/images/fork-temple.gif)

- **Original:** the PS2's jump.
- **Dithered:** one model gives way to the other pixel by pixel. The lightest choice.
- **Morph:** the simple shape turns into the detailed one.

### Trees

A far tree is a flat picture. On the PS2 the 3D tree fades in over it and both are see-through for a moment. Here they change
pixel by pixel.

![Trees before and after](docs/images/fork-trees-en.jpg)

### Shots, smoke and explosions

Flashes and smoke are flat pictures too. Where they met a wall they were cut in a straight line. Now they fade into it.

![An explosion against a wall, before and after](docs/images/fork-shots-en.jpg)

### Motion blur

The PS2's own motion blur was missing from the original project's renderer, and it is back as an option. There is also a new one, very
short, when you transform. That one is not from the PS2 and has its own row.

![Transforming, before and after](docs/images/fork-blur-en.jpg)

### The PS2's own resolution

*Render scale > PS2 original* draws with the console's 512x448 pixels, in any mode. In the PS2 mode, *Auto* starts there and only
goes down.

![The PS2 mode at the window's size and at the console's](docs/images/fork-ps2-size-en.jpg)

### CRT filter

Four screens of the time, with adjustable strength and curved glass:

![The four CRT screens up close](docs/images/fork-crt-en.jpg)

<p align="center"><img src="docs/images/fork-crt-tv.jpg" alt="The whole picture on a TV by AV cable" width="80%"></p>

### Crosshair

The game's own one no longer shakes with the mouse. The small cross has an adjustable gap and dot.

![Three crosshairs](docs/images/fork-crosshair-en.jpg)

### Button pictures

They follow what you are playing with, or stay on the one you choose. Nintendo Switch is new. Those of the Steam Deck and of current Xbox
pads are read from your own Steam.

![The same prompt with four controllers](docs/images/fork-buttons-en.jpg)

### Main menu

*Making of* and *Manual* appear if you bring those files. Everything the port adds is in English, French, Spanish, German and Italian.

<p align="center"><img src="docs/images/fork-menu-en.jpg" alt="The main menu with the new rows" width="70%"></p>

### What a picture cannot show

| | Before | After |
|---|---|---|
| **Films in any language but English** | Two sound tracks at once: crackling | One clean track |
| **50 Hz European version** | Always 60 Hz | The disc's question counts again: 25 frames a second, its own films, the same game speed |
| **Vulkan after a hitch** | Half of the frames reached the screen for the rest of the session | It recovers |
| **FSR 1 under Vulkan** | The game closed | It works |
| **Water in the Amazon with PS2 textures** | Blocky | Smooth |
| **Graphics time in *Low***, AMD built-in graphics, 1280x800 | About 13 ms a frame | About 8 ms |
| **Restarting from F1** | One more process left open each time | None |

Each graphics change has its row in F1, with an explanation:

![The graphics page of the settings](docs/images/fork-f1-graphics-en.jpg)

The complete list, with what is different by default, is in **[FORK.md](FORK.md)**.

## Known limits

- Very few people have tried it: one PC, one Steam Deck and one phone.
- Loose objects in the distance (huts, barrels) still come in dot by dot. They have no simple model to change from.
- No HD textures or HD films on Android, and most phones with Mali graphics cannot run it.
- The game's updater follows this repository, so each update builds again on your PC.

## Credits and licence

The recompilation, the renderer and the sound are the work of **kayliox** and the people named in the
[original README](README-ORIGINAL.md#credits), on top of [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j. If you like this,
visit [the original project](https://github.com/kayliox/transformers-armada-recomp).

This version's changes were written with an AI assistant (Claude), and directed and tested by the owner of this fork.

Licence: [GPL-3.0](LICENSE), the same as the original. Third parties: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This is an unofficial fan project, not affiliated with Hasbro, Atari, Melbourne House or Sony. *Transformers* is a trademark of Hasbro.
The pictures are captures of the game, for illustration.
