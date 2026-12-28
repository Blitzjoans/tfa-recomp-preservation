# The setup screen's pictures

The first start shows a screen of its own (`transformers/src/setup_screen.h`): the player gives it the disc's image there, and
can add the making of and the printed manual to the game's main menu. It looks like that menu, with its letters, its picture
of Optimus Prime and the levels' films blurred behind him, and none of that can be in this repository: it is the game's.

`make_setup_screen.py` makes them from your own disc's files into a folder that stays with your build:

```
.\tools\film_to_pss\build.ps1
python tools\setup_screen\make_setup_screen.py --game game --out setup_screen --film-tool out\film_to_pss\film_to_pss.exe --prompts hd_textures\crisp_fonts
```

- `setup_screen\` goes beside `settings.example.ini` (the program's current folder). `android/build_apk.py` packs it in the APK.
- Without `--film-tool` the background stays still; without `--prompts` the buttons are named with words; without the folder the
  screen is plain and does the same.
- The files are the game's: `.gitignore` leaves them out, and a program that carries them is for whoever owns the disc.
