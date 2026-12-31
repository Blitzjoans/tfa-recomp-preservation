# Player guide

Everything you need to install, set up and play the recomp.

- [What you need](#what-you-need)
- [Install](#install)
- [Starting the game](#starting-the-game)
- [Controls](#controls)
- [Settings (F1)](#settings-f1)
- [Photo mode](#photo-mode)
- [Updates](#updates)
- [Your files](#your-files)

Something not working? See [TROUBLESHOOTING.md](TROUBLESHOOTING.md).

## What you need

- **Windows 10 or 11**, 64-bit.
- **A graphics card with DirectX 12 and Vulkan.** Any recent AMD, NVIDIA or Intel card works.
  Vulkan is used once, to make the HD textures.
- **About 15 GB of free space.**
- **Your own disc image of the European Transformers**, `SLES-52388`, as an `.iso` file.
  You can make one from your own disc with a DVD drive and a tool such as ImgBurn.
  It is the disc this edition is made and tried with (see [The European disc](#the-european-disc)). The USA one, `SLUS-20668`,
  should work too, but nobody has tried it with this edition's changes, and it has English only.
  The Japanese release does not work yet.

The setup installs the rest: Git, Python and the Visual Studio C++ build tools. Windows may ask for permission.

On Linux or a Steam Deck, the game also builds without Windows or Proton: see
[the original README's "Linux and Steam Deck"](../README-ORIGINAL.md#linux-and-steam-deck). [Your files](#your-files)
below shows where each layout keeps its files.

## Install

### With a download (recommended)

The steps for a Windows PC, a Steam Deck and an Android phone are in the [README](../README.md#install). A downloaded copy keeps
everything in one folder of its own, by default `Transformers Armada` in the `Games` folder of one of your drives (the setup shows
which, and you can choose another). It has no HD textures. What follows, down to the game's own menus, is about a build made by hand.

### From the command line

```powershell
git clone --recursive -b modos-ps2-pc https://github.com/Blitzjoans/tfa-recomp-preservation
cd tfa-recomp-preservation
.\setup.ps1 -Iso "D:\Games\Transformers (USA).iso"
```

- `-InstallPrerequisites` installs any missing tools with winget.
- `-SkipHdTextures` leaves out the HD textures. You can make them later in the game (F1 > Graphics > Make HD textures) or run `setup.ps1` again.
- `-MakingOf video.mp4` and `-Manual manual.pdf` add your own video and manual to the main menu.
- If the setup stops, run it again. Finished steps are kept.

For a manual build, see [BUILDING.md](BUILDING.md).

## The setup screen

A program that finds no game files opens a screen of its own instead of the game (`transformers/src/setup_screen.h`): choose the
image of your European disc (`.iso`, or the disc in a drive) and it copies the disc's files into the game folder, about 4.5 GB.
It says so when the image is another game's, another region's, cut short, compressed or changed; a copy that is stopped goes on
where it was. The making of and the manual can be added there too. Keyboard, mouse, pad or finger.

What it needs is looked for first beside the program (`transformers/src/setup_beside.cpp`): the disc's image, an MP4 of the making
of, the manual (a PDF, or its pages as pictures), or a `.zip` that holds them - in the program's folder, the one above it, and a
folder named `Para instalar` or `To install` in either. Found, INSTALL EVERYTHING puts all of it in at once and nothing has to be
chosen. An image inside a `.zip` is read where it is, without unpacking it first (stored or deflated). On Android, where an app
cannot see what is beside its APK, the same looking is done in Downloads once you allow it; or choose the `.zip` itself.

### Uninstalling

The program writes nothing outside its own folder: no registry, nothing in AppData or Documents. Deleting the folder removes all of
it (on a Steam Deck, also take the game out of the Steam library). An app on Android is uninstalled like any other, and its files -
the game, the saves, the save states, the settings - go with it, unless you leave Android's "keep the app's data" ticked.

To delete only the game's files (4.6 GB or more) and keep the program: F1 > About > *Making of, manual or uninstall* > GAME
INSTALLED > *Uninstall the game*. It asks whether your saves stay. It deletes what the setup puts there, by its name (the folders
`SOUND`, `IOP`, `FMV` and `MANUAL` whole), never through a link, and leaves any other file in `game\`.

What is worth keeping: the memory card, `game\mc0`, and the save states, `quick.ps2state` and `states\`, all in
`transformers-armada-recomp\`.

## Starting the game

Start the game with the desktop shortcut, or with **`Transformers Armada.exe`** in the folder you installed into.
The setup program also has a Play button. To add the game to Steam or another launcher, give it
`Transformers Armada.exe`.

On the first start the game uses good default settings for most PCs. Press **F1** to change them.

## Controls

A controller, the keyboard and the mouse all work at the same time. The game's own hints show the buttons of the
device you used last.

### Controllers

DualSense, DualShock 4 and Xbox controllers work out of the box. Other controllers work through Steam Input or as
Xbox-style controllers.

| Action | PlayStation | Xbox |
|---|---|---|
| Move | Left stick | Left stick |
| Camera | Right stick | Right stick |
| Fire | R1 | RB |
| Jump, movement Mini-Con | L1 | LB |
| Transform; menus: back | Triangle | Y |
| Mini-Con abilities | L2, R2 | LT, RT |
| Aiming view (toggle) | R3 or Circle | Right stick click or B |
| Third-person zoom, when chosen (below) | R3 | Right stick click |
| Action; menus: confirm | Cross | A |
| Powerlinx | Square | X |
| Pause | Options (Start) | Menu |
| Answer an HQ call (Select) | Create (Select) | View |

On a DualSense or DualShock 4, vibration and the light bar work too. Set them in **F1 > Controls**.

To put the buttons elsewhere, use **F1 > Controls > Controller buttons**: click Change and press the button you want.
**Triggers fire** puts Fire and Jump on the triggers and the Mini-Con abilities on the bumpers; **Reset to default**
undoes it. The F1 menu's own buttons always stay the same. (The game's on-screen button pictures still show the
original buttons.)

### Keyboard and mouse

Click into the game window to give the mouse to the game. **Esc** gives it back. A phone with a keyboard and a mouse connected
plays the same way, with no click needed: its touch controls go away, and a finger on the screen brings them back.

| Action | Keys |
|---|---|
| Move | W A S D |
| Camera | Mouse (with none, I J K L) |
| Fire | Left mouse button (with no mouse, Left Alt) |
| Jump, movement Mini-Con | Space |
| Transform | Left Shift |
| Action (Cross) | F |
| Mini-Con ability (L2) | Q |
| Mini-Con ability (R2) | E |
| Powerlinx (Square) | R |
| Aiming view (toggle) | Right mouse button, or C |
| Answer an HQ call (Select) | Tab |
| Pause (Start) | Esc or Enter |
| D-pad | Arrow keys |

In the menus Enter, Space or a left click confirms, and Esc or a right click goes back.

Change any key in **F1 > Controls**: click **Change** and press the new key, or **Add** to keep the old one too.
**F1 > Controls > Drive with movement keys** lets W and S drive the car. These are the keys since edition 0.26; if you had changed some
before, yours stay and the rest are the new ones.

**F1 > Controls > Aim (right click / R3)** says what the right mouse button does on foot, and R3 on a controller:

- **First person, click** (the default): the game's own aiming view. A click each for in, zoom, zoom, out.
- **First person, hold:** the same while you hold the button. The mouse wheel changes the zoom.
- **Third person, click** and **Third person, hold:** the camera comes over the robot's shoulder and enlarges what you point at (**Third-person
  zoom**, 1.25x to 2.5x). You walk, jump and shoot as always, and the crosshair stays on what it was on. The first person goes to the
  middle button (the wheel pressed): a click in, a click out, and in it the right button zooms. **On a controller** the zoom is R3 (the
  right stick pressed: RS on Xbox, R3 on the Steam Deck, the right stick's click on a Switch pad) and the first person stays on Circle (B),
  where R3 zooms as in the game. The two **first person** choices leave a controller exactly as the game has it.

### Function keys

| Key | What it does |
|---|---|
| F1 | Opens and closes the settings menu |
| F3 | Shows or hides the frame rate |
| F6 | Saves a quick save state |
| F9 | Loads the quick save state |
| F8 | Photo mode |
| F11 | Switches between a window and full screen |

Save states are kept in `saves\states` in the folder you installed into (`states` in the checkout on native
Linux). They are a copy of the game's memory, so keep them private, like your disc image.

A save state holds the game's memory as that build lays it out, so it loads only into a build with the same layout.
The Windows and Linux builds can differ there: a state made by the Windows build has been refused by the Linux build
with "made by a build with a different memory layout". Do not count on moving states between them. Memory cards are
the game's own PS2 saves and work in both builds: move progress with **F1 > Saves**, or by copying `mc0` and `mc1`.

## Settings (F1)

Press **F1** to open the menu over the game. Use the mouse, the arrow keys or a controller. Most settings change
at once. A few (marked **RESTART**) need the game to start again: the menu offers **Restart now**, which brings
you back to the same moment.

Your choices are saved in `settings.ini` in the folder you installed into.

### Display

| Setting | What it does |
|---|---|
| When the game starts | Main menu: straight to New Game / Continue in a second or two. As on the PS2: everything, from the beginning. PS2, no Hz menu (European disc): the same without the question about 50 or 60 Hz. Each game mode keeps its own choice. |
| European TV | PS2 mode, European disc. 60 Hz: 30 frames a second. 50 Hz: 25, as on a European console in its 50 Hz mode, with the disc's own films for it. The game's speed is the same. |
| Display mode | A window, or full screen. F11 switches too. |
| Screen | Which monitor the game uses. |
| Aspect ratio | 4:3, 16:9, 21:9, Match screen, or Ultrawide 2.4:1. Wider shows more at the sides. |
| Field of view | How wide the camera sees. |
| Frame rate limit | The most frames a second the game draws: 30, 60, 90, 120, 144, 165, 240 or Unlimited (Linux also offers 45). The game always runs at its true speed. |
| Show frame rate | A frame counter in the corner (F3). |
| Sharp text | The game's fonts, redrawn sharp. |
| Button prompts | Match device (your keys, or your controller's buttons), PlayStation, Xbox, or PS2 (original). |
| Crosshair | The size of the aiming crosshair. |
| Crosshair gap | The small cross: how far its four bars stand from the centre, 0% to 600% (100% is the first gap). |
| Crosshair dot | The small cross: its middle dot, on or off. |
| HQ menu panels | The size of the HQ's hologram menus. |
| Speedrun timer | A timer with a split for each level. |

### Graphics

| Setting | What it does |
|---|---|
| Preset | Low, Medium, High or Ultra (and PS2 in the PS2 mode): one choice for the settings below. It stays chosen when you change one of them: the row says how many differ, each of them is marked **Changed**, and **Reset N changed settings to ...** puts them back. |
| Render scale | How many of the window's pixels the picture is drawn with, on both axes. *PS2 original*: the console's own size, 512 x 448 (512 lines in the European 50 Hz picture), whatever the screen; a wider picture than 4:3 gets more pixels across, of the same shape. In the PS2 mode, *Auto* starts at that size and only goes down. |
| Horizontal resolution | Full, 75%, 67% or 50% of the window's width, every line kept: sharper than a render scale that saves as much. It does not add to a render scale already below it. |
| Soft particles | Spray, mist, smoke, shots, flashes and explosions fade out where they meet a wall, the ground or the water: Off (cut in a straight line, as on the PS2; the PS2 mode's), or how far from it they begin to. |
| CRT filter | The picture as a television of the time showed it: a TV by AV cable, a TV by SCART, a studio monitor or a computer monitor. Strength and curved glass have their own rows. |
| CRT dot size | How large the screen's coloured dots are. Automatic: the tube's own, and twice that on a phone, whose pixels are too small for them. Fine to Very large: one to four times the tube's own. |
| CRT lines | Thin: one for each of the console's 448. Thick: half as many, twice as thick. |
| Internal buffers | Exact: the scene drawn at exactly the size you see, about a fifth less work for built-in graphics at a 100% render scale. Larger: the next whole multiple of the console's. |
| Renderer | Native (the new Direct3D 12 renderer, faster and sharper) or Emulated (the PS2's look). |
| Draw distance | How far you see detail. Under Advanced: scenery, forest, far trees, grass and ground detail separately. |
| Trees | Every tree as a full 3D model at any distance. Looks best, costs the most. |
| Tree change: picture to 3D | How a far tree's flat picture turns into its 3D model as you come nearer. Dithered: pixel by pixel over a longer stretch, as newer games do it (the PC mode's). See-through (PS2): the console's own short fade. |
| Scenery change: plain to detailed | How a bridge, a temple or stairs turn from their plain far-away model into the detailed one. Original (PS2): from one moment to the next, as on the console. Dithered: the detailed one comes in over the plain one in a fine pattern of pixels (Low's and Android's). Morph: the shapes turn into each other (the PC mode's). With both, barrels, huts and pillars appear in the pattern. |
| Hidden objects | Skipped: what walls and hills hide from the camera is not drawn (tested against the picture of a few frames before). Less work for the processor, most in closed places. |
| Tiny distant objects | Drops scenery a few pixels tall sooner than the console did. |
| Beyond the picture's edges | How much is drawn just outside the view. None is the console's; a little more hides objects appearing at the edges when you turn fast. |
| Enemy detail | How detailed enemies look at a distance and in crowds. |
| Anti-aliasing | Smooths jagged edges: edge filter, multisampling (up to 8x) and supersampling (1.5x). |
| Texture quality | Texture sharpness and filtering. Low suits 4 GB graphics cards. |
| Sharp distant textures | Keeps textures sharp into the distance on high-resolution screens. |
| HD textures | The HD textures made from your disc, on or off (native renderer; takes a restart). Its buttons open their folder, **Make HD textures** (says the disk space and time first), **Verify HD textures** (checks images without changing them) and **Remake N broken images** (after a verify that found some). On Linux, the maker buttons show [commands to run in a terminal](BUILDING.md#hd-textures-and-sharp-fonts). |
| Texture pack | Emulated renderer only: PCSX2 texture packs from a replacements folder. Not the HD textures. |

On built-in graphics (Intel, AMD's in the processor) the game starts on the **Low** preset, drawn at a render
scale of 67% and enlarged with FSR 1, which keeps it sharper than the PS2 (at least 480 lines; the PS2 shows 448).
Low leaves Smooth edges off (it costs a laptop's graphics chip about a millisecond a picture); turn it on in F1 if
you prefer softer edges.
That render scale then follows what the graphics chip manages: where it cannot keep the frame rate, it drops (down to
50%, a little softer than the PS2 in the heaviest places) and climbs back as soon as there is room. F1 shows it as
**Render scale: Auto (now N%)**; picking a value there fixes it.
Low also uses 75% horizontal resolution, exact internal buffers, the short tree fade, no margin beyond the picture's
edges, and leaves out hidden and tiny distant objects. Each has its own row: if something looks wrong, put that one
back and stay on Low.
Only the settings you have not changed start there: anything you pick in F1 stays as you set it. Stronger built-in
graphics (Iris Xe, recent AMD) can raise the preset.

The **Ultra** preset sets everything to its highest but the forest: the longest distances, full enemy detail,
8x multisampling with 1.5x supersampling and Ultra textures, with the forest at 2x. It needs a strong graphics
card. If the frame rate drops, try **High**. A longer forest (3x, 4x) and every tree in full 3D are under
Graphics > Advanced (Forest distance, Trees): very heavy, they can drop the frame rate a lot, even on strong
graphics cards.

If a graphics card makes the HD textures black (some GTX 16-series cards do), the maker notices, tries safer
ways, and if none works it makes none: F1 says so and the game shows its own textures. After a graphics driver
update, **Make HD textures** tries again.

### Controls

Mouse speed, mouse in menus, vibration, the light bar, the stick dead zones, the stick response, car steering and the
key layout.

- **Left / right stick dead zone, Auto** (the default): the game measures where each stick rests when you let go of it
  and ignores that much, so a worn stick that does not come back to the centre does not make your robot walk or your
  car steer on its own. A stick that rests at the centre keeps the usual 5%. You can also pick a fixed size.
- **Stick response, Modern** (the default): a light touch walks, about a third of the stick runs.
  **Off** gives the original response back.
- **Car steering, Original** steers as on the PS2. **Tuned** is gentler near the centre.

### Sound

Volume, from Off to full.

### Gameplay

- **Camera:** third person, first person, or first person with the game's aiming view on foot.
- **Photo mode** (also F8).
- **Powerlinx, Original** (the default): as on the console. While it lasts, everything but your Autobot runs at 45% of its speed; it uses up
  4.5 health a second (1.5 below 30% of the health), and once off, half of that comes back, at 1.5 a second.
- **Powerlinx, Improved:** it uses 15% less (3.8 and 1.3 a second), and all of it comes back, at 3 a second, up to the health you had when
  you linked. Link again before it is all back, and the health you have then is the new top. What enemies take does not come back.
  Transform into the car while linked and the link breaks as ever, but the car charges: from when you first accelerate (within two seconds),
  1.5 seconds of turbo and three times the damage to what you run into.
- **Mini-Con teams and the Powerlinx:** three Mini-Cons of one team make it use less health (10% green, 20% blue, 30% red, 40% purple, 50%
  gold), in both. They make it last longer; they do not add damage.
- **Powerlinx damage** (with Improved): how much more damage your shots and blows do while it lasts: +20% unless you change it, up to
  +50%. The original adds none.
- The **PS2 mode** starts with the original; its own F1 page can change it, and the PC mode keeps its own choice.

### Saves

Your memory card saves, and import or export of PS2 saves (through `saves\backups` and `saves\exports` in the
folder you installed into; `Saves/backups` and `Saves/exports` in the checkout on native Linux). Save states by name.

### About

Your version, what is new, and updates.

## The main menu's extra rows

Two things that are not on the disc have a row of their own in the main menu, in both play modes, once you bring them. The
easy way is the setup screen: F1 > About > *Making of, manual or uninstall*, which takes an MP4 and a PDF. By hand:

- **Making of:** the film of the Director's Cut's second disc, at `FMV/MAKINGOF.PSS` in the game folder. It has to be in
  the game's own film format; an MP4 becomes one with

  ```powershell
  .\tools\film_to_pss\build.ps1        # once: needs Visual Studio's C++ tools, downloads nothing
  .\out\film_to_pss\film_to_pss.exe making-of.mp4 game\FMV\MAKINGOF.PSS
  ```

  About 40 MB a minute. Start or Cross ends it, as the game's own films.
- **Manual:** the printed manual's pages as pictures, in `MANUAL/<language>/` (`en`, `fr`, `es`, `de`, `it`). From a PDF or
  a folder of photographs:

  ```powershell
  .\tools\manual_pages\manual_pages.ps1 manual.pdf -Language es
  ```

  It opens in the game's language, or in English. Left and Right turn the page, Cross makes it larger, Up and Down change
  the language (or move a page made larger), Circle closes it; with a finger: swipe, tap, and the cross in the corner.

Under Proton (Steam Deck) nothing opens a PDF and perhaps not an MP4: there the setup screen takes the film as a `.PSS` made on
a PC and the manual's pages as pictures.

## Photo mode

Press **F8** (or **F1 > Gameplay > Photo mode**). The game freezes and the HUD hides. Look with the mouse and move
the camera with W A S D. Press F8 or Esc to leave.

## Updates

The game checks for a newer version by itself, a little after it starts and then every few hours. When there is
one, a small notice shows in the menus.

**F1 > About > Update now** saves the moment you are at, closes the game, updates and rebuilds it on your PC, and
starts it again right where you were. Your settings, saves and memory cards stay as they are.

You can also update with the setup program (open it on your install folder) or from the command line:

```powershell
.\update.ps1              # gets the new version and rebuilds what changed
.\update.ps1 -CheckOnly   # only says whether there is something new
```

If you changed files in the install folder yourself, the update keeps your changes on a branch of their own
(named like `my-changes-2026-11-01-1430`) and tells you. Nothing is lost.

To turn the automatic check off: **F1 > About > Check for updates automatically**.

On a Steam Deck or another Linux PC (Proton) the check works too, without Git: it asks GitHub directly. There is no
**Update now** there, because building needs Windows: update on your Windows PC and copy the folder over again.

## Your files

Everything the setup makes from your disc stays on your PC.

**Windows: the install folder.** The setup keeps your things in folders of their own, so the whole folder can be
copied or moved as one:

| Folder or file | What it is |
|---|---|
| `Transformers Armada.exe` | Starts the game (give this one to Steam or another launcher) |
| `settings.ini` | Your settings |
| `saves\` | Your memory cards (`mc0`, `mc1`), save states (`states`) and F1 > Saves' `backups` and `exports` |
| `logs\` | The game's, the setup's and the updates' logs |
| `data\` | Your extracted disc (`game`), the HD movies and the shader cache |
| `transformers-armada-recomp\` | The game built from your disc (`work\`, `out\`), and the HD textures (`hd_textures\`) |

**Linux (native): the checkout.** There is no separate install folder: the game and your files stay in the folder
you cloned the repository into:

| Folder or file | What it is |
|---|---|
| `settings.ini` | Your settings |
| `game/` | Your extracted disc, and your memory cards (`mc0`, `mc1`) |
| `states/` | Save states |
| `Saves/` | F1 > Saves' `backups` and `exports` |
| `runs/` | The game's logs |
| `hd_textures/` | The HD textures, made by `./tools/make_hd_textures.sh` |
| `out/` | The game built from your disc |

To back up your saves on Windows, copy `saves`; on Linux, copy `game/mc0`, `game/mc1`, `states` and `Saves`. To move
the game to another drive, another PC or a Steam Deck, copy the whole install folder on Windows, or the whole
checkout on Linux: the game finds everything from where it is.

Never share or upload `saves`, `data` or the built game on Windows, or `game`, `states` or `Saves` on Linux: they
contain game data.

A Windows install from before this layout is moved by its next update, after a backup of your saves and settings in
`saves\backups`. The old files stay where they were. The native Linux checkout already keeps its files this way, so
nothing moves there.

## The European disc

The European release (`SLES-52388`) is the one this edition is made and tried with.

- **Language (European disc only)**: English, French, German, Spanish or Italian, text and voices:
  **F1 > Gameplay > Language**. Auto follows your Windows language. The USA disc has English only, and has no such
  setting.

  > **Changing the language while you play:** the voices and the button bar at the bottom of the screen change at
  > once. Most menu text changes when its screen is shown again. **The HQ's titles under its big icons (Autobots,
  > Options, Quit...) keep the old language until the HQ is loaded again** (after a mission), and so does the bar
  > on **Extras > Movies**. The original game had no language menu: it chose its language once, at start-up.
  > **For everything in one language, set it before you start, or close the game and start it again after
  > changing it.**
- **50 Hz or 60 Hz**: in the PS2 mode the choice is the console's own - 30 frames a second at 60 Hz, 25 at 50 Hz with the disc's
  films made for it, the game's speed the same in both. The game's screen asks it (**When the game starts**: As on the PS2), and
  **F1 > Display > European TV** changes it at any moment. The other modes run at their own frame rate and do not ask.
- **Saves**: the European disc keeps its saves in its own folder on the memory card (`BESLES-52388 TRANSFM`).
  **F1 > Saves** imports a USA save into it, and exports either kind.
