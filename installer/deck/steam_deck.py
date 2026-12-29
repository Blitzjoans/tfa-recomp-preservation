#!/usr/bin/env python3
"""Transformers Armada on a Steam Deck (or another Linux PC with Steam): puts the program in place and in the Steam library, with windows.

    steam_deck.py --from <address of Transformers-Armada-setup.exe> [--to <folder>]    downloads it, unpacks it, adds it to Steam
    steam_deck.py --here                                                                this folder has the program: only added to Steam

What a player opens is the .desktop file of the release (Transformers-Armada-Steam-Deck.desktop), that fetches this and runs it. The game
runs through Proton: the first time it is opened from Steam it shows its own setup screen, that finds the disc's image by itself. Steam
reads its list of non-Steam games when it starts and writes it when it closes, so it has to be closed for a moment: the player is asked
first. Both of Steam's files are kept as they were beside them (.tfa-backup), and nothing is written when anything about them is in doubt.
Python 3.8+, standard library; the windows are zenity's or kdialog's (SteamOS has them), or the terminal.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import urllib.request
import zlib
from pathlib import Path

NAME = "Transformers Armada"
EXE = NAME + ".exe"
PROTON = "proton_experimental"  # (Steam's own name for it: it downloads it when the game is first opened, if it is not there)
KEEP = {"game", "runs", "logs", "Saves", "states", "shader cache", "hd_textures"}

WORDS = {
    "ask": {
        "en": "{0} will be downloaded (about {1} MB) into\n{2}\nand added to your Steam library.\n\nGo on?",
        "fr": "{0} va être téléchargé (environ {1} Mo) dans\n{2}\net ajouté à votre bibliothèque Steam.\n\nContinuer ?",
        "es": "Se va a descargar {0} (unos {1} MB) en\n{2}\ny a añadir a tu biblioteca de Steam.\n\n¿Seguimos?",
        "de": "{0} wird heruntergeladen (etwa {1} MB) nach\n{2}\nund deiner Steam-Bibliothek hinzugefügt.\n\nWeiter?",
        "it": "{0} verrà scaricato (circa {1} MB) in\n{2}\ne aggiunto alla tua libreria di Steam.\n\nContinuare?"},
    "downloading": {"en": "Downloading...", "fr": "Téléchargement...", "es": "Descargando...", "de": "Wird heruntergeladen...", "it": "Download in corso..."},
    "unpacking": {"en": "Unpacking...", "fr": "Extraction...", "es": "Desempaquetando...", "de": "Wird entpackt...", "it": "Estrazione..."},
    "close_steam": {
        "en": "Steam is open. To add the game, Steam has to be closed for a moment: I close it, add {0} and open it again.\n\nDo it now?",
        "fr": "Steam est ouvert. Pour ajouter le jeu, il faut le fermer un instant : je le ferme, j'ajoute {0} et je le rouvre.\n\nLe faire maintenant ?",
        "es": "Steam está abierto. Para añadir el juego hay que cerrarlo un momento: lo cierro, añado {0} y lo vuelvo a abrir.\n\n¿Lo hago ahora?",
        "de": "Steam ist geöffnet. Um das Spiel hinzuzufügen, muss es kurz geschlossen werden: Ich schließe es, füge {0} hinzu und öffne es wieder.\n\nJetzt tun?",
        "it": "Steam è aperto. Per aggiungere il gioco va chiuso un momento: lo chiudo, aggiungo {0} e lo riapro.\n\nLo faccio ora?"},
    "adding": {"en": "Adding it to Steam...", "fr": "Ajout à Steam...", "es": "Añadiéndolo a Steam...", "de": "Wird zu Steam hinzugefügt...", "it": "Aggiunta a Steam..."},
    "done": {
        "en": "Done. {0} is in your Steam library (Non-Steam games).\n\nLeave the disc's image (.iso) in Downloads and open the game from Steam, on the desktop or in Gaming Mode: the first time it installs itself. Steam may download Proton first.",
        "fr": "C'est fait. {0} est dans votre bibliothèque Steam (jeux non-Steam).\n\nLaissez l'image du disque (.iso) dans Téléchargements et ouvrez le jeu depuis Steam, sur le bureau ou en mode Jeu : la première fois, il s'installe tout seul. Steam téléchargera peut-être d'abord Proton.",
        "es": "Listo. {0} está en tu biblioteca de Steam (juegos ajenos a Steam).\n\nDeja la imagen del disco (.iso) en Descargas y abre el juego desde Steam, en el escritorio o en el modo Juego: la primera vez se instala solo. Puede que Steam descargue antes Proton.",
        "de": "Fertig. {0} ist in deiner Steam-Bibliothek (Steam-fremde Spiele).\n\nLege das Disc-Image (.iso) in Downloads und öffne das Spiel über Steam, auf dem Desktop oder im Spielmodus: Beim ersten Mal installiert es sich selbst. Vielleicht lädt Steam vorher Proton herunter.",
        "it": "Fatto. {0} è nella tua libreria di Steam (giochi non di Steam).\n\nLascia l'immagine del disco (.iso) in Download e apri il gioco da Steam, sul desktop o in modalità Gioco: la prima volta si installa da solo. Steam potrebbe prima scaricare Proton."},
    "already": {
        "en": "{0} is up to date and in your Steam library already.", "fr": "{0} est à jour et déjà dans votre bibliothèque Steam.",
        "es": "{0} está al día y ya estaba en tu biblioteca de Steam.", "de": "{0} ist aktuell und schon in deiner Steam-Bibliothek.", "it": "{0} è aggiornato e già nella tua libreria di Steam."},
    "by_hand": {
        "en": "The program is in\n{0}\nbut it could not be added to Steam ({1}).\n\nBy hand: in Steam, Games > Add a Non-Steam Game > Browse, pick \"{2}\", and in its Properties > Compatibility force Proton Experimental.",
        "fr": "Le programme est dans\n{0}\nmais n'a pas pu être ajouté à Steam ({1}).\n\nÀ la main : dans Steam, Jeux > Ajouter un jeu non-Steam > Parcourir, choisissez « {2} », puis dans Propriétés > Compatibilité forcez Proton Experimental.",
        "es": "El programa está en\n{0}\npero no se ha podido añadir a Steam ({1}).\n\nA mano: en Steam, Juegos > Añadir un juego ajeno a Steam > Explorar, elige «{2}», y en sus Propiedades > Compatibilidad fuerza Proton Experimental.",
        "de": "Das Programm liegt in\n{0}\nkonnte aber nicht zu Steam hinzugefügt werden ({1}).\n\nVon Hand: in Steam Spiele > Steam-fremdes Spiel hinzufügen > Durchsuchen, \"{2}\" wählen und unter Eigenschaften > Kompatibilität Proton Experimental erzwingen.",
        "it": "Il programma è in\n{0}\nma non è stato possibile aggiungerlo a Steam ({1}).\n\nA mano: in Steam, Giochi > Aggiungi un gioco non di Steam > Sfoglia, scegli \"{2}\", poi in Proprietà > Compatibilità forza Proton Experimental."},
    "failed": {"en": "It could not be done: {0}", "fr": "Impossible : {0}", "es": "No se ha podido: {0}", "de": "Es hat nicht geklappt: {0}", "it": "Impossibile: {0}"},
    "damaged": {"en": "the download is incomplete, try again", "fr": "le téléchargement est incomplet, réessayez", "es": "la descarga está incompleta, inténtalo otra vez",
                "de": "der Download ist unvollständig, versuche es erneut", "it": "il download è incompleto, riprova"},
    "room": {"en": "there is not enough room", "fr": "il n'y a pas assez de place", "es": "no hay sitio suficiente", "de": "es ist nicht genug Platz", "it": "non c'è abbastanza spazio"},
    "no_steam": {"en": "Steam is not on this device", "fr": "Steam n'est pas sur cet appareil", "es": "Steam no está en este aparato", "de": "Steam ist nicht auf diesem Gerät", "it": "Steam non è su questo dispositivo"},
    "stays_open": {"en": "Steam did not close", "fr": "Steam ne s'est pas fermé", "es": "Steam no se ha cerrado", "de": "Steam wurde nicht geschlossen", "it": "Steam non si è chiuso"},
    "not_asked": {"en": "you chose to do it yourself", "fr": "vous avez choisi de le faire vous-même", "es": "has preferido hacerlo tú", "de": "du wolltest es selbst tun", "it": "hai scelto di farlo tu"},
    "account": {"en": "it is not clear which Steam account is yours", "fr": "le compte Steam à utiliser n'est pas clair", "es": "no está claro cuál es tu cuenta de Steam",
                "de": "es ist unklar, welches Steam-Konto deines ist", "it": "non è chiaro quale sia il tuo account Steam"},
    "unknown": {"en": "Steam's list is not in a form this program knows", "fr": "la liste de Steam a un format inconnu", "es": "la lista de Steam no tiene un formato conocido",
                "de": "Steams Liste hat ein unbekanntes Format", "it": "la lista di Steam ha un formato sconosciuto"},
}


def t(key, *values):
    lang = (os.environ.get("LC_ALL") or os.environ.get("LC_MESSAGES") or os.environ.get("LANG") or "en")[:2].lower()
    return WORDS[key].get(lang, WORDS[key]["en"]).format(*values)


class Problem(Exception):
    pass


class Stopped(Exception):
    pass


# ---- windows ----

class Windows:
    def __init__(self):
        shown = os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")
        self.tool = next((x for x in ("zenity", "kdialog") if shown and shutil.which(x)), None)
        self.bar = None

    def _run(self, *args):
        return subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode

    def ask(self, text):
        if self.tool == "zenity":
            return self._run("zenity", "--question", "--no-markup", f"--title={NAME}", "--width=460", f"--text={text}") == 0
        if self.tool == "kdialog":
            return self._run("kdialog", "--title", NAME, "--yesno", text) == 0
        print(f"\n{text} [y/N] ", end="", flush=True)
        return sys.stdin.readline().strip().lower()[:1] in ("y", "s", "o", "j")

    def say(self, text, wrong=False):
        self.close()
        if self.tool == "zenity":
            self._run("zenity", "--error" if wrong else "--info", "--no-markup", f"--title={NAME}", "--width=460", f"--text={text}")
        elif self.tool == "kdialog":
            self._run("kdialog", "--title", NAME, "--error" if wrong else "--msgbox", text)
        else:
            print(f"\n{text}")

    def progress(self, text, share):
        """share: 0 to 1. Raises Stopped when the player closed the window."""
        if self.tool != "zenity":
            print(f"\r{text} {int(share * 100)} %   ", end="", flush=True)
            return
        if self.bar is None:
            self.bar = subprocess.Popen(["zenity", "--progress", f"--title={NAME}", "--width=460", "--percentage=0", f"--text={text}"], stdin=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        try:
            self.bar.stdin.write(f"{min(99, int(share * 100))}\n# {text}\n")
            self.bar.stdin.flush()
        except (BrokenPipeError, OSError):
            self.bar = None
            raise Stopped() from None

    def close(self):
        if self.bar is not None:
            bar, self.bar = self.bar, None
            try:
                bar.stdin.close()
            except OSError:
                pass
            bar.terminate()
            bar.wait()


# ---- the program: out of the file for Windows PCs (installer/one_file/pack.py) ----

def download(address, to, show):
    request = urllib.request.Request(address, headers={"User-Agent": "transformers-armada-setup"})
    with urllib.request.urlopen(request, timeout=60) as source, open(to, "wb") as out:
        total = int(source.headers.get("Content-Length") or 0)
        done = last = 0
        while True:
            block = source.read(1 << 18)
            if not block:
                break
            out.write(block)
            done += len(block)
            if time.monotonic() - last > 0.2 or done == total:
                last = time.monotonic()
                show(done / total if total else 0.0)
    if total and done != total:
        raise Problem(t("damaged"))


def unpack(file, folder, show):
    """Every file of the package into the folder, the player's own left as they are; the program itself last."""
    with open(file, "rb") as f:
        size = f.seek(0, 2)
        f.seek(max(0, size - 65536 - 32))
        end = f.read()
        at = end.rfind(b"TFAPACK1")
        if at < 0 or len(end) < at + 32:
            raise Problem(t("damaged"))
        _, packed, whole, crc, count = struct.unpack("<8sQQII", end[at:at + 32])
        start = size - len(end) + at - packed
        if start < 0:
            raise Problem(t("damaged"))
        folder.mkdir(parents=True, exist_ok=True)
        if shutil.disk_usage(folder).free < whole + (200 << 20):
            raise Problem(t("room"))
        for old in ("maker", "setup_screen", "deck"):
            shutil.rmtree(folder / old, ignore_errors=True)
        f.seek(start)
        engine, buffer, seen, done, files = zlib.decompressobj(-15), bytearray(), 0, 0, 0
        out, left, parts = None, 0, []
        while True:
            block = f.read(min(1 << 18, packed - seen))
            seen += len(block)
            data = engine.decompress(block) if block else engine.flush()
            show(seen / packed)
            buffer += data
            check = zlib.crc32(data, 0 if done == 0 else check)
            done += len(data)
            while True:
                if out is None:
                    if len(buffer) < 12:
                        break
                    length, left = struct.unpack("<IQ", buffer[:12])
                    if length > 400:
                        raise Problem(t("damaged"))
                    if len(buffer) < 12 + length:
                        break
                    name = Path(buffer[12:12 + length].decode())
                    if name.is_absolute() or ".." in name.parts or name.parts[0] in KEEP:
                        raise Problem(t("damaged"))
                    del buffer[:12 + length]
                    (folder / name).parent.mkdir(parents=True, exist_ok=True)
                    part = folder / name.with_name(name.name + ".part")
                    out = open(part, "wb")
                    parts.append((part, folder / name))
                    files += 1
                take = min(left, len(buffer))
                out.write(buffer[:take])
                del buffer[:take]
                left -= take
                if left:
                    break
                out.close()
                out = None
            if not block:
                break
        if out is not None or buffer or done != whole or check != crc or files != count:
            raise Problem(t("damaged"))
        for part, final in sorted(parts, key=lambda p: p[1].name == EXE):
            os.replace(part, final)


# ---- Steam ----

def steam_folder():
    home = Path.home()
    for p in (home / ".steam/steam", home / ".local/share/Steam", home / ".var/app/com.valvesoftware.Steam/.local/share/Steam"):
        if (p / "userdata").is_dir() or (p / "config").is_dir():
            return p.resolve()
    return None


def steam_running():
    for p in Path("/proc").iterdir():
        if p.name.isdigit():
            try:
                if (p / "comm").read_text().strip() == "steam":
                    return True
            except OSError:
                pass
    return False


def steam_command(steam):
    if "/.var/app/com.valvesoftware.Steam/" in str(steam):
        return ["flatpak", "run", "com.valvesoftware.Steam"]
    return ["steam"]


BASE = 76561197960265728  # (an account's folder is its number less this)


def account_folder(steam):
    """userdata/<id>/config of the account that signed in last; Problem when that is not certain."""
    ids = []
    try:
        text = (steam / "config" / "loginusers.vdf").read_text(encoding="utf-8", errors="replace")
        ids = [int(i) - BASE for i, body in re.findall(r'"(\d{17})"\s*\{([^{}]*)\}', text) if re.search(r'"MostRecent"\s*"1"', body, re.I)]
    except OSError:
        pass
    folders = [p for p in (steam / "userdata").glob("*") if p.name.isdigit() and p.name != "0"] if (steam / "userdata").is_dir() else []
    if len(ids) == 1:
        return steam / "userdata" / str(ids[0]) / "config"
    if not ids and len(folders) == 1:
        return folders[0] / "config"
    raise Problem(t("account"))


def read_map(b, at):
    """Steam's binary form: a list of (kind, key, value), and where it ends."""
    out = []
    while True:
        kind = b[at]
        at += 1
        if kind == 8:
            return out, at
        end = b.index(0, at)
        key, at = bytes(b[at:end]), end + 1
        if kind == 0:
            value, at = read_map(b, at)
        elif kind == 1:
            end = b.index(0, at)
            value, at = bytes(b[at:end]), end + 1
        elif kind in (2, 3):
            value, at = b[at:at + 4], at + 4
        elif kind == 7:
            value, at = b[at:at + 8], at + 8
        else:
            raise ValueError("a kind of value not known")
        out.append((kind, key, value))


def write_map(items):
    out = bytearray()
    for kind, key, value in items:
        out += bytes([kind]) + key + b"\0"
        out += write_map(value) if kind == 0 else value + b"\0" if kind == 1 else value
    return bytes(out) + b"\x08"


def app_id(program, name):
    return zlib.crc32((program + name).encode()) | 0x80000000


def with_shortcut(old, exe, icon):
    """The list of non-Steam games with this one in it (its number, the new bytes; None: it was there already)."""
    top = read_map(old, 0)
    if top[1] != len(old) or write_map(top[0]) != old:
        raise ValueError("not a list this program knows")
    top = top[0]
    games = next((v for k, key, v in top if k == 0 and key.lower() == b"shortcuts"), None)
    if games is None:
        raise ValueError("not a list this program knows")
    for _, _, game in games:
        fields = {key.lower(): value for _, key, value in game}
        if fields.get(b"exe", b"").decode(errors="replace").strip('"') == str(exe):
            return struct.unpack("<I", fields[b"appid"])[0] if b"appid" in fields else app_id(f'"{exe}"', NAME), None
    quoted = f'"{exe}"'
    number = app_id(quoted, NAME)

    def text(key, value):
        return 1, key.encode(), value.encode()

    def whole(key, value):
        return 2, key.encode(), struct.pack("<I", value)

    entry = [whole("appid", number), text("AppName", NAME), text("Exe", quoted), text("StartDir", f'"{exe.parent}/"'), text("icon", str(icon)), text("ShortcutPath", ""),
             text("LaunchOptions", ""), whole("IsHidden", 0), whole("AllowDesktopConfig", 1), whole("AllowOverlay", 1), whole("OpenVR", 0), whole("Devkit", 0),
             text("DevkitGameID", ""), whole("DevkitOverrideAppID", 0), whole("LastPlayTime", 0), text("FlatpakAppID", ""), (0, b"tags", [])]
    last = max([int(key) for _, key, _ in games if key.isdigit()] or [-1])
    games.append((0, str(last + 1).encode(), entry))
    return number, write_map(top)


def with_proton(text, number):
    """config.vdf with this game run by Proton (its text form: "key" "value" and "key" { ... }). None: it says one already."""
    tokens = re.compile(r'"((?:\\.|[^"\\])*)"|([{}])|//[^\n]*', re.S)
    open_, key, place, end, at = [], None, None, None, 0
    want = ["installconfigstore", "software", "valve", "steam"]
    for m in tokens.finditer(text):
        if text[at:m.start()].strip():
            break
        at = m.end()
        if m.group(2) == "{":
            if key is None:
                raise ValueError("not settings this program knows")
            open_.append(key.lower())
            if open_ == want:
                place = m.end()
            if open_ == want + ["compattoolmapping"]:
                place, end = m.end(), True
            if open_ == want + ["compattoolmapping", str(number)]:
                return None
            key = None
        elif m.group(2) == "}":
            if key is not None or not open_:
                raise ValueError("not settings this program knows")
            open_.pop()
        elif m.group(1) is not None:
            key = m.group(1) if key is None else None
    if open_ or place is None or text[at:].strip().strip("\0"): # (something in it that is not understood: left alone)
        raise ValueError("not settings this program knows")
    tabs = "\t" * 5
    entry = f'\n{tabs}"{number}"\n{tabs}{{\n{tabs}\t"name"\t\t"{PROTON}"\n{tabs}\t"config"\t\t""\n{tabs}\t"priority"\t\t"250"\n{tabs}}}'
    if not end:
        tabs = "\t" * 4
        entry = f'\n{tabs}"CompatToolMapping"\n{tabs}{{{entry}\n{tabs}}}'
    return text[:place] + entry + text[place:]


def replace(file, new):
    """A file of Steam's changed: what it was kept beside it, the new one whole or not at all."""
    if file.exists():
        shutil.copy2(file, file.with_name(file.name + ".tfa-backup"))
    part = file.with_name(file.name + ".tfa-new")
    part.write_bytes(new)
    if file.exists():
        shutil.copymode(file, part)
    if steam_running():
        part.unlink()
        raise Problem(t("stays_open"))
    os.replace(part, file)


def changes(steam, exe):
    """What has to be written for the game to be in Steam: [(file, new bytes)]."""
    folder = account_folder(steam)
    games, settings = folder / "shortcuts.vdf", steam / "config" / "config.vdf"
    try:
        old = games.read_bytes() if games.exists() else write_map([(0, b"shortcuts", [])])
        number, new = with_shortcut(old, exe, exe.parent / "game" / "ART" / "icon.png")
        out = [(games, new)] if new else []
        if settings.exists():
            text = settings.read_bytes().decode("utf-8")
            if (more := with_proton(text, number)) is not None:
                out.append((settings, more.encode("utf-8")))
        return out
    except (ValueError, IndexError, KeyError, UnicodeDecodeError):
        raise Problem(t("unknown")) from None


def add_to_steam(exe, windows):
    """True: added; False: it was there already."""
    steam = steam_folder()
    if not steam:
        raise Problem(t("no_steam"))
    if not changes(steam, exe):
        return False
    was_open = steam_running()
    if was_open:
        windows.close()
        if not windows.ask(t("close_steam", NAME)):
            raise Problem(t("not_asked"))
        subprocess.run(steam_command(steam) + ["-shutdown"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for i in range(120):
            if not steam_running():
                break
            windows.progress(t("adding"), i / 120)
            time.sleep(0.5)
        else:
            raise Problem(t("stays_open"))
        time.sleep(1.0)  # (its last files written)
    try:
        for file, new in changes(steam, exe):  # (as Steam left them)
            file.parent.mkdir(parents=True, exist_ok=True)
            replace(file, new)
    finally:
        if was_open:
            subprocess.Popen(steam_command(steam), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--from", dest="address")
    ap.add_argument("--to", type=Path, default=Path.home() / "Games" / NAME)
    ap.add_argument("--here", action="store_true")
    args = ap.parse_args()
    windows = Windows()
    folder = Path(__file__).resolve().parent if args.here else args.to.expanduser().absolute()
    try:
        if not args.here:
            if not args.address:
                ap.error("--from or --here")
            if not windows.ask(t("ask", NAME, 130, folder)):
                return 1
            folder.mkdir(parents=True, exist_ok=True)
            file = folder / "download.part"
            try:
                windows.progress(t("downloading"), 0.0)
                download(args.address, file, lambda share: windows.progress(t("downloading"), share))
                unpack(file, folder, lambda share: windows.progress(t("unpacking"), share))
            finally:
                if file.exists():
                    file.unlink()
        exe = folder / EXE
        try:
            added = add_to_steam(exe, windows)
        except Problem as why:
            windows.say(t("by_hand", folder, why, EXE), wrong=True)
            return 2
        windows.say(t("done" if added else "already", NAME))
        return 0
    except Stopped:
        return 1
    except (Problem, OSError, zlib.error) as why:
        windows.say(t("failed", why), wrong=True)
        return 2
    finally:
        windows.close()


if __name__ == "__main__":
    sys.exit(main())
