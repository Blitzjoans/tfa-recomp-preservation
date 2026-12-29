#!/usr/bin/env python3
"""installer/deck/steam_deck.py and installer/one_file/pack.py without a Steam Deck: a made-up package packed and unpacked, and a made-up
Steam folder that gets the game. Runs on any system with Python 3.8+.
    python tests/check_steam_deck.py [a real shortcuts.vdf] [a real config.vdf]
"""
import importlib.util
import os
import struct
import subprocess
import sys
import tempfile
import urllib.parse
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("steam_deck", ROOT / "installer" / "deck" / "steam_deck.py")
deck = importlib.util.module_from_spec(spec)
spec.loader.exec_module(deck)

CONFIG = '''"InstallConfigStore"
{
\t"Software"
\t{
\t\t"Valve"
\t\t{
\t\t\t"Steam"
\t\t\t{
\t\t\t\t"AutoUpdateWindowEnabled"\t\t"0"
\t\t\t\t"path \\"with\\" quotes"\t\t"C:\\\\x"
%s\t\t\t}
\t\t}
\t}
}
'''
MAPPING = '\t\t\t\t"CompatToolMapping"\n\t\t\t\t{\n\t\t\t\t\t"123"\n\t\t\t\t\t{\n\t\t\t\t\t\t"name"\t\t"proton_9"\n\t\t\t\t\t}\n\t\t\t\t}\n'


def main():
    os.environ["LANG"] = "en_US.UTF-8"
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        # the package, there and back
        package = d / "package"
        files = {"Transformers Armada.exe": os.urandom(300000), "maker/clang.exe": b"abc" * 200000, "maker/support/empty.h": b"", "setup_screen/ñ.txt": b"x"}
        for name, data in files.items():
            (package / name).parent.mkdir(parents=True, exist_ok=True)
            (package / name).write_bytes(data)
        (d / "one.exe").write_bytes(b"MZ" + bytes(5000))
        subprocess.run([sys.executable, ROOT / "installer" / "one_file" / "pack.py", d / "one.exe", package, d / "setup.exe"], check=True)
        to = d / "deck home" / "Transformers Armada"
        (to / "maker").mkdir(parents=True)
        (to / "maker" / "old.h").write_bytes(b"old")
        (to / "settings.ini").write_bytes(b"mine")
        deck.unpack(d / "setup.exe", to, lambda share: None)
        assert {p.relative_to(to).as_posix(): p.read_bytes() for p in to.rglob("*") if p.is_file()} == {**files, "settings.ini": b"mine"}
        broken = bytearray((d / "setup.exe").read_bytes())
        broken[len(broken) // 2] ^= 255
        (d / "broken.exe").write_bytes(broken)
        try:
            deck.unpack(d / "broken.exe", d / "other", lambda share: None)
        except (deck.Problem, deck.zlib.error, OSError):
            pass
        else:
            raise AssertionError("a damaged file was taken")
        assert not (d / "other" / deck.EXE).exists()

        # Steam: one account, no list yet, no Proton chosen for anything
        exe = to / deck.EXE
        steam = d / "steam"
        account = steam / "userdata" / "42" / "config"
        account.mkdir(parents=True)
        (steam / "config").mkdir()
        (steam / "userdata" / "0").mkdir()
        for mapping in ("", MAPPING):
            (steam / "config" / "config.vdf").write_text(CONFIG % mapping, encoding="utf-8", newline="\n")
            new = dict(deck.changes(steam, exe))
            assert set(new) == {account / "shortcuts.vdf", steam / "config" / "config.vdf"}
            games = deck.read_map(new[account / "shortcuts.vdf"], 0)[0][0][2]
            assert len(games) == 1
            fields = {key: value for _, key, value in games[0][2]}
            assert fields[b"Exe"].decode() == f'"{exe}"'
            number = struct.unpack("<I", fields[b"appid"])[0]
            text = new[steam / "config" / "config.vdf"].decode()
            assert text.count(f'"{number}"') == 1 and text.count("CompatToolMapping") == 1 and text.count("{") == text.count("}") and ("proton_9" in text) == bool(mapping)
            assert text.replace(text[text.index(f'"{number}"'):text.index("}", text.index(f'"{number}"')) + 1], "").count('"') == (CONFIG % mapping).count('"') + (0 if mapping else 2)
            assert deck.with_proton(text, number) is None
        # something in the settings that is not understood: nothing is changed
        for bad in (CONFIG % "\t\t\t\tloose\n", (CONFIG % "")[:-3], (CONFIG % "") + "}\n", "", CONFIG % '\t\t\t\t{\n\t\t\t\t}\n'):
            try:
                deck.with_proton(bad, 1)
            except ValueError:
                continue
            raise AssertionError(bad)
        # written, and then there is nothing left to do
        deck.steam_running = lambda: False
        for file, data in new.items():
            deck.replace(file, data)
        assert deck.changes(steam, exe) == []
        assert (steam / "config" / "config.vdf.tfa-backup").exists() and not list(steam.rglob("*.tfa-new"))
        # another game in the list stays, after its number
        (account / "shortcuts.vdf").write_bytes(deck.write_map([(0, b"shortcuts", [(0, b"4", [(1, b"AppName", b"Other"), (1, b"Exe", b'"/opt/other"')])])]))
        games = deck.read_map(dict(deck.changes(steam, exe))[account / "shortcuts.vdf"], 0)[0][0][2]
        assert [key for _, key, _ in games] == [b"4", b"5"] and games[0][2][0][2] == b"Other"
        # in doubt: nothing
        (steam / "userdata" / "43" / "config").mkdir(parents=True)
        for case in ("two accounts", "a list not known"):
            if case != "two accounts":
                (steam / "config" / "loginusers.vdf").write_text('"users"\n{\n\t"%d"\n\t{\n\t\t"MostRecent"\t\t"1"\n\t}\n\t"%d"\n\t{\n\t\t"MostRecent"\t\t"0"\n\t}\n}\n' % (deck.BASE + 42, deck.BASE + 43))
                (account / "shortcuts.vdf").write_bytes(b"\x00shortcuts\x00\x09bad\x00")
            try:
                deck.changes(steam, exe)
            except deck.Problem:
                continue
            raise AssertionError(case)
        # the two icons: a command in the shape freedesktop.org asks for (between two ", with no $, ` or \ in it), and the one that runs here
        for name in ("Transformers-Armada-Steam-Deck.desktop.in", "Add to Steam.desktop"):
            line = next(s for s in (ROOT / "installer" / "deck" / name).read_text(encoding="utf-8").splitlines() if s.startswith("Exec="))
            assert not set("$`\\") & set(line) and line.count('"') == 2, name
            if "python3 -c" in line:
                here = d / "a folder ñ"
                here.mkdir()
                (here / "steam_deck.py").write_text("import pathlib, sys\npathlib.Path(__file__).with_name('ran').write_text(sys.argv[1])\n", encoding="utf-8")
                subprocess.run([sys.executable, "-c", line.split('"')[1], "file://" + urllib.parse.quote((here / name).as_posix(), safe="/:")], check=True)
                assert (here / "ran").read_text() == "--here"
        # every text in every language, with the same blanks
        for key, texts in deck.WORDS.items():
            assert set(texts) == {"en", "fr", "es", "de", "it"}, key
            assert len({tuple(sorted(set(deck.re.findall(r"\{\d\}", v)))) for v in texts.values()}) == 1, key
    for real in sys.argv[1:]:
        data = Path(real).read_bytes()
        if real.endswith("shortcuts.vdf"):
            top, end = deck.read_map(data, 0)
            assert end == len(data) and deck.write_map(top) == data
        else:
            more = deck.with_proton(data.decode("utf-8"), 4000000001)
            assert more and len(more) - len(data.decode("utf-8")) < 400
        print(f"{Path(real).name}: read and written back the same")
    print("check_steam_deck: good")


if __name__ == "__main__":
    main()
