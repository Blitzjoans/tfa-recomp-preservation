# This fork's changes, one by one, with the native decomp in mind

[Español](CHANGES_FOR_THE_DECOMP.es.md) · [Summary for players](../FORK.md)

Everything this fork adds to or changes in
[kayliox/transformers-armada-recomp](https://github.com/kayliox/transformers-armada-recomp), listed to decide what is worth taking to the
version made from the decompilation. Each change has a code (A1, C2...) so that it can be talked about.

- **Starting point:** the original's commit `93e53aa` (version 1.0.9, 23 December 2026).
- **Up to:** this fork's edition 0.27, 31 December 2026.
- **Tried with** the European disc (SLES-52388) on a Windows PC (Direct3D 12 and Vulkan), a Steam Deck and one Android phone. Nobody has
  tried it with the American disc.
- **The native decomp:** on 31 December 2026 it has no public code or downloads. What is said here about how each change would fit comes from
  the original's README and its `native_render/README.md`, not from having seen the beta.

## How to read it

| Mark | What it means |
|---|---|
| 🟢 **Direct** | It is about the game's behaviour or the renderer both versions share (`nr_core`). The idea and much of the code hold |
| 🟡 **Adapt** | The idea holds, but today it hooks recompiled functions. In the decomp it would be written inside the game's function, and shorter |
| 🔵 **Separate** | A piece of its own: it can be taken nearly as it is |
| ⚪ **Recomp only** | It exists because of how the recompilation is made. The decomp would not need it |

The paths `src/` and `nr/` are `transformers/src/` and `transformers/native_render/`. Addresses are the American disc's (SLUS-20668) unless
said otherwise; [PAL_ADDRESSES.md](PAL_ADDRESSES.md) tells how they become the European one's.

## What I would offer first

1. **A1 and A2**: two faults anyone meets with the game in another language, and in the first level. Few lines, nothing to decide.
2. **A3, A4 and A5**: Vulkan faults.
3. **B1**: the PS2's motion blur, which the native renderer did not draw, with how it works.
4. **C1 and C2**: the scenery's detail changes without a jump.
5. **B2**: the European 50 Hz mode.
6. **D1 and D2**: grass on the GPU, and hidden objects not drawn.
7. **F4**: the menus in five languages.
8. **G1**: the PS2 mode, as a list of what the port changed and how each thing is put back.
9. **I**: Android, if the decomp means to go there.

---

## A. Bugs fixed that the original has too

### A1. Films played two languages at once 🟢
In every language but English, films with several sound tracks mixed the English one and the chosen one in pieces of 4 KB: a crackle, heard in
the film after *New Game* for one. 46 of the European disc's 94 `.PSS` films have five tracks.
The cause: Sony's film library hands out each track by its type **and** its number (table at `0x619D78`: PCM is `FF A0 00 <track>`, ADPCM is
`FF A1 00 <track>`), and the port took either type. A new player also kept the callbacks of the one before it.
**Where:** patch `1014`. **Commit:** `010e548`. **In the decomp:** check whether its `.PSS` reader hands them out alike; if it is the port's, it has
the same fault.

### A2. Blocky water and characters when a texture has no levels 🟢
With `TEX1.MXL = 0` the PS2 always uses the magnification filter. The port used the minification one with distance, which in this game is
"nearest": the Amazon river's reflection was drawn in squares (with the disc's textures). Four lines.
**Where:** `nr/nr_draw.cpp`. **Commit:** `010e548`. **In the decomp:** the same, if it uses `nr_core`.

### A3. Vulkan: half of the pictures never reached the screen 🟢
After a hitch, the frame rate limit left a picture out without giving its place in the window back. With a few places lost, the game drew 60
and 27 to 30 were seen for the rest of the session.
**Where:** `nr/vulkan/nr_vulkan.cpp`, `nr_vulkan_window.cpp`. **Commit:** `93a15dc`.

### A4. Vulkan: FSR 1 closed the game 🟢
EASU and RCAS now run in Vulkan's own window. FSR 3 / 4 asked for where it cannot run becomes FSR 1 and not a plain stretch.
**Where:** `nr/vulkan/nr_vulkan_window.cpp`, `nr/nr_taa.cpp`. **Commit:** `41be2c1`.

### A5. Vulkan: objects gone for a moment 🟢
Two likely causes fixed: a flat stand-in texture for a frame while the right one was loading, and a missing barrier between two passes on the
same target. **The fault could never be reproduced at will**, so the evidence is that it has not been seen again.
**Where:** `nr/nr_frame.cpp`, `nr/vulkan/nr_vulkan.cpp`. **Commit:** `7043b7a`.

### A6. Starting at the main menu skipped the story's film 🟢
`NINTRO` was taken for one more logo and did not play once a difficulty was chosen. It is no start screen: the game plays it as a new game begins.
**Where:** `src/start_screens.cpp`. **Commit:** `8f0b8ef`.

### A7. Mouse clicks in the game's menus under SDL's window 🔵
The menus counted clicks in GLFW's callbacks, which never come when the window is SDL's. That is why the mouse did nothing in the menus on
Android. From the code, Linux with `PS2X_PLATFORM=sdl3` would do the same, but that has not been tried.
**Where:** `src/profiler.cpp`, patch `1021`. **Edition:** 0.24.

### A8. Smaller ones
- ⚪ Each restart from F1 left one more process open (`src/restart_wait.cpp`, `309a60c`).
- 🔵 The F1 menu reopened after a restart drew before Vulkan was ready and closed the game (`a699725`).
- 🔵 A quote left open in Windows' `PATH` hid Git from the setup (`0b21ccb`).
- 🔵 On a screen with many lines, FSR 1 was left out without a word (`802dc46`).

## B. Closer to the PS2

### B1. The original motion blur 🟡
The PS2 mixes the picture before into the new one as each frame ends. The native renderer did not draw it: the copies are made with the
display's buffers once the list is closed.

- It happens in `vlSupersamplingRenderScheme`, slot 2 (`0x244E10`), with the blended copy `0x206A50`.
- The weight is 0.5 times the render state's float 19, held between 0 and 1. The cameras set it: 0.6 in third person (30% of the picture before
  stays) and up to 1.3 when aiming.
- At 60 frames a second (`0x6CD984` at 0) the game itself raises the value to 1.1, so that the trail lasts the same.
- The copy goes on every other line (`SCANMSK`), so what is really seen is `(w + w·w) / 2`.

Here the weight the game works out is read, and applied before the HUD. The trail lasts the same at any frame rate.
**Where:** `src/screen_blur.cpp`, `nr/nr_frame.cpp` (`runEcho`). **Setting:** `TF_IMAGE_BLUR`. **Commit:** `7043b7a`.
**In the decomp:** the game's function will be there already; only the renderer's mix is missing.

### B2. The European 50 Hz mode 🟡
The European disc asks for 50 or 60 Hz at the start, and the port ignored the answer. Now at 50 Hz the game runs at 25 frames a second, with
that mode's 512 lines and its own films (`FMV\P*.PSS`), at the same speed. It can be changed in the middle of a level, in the HQ, with cars
moving and when a save state is loaded.
**Where:** `src/overrides.cpp` (`updatePalTiming`, `setConsoleRate`), `decomp/timing/rates.cpp`, `src/start_screens.cpp`, patch `1016`.
**Setting:** `TF_PAL_RATE`. **Commit:** `d35ac84`. **In the decomp:** the game has both rates already; the hard part is leaving nothing of one in the
other (the level's period, the cars, the governor).

### B3. The console's resolution 🟢
*PS2 original* draws at 512x448 (512 lines at 50 Hz) whatever the screen.
**Where:** `nr/nr_frame.cpp` (`ps2Size`). **Commit:** `58156ee`.

### B4. Three ways to start 🟡
Straight to the menu, everything as on the PS2, or as on the PS2 without the 50 / 60 Hz question.
**Where:** `src/start_screens.cpp`. **Setting:** `TF_START_SCREENS`. **Commit:** `b51ea77`.

### B5. Invert Y in every mode 🟡
A row that acts at once. The game's byte means the opposite in the PC mode and on the console, so each mode keeps its own.
**Where:** `src/pc_settings_row.cpp`, `src/play_mode.cpp`. **Commit:** `8f0b8ef`.

## C. The picture

### C1. Scenery that changes its detail, dithered 🟡
Bridges, temples, ruins and stairs jumped from one model to the other between two frames. Over the last 15% of the distance both levels are
drawn and share the pixels by a pattern, in two halves, so that one of the two is always whole and nothing shows through.

What was found out about the game:

- `vlLODSwitcher::Cull` (`0x26B260`): children with a byte of levels at `+0x60`; the level is the highest whose distance (`0x61A960`, six floats set
  by each level) lies beyond the piece's depth.
- Loose objects (`taIncidentalObjectStreamlined`, `0x33FEE0`, European `0x33FED0`): left out from the lesser of their level's distance and 750 over
  the view's factor (`0x2B2130`).
- Shared models (`vlSceneNodeInstance`, `0x2173D0`): their parts do not know they belong to a piece that is changing.
- Two pieces that take turns (`Swap_LoBrick` / `Swap_HiBrick`, `Swap_loStairs` / `Swap_HiStairs`): one thing in two objects.

**Where:** `src/lod_dither.cpp`, `nr/nr_frame.cpp`. **Setting:** `TF_LOD_DITHER=1`. **Commits:** `b51ea77`, `0cf8941`, `d13cb20`.
**In the decomp:** much simpler, written inside `Cull`. Half of the code here follows the draw lists from outside.

### C2. Scenery that changes its detail, morphed 🟡
Each vertex of a model gets the nearest point of the other model's surface, and the two shapes grow into each other. Worked out on a thread of its
own (1 to 70 ms a batch) with nothing prepared beforehand. It costs about 0.3 ms of the render thread at the worst place measured, and only while
a piece changes.
**Where:** `nr/nr_lodmorph.cpp` (no graphics API in it), `nr/nr_lodshare.h`. **Setting:** `TF_LOD_DITHER=2`. **Commit:** `d13cb20`.
**Explained in** [RENDERER.md](RENDERER.md), with the two traps that took longest. **In the decomp:** `nr_lodmorph` can be used nearly whole; with the
models at hand, the places could be worked out as the level loads.

### C3. Trees go from picture to 3D pixel by pixel 🟡
The original fades the flat picture through the whole tree and then lowers its alpha. Here the pattern shares the pixels out, also for the
trunk-only trees and those made late (32 a frame at most). The pixels write their depth, so the water behind does not cover them.
**Where:** `src/overrides.cpp` (`treeDitherFrame`), `nr/nr_frame.cpp` (`ditherTree`). **Setting:** `TF_TREE_DITHER`. **Commits:** `41be2c1`, `802dc46`.

### C4. Every effect fades where it meets something 🟢
Spray, mist, smoke, shots, flashes and explosions ended in a straight cut at a wall, the ground or the water (on the PS2 too). The original
softened only the game's particles (`TF_SOFT_PARTICLES`), by a fixed depth, and the last batch of each group stayed cut. Now one setting
covers all of them, and each fades over a length in keeping with its own size, as a share of the distance.

- **About the game:** four kinds. The particle pipelines' packets, VU1's sprites (routines `0x2740` and `0x22A0`), quads facing the camera, and
  quads along a shot. What lies on a surface (marks, shadows, rings, the terrain's second layers) is left alone.
- **The trap:** the GIF holds a group's last primitives until another state comes, so they came out as if they were the display list's.

**Where:** `nr/nr_frame.cpp` (`softOf`), `nr/nr_capture.cpp` (`heldParticles`), the shader in `nr/nr_d3d.cpp`. **Setting:** `TF_SOFT_PARTICLES`.
**Commits:** `0cf8941`, edition 0.25. **Explained in** [RENDERER.md](RENDERER.md). **In the decomp:** the same, if it uses `nr_core`; the trap is gone
if it draws its particles without the GIF.

### C5. A blur when transforming 🟡
**Not in the original**: an optional addition. A mix of a fifth of a second as the robot becomes the vehicle, which in the game happens from one
frame to the next (state 13 to 8, and back through 12; the animation's phase goes through `0x2D87F0`).
**Where:** `src/screen_blur.cpp`. **Setting:** `TF_TRANSFORM_BLUR`. **Commit:** `7043b7a`.

### C6. The game's crosshair no longer shakes 🟡
Two things. The camera's turn between pictures carried the ring up to 14 of the 448 lines away; it never does now. And it jumped up to 9 lines
as it passed an edge, since the game aims from the shoulder and not from the camera; a setting eases that over a tenth of a second. The aim does
not change.
**Where:** `src/view_turn.cpp`, `src/photo_mode.cpp`, `src/crosshair_row.cpp`. **Setting:** `TF_CROSSHAIR_STEADY`. **Commit:** `0292b91`.

### C7. The small crosshair's gap and dot 🔵
`TF_CROSSHAIR_GAP` and `TF_CROSSHAIR_DOT`, in `src/small_crosshair.cpp`. **Commit:** `41be2c1`.

### C8. CRT filter 🔵
A TV by AV cable, a TV by SCART, a studio monitor and a computer monitor, with strength and curved or flat glass. Written from scratch from how a
tube works: a PAL signal of 922 samples a line, each cable's filter, the glow in the glass, the beam and the mask. Five passes; the port's own menus
are left unfiltered. The mask keeps a size the eye can see on a phone, where the window's images are enlarged (0.25), and has settings for the dots'
size and the lines.
**Where:** `nr/nr_crt.h`, `nr_crt.cpp`, `nr_crt_body.inc` (one text for OpenGL and Vulkan). **Settings:** `TF_CRT*`. **Commit:** `9e6ec12`.
**In the decomp:** a Direct3D 12 wrapper would be needed if it presents that way.

### C9. Zoom in third person 🟡
**Not in the original**: an optional addition. The right mouse button brings the camera over the robot's right shoulder, nearer and with a narrower
field, with a click in and a click out or while it is held. The game knows nothing of it: the robot walks, jumps, shoots and transforms as ever.

- **About the game:** `taThirdPersonCameraScriptThree::update` (`0x2D0B50`) works the camera out again each time: field of view at `+0x04`, its place
  at `+0x10`, the point it looks at at `+0x20`. Changed right after it, the manager's mix of cameras and the test against walls come later and hold.
- The crosshair's line starts at the pivot `0x2D1330` gives; moved by the same amount, the crosshair and the shots agree.
- The mouse turns more slowly by as much as the zoom enlarges.
- With it, the game's first person (recon mode) goes to the wheel's click, and in it the right button zooms (0.26).
- The crosshair stays on the same point going in and out (0.27). With the camera at the shoulder its line began elsewhere along the same heading and
  passed beside it, the more so the nearer it was; now the heading and the pitch turn with the camera for those 0.22 s, to keep passing through it.
- On a controller it is R3, which on foot does nothing but with the game's own "Recon on R3" (0.27, patch `1023`). The stick turns more slowly too.

**Where:** `src/camera_mode.cpp` (`thirdPersonFn`), `src/static_aim.cpp`. **Settings:** `TF_RIGHT_AIM` 2 and 3, `TF_AIM_ZOOM`. **Edition:** 0.25 to 0.27.
**In the decomp:** a few lines at the end of that function.

## D. Speed

### D1. Grass on the GPU 🟢
Vulkan grows the blades on the GPU as Direct3D 12 did already. Both now get only the triangles that give blades in view. The result is the
processor's to the bit, and there is a check for it (`TF_GRASS_GPU_CHECK`).
**Where:** `nr/nr_grassgpu.h`, `nr/nr_grass.cpp`, `nr/nr_d3d.cpp`, `nr/vulkan/nr_vulkan.cpp`. **Commit:** `41be2c1`.

### D2. Hidden things are not drawn 🟡
The game leaves out only what lies outside the view. Here the opaque scene's depth is read back from the GPU in blocks of 64x64, one to three
frames later, and what is behind it does not go on the draw lists. At the start of Antarctica, 2,165 of 2,623 draws were hidden.
**About the game:** the scene's walk is `0x20C3A0`; a list is drawn by `0x20AE60`; the first 14 are the opaque ones.
**Where:** `src/occlusion_cull.cpp`, `nr/nr_frame.cpp` (`runOcclusion`). **Setting:** `TF_OCCLUSION_CULL`. **Commit:** `cd7ae70`.

### D3. Tiny distant objects 🟡
The game's own size test (`0x213524`) with another factor. **Where:** `src/occlusion_cull.cpp`. **Setting:** `TF_SMALL_OBJECTS`.

### D4. Fewer pixels 🟢
- **Horizontal resolution** (`TF_NATIVE_SCALE_X`): fewer pixels across, every line kept.
- **Exact buffers** (`TF_EXACT_SCALE`): the size that is seen and not the next multiple of the console's. About a fifth less work.

**Where:** `nr/nr_frame.cpp`. **Commit:** `cd7ae70`.

### D5. The automatic scale and the *Low* preset 🔵
The automatic scale also counts the window's work (FSR 1, CRT), follows the horizontal resolution and is the first choice on built-in graphics. The
Graphics page begins with the preset, marks what differs and puts it back. On an AMD built-in GPU at 1280x800, *Low* went from about 13 to 8 ms a
frame.
**Where:** `src/dynamic_scale.cpp`, `src/graphics_driver.cpp`, `src/mod_menu.cpp`. **Commits:** `cd7ae70`, `309a60c`, `737d6a8`.

## E. Vulkan on phone GPUs 🟢

A phone's GPU loads and stores the picture in every pass. What costs is the passes' pixels, not the draws. [RENDERER.md](RENDERER.md) has it with
measurements.

- **E1.** After a soft particle the depth stays read-only and the pass is not cut (`TF_NATIVE_DEPTHKEEP`). `737d6a8`
- **E2.** Only the half of the buffer with the TV field in use is drawn (`TF_NATIVE_BOTHFIELDS`). `58156ee`
- **E3.** Clears are the first pass's load (`TF_VK_CLEARS`), and targets are made readable between passes. `58156ee`
- **E4.** The window waits for the screen on the CPU and not on the only queue (`TF_VK_ACQUIRE`), and takes turns with the game when the GPU is full
  (`TF_VK_TURNS`). `737d6a8`
- **E5.** The window's images are smaller than a very dense screen, and turned as the panel is mounted (`TF_WINDOW_LINES`, `TF_VK_TURN`). `58156ee`

Measured with the phone's profile on a PC, in pass pixels a frame: the first bridge went from 56 to 60 million down to 28 (E1 and the half of the
buffer), and a fight from 12.9 to 8.9 (E2, E3 and E5).

## F. Controllers, prompts and menus

### F1. Nintendo Switch buttons and keyboard keys 🔵
Two more sets of pictures, changed live by the device in use. **Where:** `nr/nr_hires.cpp`, `nr/nr_prompt_style.h`, `assets/crisp_fonts/`,
`tools/hd_textures/make_crisp_fonts.py`. **Commits:** `0292b91`, `0cf8941`.

### F2. The real pad behind Steam Input 🔵
Steam always shows a virtual Xbox pad. The file it names in `SteamVirtualGamepadInfo` says which one is real. The pictures of the Deck and of
current Xbox pads are read from the player's own Steam; they are not in the repository.
**Where:** `src/pad_look.cpp/.h`, with tests in `tests/prompt_style_tests.cpp`. **Commits:** `0292b91`, `5a11dc7`.

### F3. The F1 menu with a pad and with a finger 🔵
Left and Right change a row, the focus follows the row, the page follows the finger and the text can be larger.
**Where:** `src/mod_menu.cpp`, `src/menu_style.cpp`. **Commits:** `309a60c`, `802dc46`.

### F4. Every added menu in five languages 🔵
English, French, Spanish, German and Italian, *Quit Game* and its question too. The English text is the key, so one without a translation shows in
English. **Where:** `src/menu_text.cpp`, `src/menu_words.inc` (the table). **Commits:** `309a60c`, `5a11dc7`.

### F5. FSR explains itself 🔵
Which version runs now, which ones the card can use, and a button to turn it on. **Where:** `nr/nr_taa.cpp`, `src/mod_menu.cpp`. **Commit:** `b619bcd`.

### F6. The *making of* in the main menu 🔵
A row that is there only if the player brings that film, with a player of its own: time line, pause and jumps.
**Where:** `src/film_player.cpp`, `src/making_of.cpp`. **Commits:** `7043b7a`, `0cf8941`.

### F7. The printed manual in the main menu 🔵
The same with the manual's pages, by language. **Where:** `src/game_manual.cpp`. **Commit:** `010e548`.

### F8. The game's logo in F1 🔵
Taken from the player's disc when it is built or installed. **Where:** `src/menu_logo.cpp`. **Commit:** `cd7ae70`.

### F9. One key for each thing 🔵
The keyboard's default layout had each action on up to four keys, and the usual ones in odd places. Now Shift transforms, F acts, Q and E are the
Mini-Cons, R powerlinks, Space jumps, a left click fires. Who had changed some keeps those, and the rest go to the new ones.
**Where:** patch `1022`, `src/mod_menu.cpp` (`withNewDefaults`), `assets/crisp_fonts/keys_*.png`. **Edition:** 0.26.

## G. Modes and machines

### G1. PC and PS2 modes 🟡
Changed from F1 in the middle of a game: it saves the moment, starts in the other mode and goes on at the same place. Each mode has its own settings
and they share the saves. **What helps the decomp is the list** in `src/play_mode.cpp`: some 65 settings with the value that gives the console's
behaviour back (30 frames, 4:3, distances, trees, crosshair, camera, dead zone, sound, music). The fixes of the game's own faults stay on purpose.
**Commit:** `fc57a1a`.

### G2. Steam Deck and Steam Machine 🔵
The Deck is told by its board's name in `/sys`, which Proton shows as `Z:\sys`. It uses 1280x800 on its own screen and any monitor once docked,
without a restart. The upscaling can be left to SteamOS. The Steam Machine has a mode of its own, **never tried on a real one**.
**Where:** `src/deck.cpp`, patch `1011`, `tests/check_steam_deck.py`. **Commits:** `309a60c`, `5a11dc7`, `9e6ec12`.

### G3. The limit follows the screen 🔵
*Match the screen*, looked at every second in case it changes. **Where:** `src/screen_rate.cpp`. **Commit:** `5a11dc7`.

### G4. Improved Powerlinx 🟡
**Not in the original**: an option, off by default. It uses 15% less, gives back all the health it used up to what there was when linking, and the
player's hits do more damage while it lasts (+20%, adjustable up to 50%; never in the PS2 mode). Transforming with the link on makes the car charge: 1.5 s of turbo and three times the
ramming damage.

- **About the game:** its per-frame update is `0x34FFE0` (the player's record at `0x716FB0`: the link at `+0x2`, the health at `+0x4`, what is owed back
  at `+0xA8`). The numbers are in each Autobot's record in the MetaGame data: `SidekickDrainRate` 10 (`+0x220`), `SidekickDrainRateHurt` 3.3
  (`+0x224`), `SidekickEnergyRetentionLevel` 0.5 (`+0x22C`) and `SidekickEnergyRecoverRatePerSecond` 3 (`+0x230`).
- While it lasts the world runs at 45% and the player does not; the cost is counted in that time, so it is 4.5 in a real second. There is no damage
  multiplier: slow time is its only advantage. Three Mini-Cons of one team take 10 to 50% off the cost (the team's record, `0x717430 + 16 * team`, `+0x8`).
- **The turbo is the game's, and out of reach:** `taTransformerStateCar`'s update (`0x46F0D0`) asks for a boost (the controls' `+0x21`) while a linked
  Autobot accelerates, but the function of the link button (`0x28D0F0`) breaks the link on the way into the car. The charge shows that update the link
  for 1.5 s from the first acceleration; the link itself breaks as in the original.
- **Ramming** is a hit of kind 64 (`+0x44` of its details), 50 at the most; the light Decepticon has 50 health (the creature's `+0x28`).
- The damage is raised in `taCreatureBase::TakeDamage` (`0x2A6300`; the drop ship has its own, `0x3E29A0`) for the length of the call.

**Where:** `src/powerlinx.cpp`. **Settings:** `TF_POWERLINX`, `TF_POWERLINX_DAMAGE`. **Edition:** 0.27, the charge 0.28. **In the decomp:** three numbers, a condition
and a timer.

## H. Sound and films

- **H1. Volume up to 200%** 🔵 with a limiter that sees the peaks 2 ms ahead and does not cut them flat. `ps2_limiter.h`, patch `1018`. `0cf8941`
- **H2. An MPEG-2 decoder of its own** 🔵 for machines without FFmpeg. On the European disc's 102 films (114,104 pictures) it gives FFmpeg's to the last
  bit. `Mpeg2Decoder.cpp`, patch `1010`. `a699725`

## I. Android

If the decomp wants a phone port, nearly all of this holds: the Vulkan renderer is shared. It needs Android 13 and a GPU with the features in
[android/README.md](../android/README.md). **Tried on one phone** (Adreno 829); most Mali GPUs lack something.

- **I1. The app** 🔵: SDL3, no Gradle, with `android/build_apk.py`. The window is made again when the app leaves the screen or the phone is folded.
  Patch `1009`. `4482c57`, `a699725`
- **I2. Touch controls** 🔵 with the PS2 pad's buttons; they go away when a pad is connected. `TouchControls.java`, `TouchJoystick.java`. `737d6a8`
- **I3. Keyboard and mouse** 🔵 as on the PC. The movement goes straight to SDL so that none is lost. Since 0.24 it also works in the PS2 mode and in the
  game's menus, confirmed on the phone. `Desk.java`, patches `1020` and `1021`. `4fd24fa`
- **I4. Heat** 🔵: it looks at the thermal headroom and draws smaller before the phone slows down. `src/phone.cpp`, `src/dynamic_scale.cpp`. `58156ee`
- **I5. Films inside a level**, drawn by the window. `src/hd_movies.cpp`. `802dc46`
- **I6. The log** can be shared after a crash. `StartActivity.java`. `175ad70`
- **I7. The icon** is made with filters over screenshots of the fork owner's original copy. The character is its owners': I would think twice before
  taking it to another project. `29aaf4d`

## J. Installing and downloads

- **J1. The program and the game apart** ⚪: the program is published with nothing of the game, and the game's code is translated and compiled on each
  device from the disc, with a compiler that comes with it. It answers recompiled code not being publishable. `game_module/`, `src/game_module.cpp`,
  patch `1019`. `9d9983c`, `b14b9c7`
- **J2. One setup screen** 🔵 that looks like the game's menu, for PC, Deck and Android. It checks the disc (release, region, whole, unchanged), goes on
  after a cut, and finds the image, the film and the manual lying near, inside a `.zip` too without unpacking it. `src/setup_*.cpp`. `f352ea1`, `b51ea77`,
  `544678d`
- **J3. Pictures and letters taken from the disc** 🔵 on the device itself, without Python. `src/disc_art.cpp`. `544678d`
- **J4. One file for Windows** 🔵 `installer/one_file/`, and an icon that installs everything on the Deck and adds it to Steam, `installer/deck/`. `0d96ce1`
- **J5. It updates itself** 🔵: it says so in the menu, downloads the version from GitHub, checks it and puts it over. `src/updates.cpp`,
  `src/setup_place.cpp`. `7b6cefe`
- **J6. Uninstalling from the game** 🔵 with the saves kept or not. `src/setup_work.cpp`. `d35ac84`
- **J7. GitHub builds and publishes it all** 🔵 when a tag is pushed. `.github/workflows/`. `0d96ce1`

**In the decomp:** if the whole program can be passed on, J1 is not needed. J2 to J6 still hold, since the data comes from the disc all the same.

## K. Tools and test aids 🔵

- `tools/film_to_pss/`: turns an MP4 into the game's film format (an MPEG-2 encoder of its own, black bars taken out). `010e548`
- `tools/manual_pages/`: a PDF or photographs into pages. `010e548`
- `tools/hd_textures/make_font_overlays.py` and the new options of `make_crisp_fonts.py`.
- Variables to test without touching anything: `TF_PHONE`, `TF_DECK`, `TF_D3D_ADAPTER`, `PS2X_TEST_PAD`, `PS2X_TEST_MOUSE`, `TF_SETTING_AT`,
  `TF_PICTURE_LOG` (every picture of the window, small, to find a thing gone for a moment), `TF_VK_PASS_TRACE`, `TF_NATIVE_UNKNOWN_LOG`.

## L. PS Vita ⚪

An experiment: the recompiled code, brought from 59 to 28 MB for that processor, gets to the HQ in an emulator at one picture a second. **It has never
run on a console.** With the decomp this road would be another: with no PS2 processor to imitate, the Vita would be a good deal more likely. What could
be used is `vita/vita_main.cpp` (start, folders, memory). `a03001f`, `010e548`

## The engine's patches (PS2Recomp)

Most make sense with the recompilation alone. The ones that matter elsewhere are marked.

| Patch | What for | In the decomp |
|---|---|---|
| `1009` | Android with SDL3 | 🔵 If there is an Android port |
| `1010` | An MPEG-2 decoder of its own | 🔵 |
| `1011` | A handheld's screen and pad | 🔵 |
| `1012` | The presenter's texture, for the CRT filter | ⚪ |
| `1013` | 32 MB of RAM and the PS Vita | ⚪ |
| `1014` | The films' sound tracks (A1) | 🟢 |
| `1015` | The disc's folders on the Vita | ⚪ |
| `1016` | Fields of 50 a second (B2) | 🟡 |
| `1017` | Save states when files are added | ⚪ |
| `1018` | Volume and limiter (H1) | 🔵 |
| `1019` | The recompiled code's headers (J1) | ⚪ |
| `1020`, `1021` | Finger, mouse and keyboard on a phone (I3) | 🔵 |
| `1022` | The keys' layout (F9) | 🔵 |
| `1023` | A controller button the port answers (C9) | 🔵 |

## Before proposing it to the authors

- **One topic a proposal.** Their [contributing guide](CONTRIBUTING.md) asks for it, with before and after pictures. Many commits here mix several
  topics: they would have to be split.
- **A1 to A7 and the effects serve the recomp too**, which stays available. They could be proposed now, without waiting for the decomp.
- **Made with an AI's help** (Claude), directed and tried by the fork's owner. It is best said, and asked whether they take it.
- **Licence:** GPL-3.0, the same as the original's. If the decomp had another one, it would have to be talked over.
- **What to ask them:** whether the decomp uses `nr_core` as it is, whether it will have Vulkan, whether it takes the European disc, and whether they
  prefer code or the explanation.
- **Still to be tried:** the American disc with all of this, native Linux, the Steam Machine and more phones.
