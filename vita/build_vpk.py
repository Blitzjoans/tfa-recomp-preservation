"""The PS Vita build: the game's code made lean, the program with VitaSDK's GCC, then the VPK.

    python vita/build_vpk.py [--tools FOLDER] [--work FOLDER] [--configure] [--target NAME] [--keep-going] [--jobs N]
                             [--only-vpk]

FOLDER of --tools (default: ../herramientas/vita beside the repository, or TF_VITA_TOOLS) holds sdk/vitasdk and sse2neon
(or ../android/sse2neon). --work (default: ../tmp/vita_gen/work) holds generated/ and batches/: vita/lean_codegen.py's
output put through transformers/tools/sync_generated.py (vita/README.md).

The VPK holds code made from the player's own disc: for the player's own console, never to be passed on.
"""
import argparse
import os
import pathlib
import struct
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
BUILD = ROOT / "out" / "build-vita"
TITLE_ID = "TFARMADA1"
TITLE = "Transformers Armada"
VERSION = "00.02"


def run(args, **kw):
    args = [str(a) for a in args]
    code = subprocess.run(args, **kw).returncode
    if code:
        sys.exit(f"{pathlib.Path(args[0]).name} failed ({code})")


def slashes(p):
    return str(p).replace("\\", "/")


def configure(tools, work, serial, make):
    deps = ROOT / "out" / "deps"
    neon = next(p for p in (tools / "sse2neon", tools.parent / "android" / "sse2neon") if p.exists())
    defines = {
        "CMAKE_TOOLCHAIN_FILE": tools / "sdk" / "vitasdk" / "share" / "vita.toolchain.cmake",
        "CMAKE_MAKE_PROGRAM": make,
        "CMAKE_BUILD_TYPE": "Release",
        # (more objects than a Windows command line holds)
        "CMAKE_CXX_USE_RESPONSE_FILE_FOR_OBJECTS": 1, "CMAKE_C_USE_RESPONSE_FILE_FOR_OBJECTS": 1,
        "CMAKE_CXX_RESPONSE_FILE_LINK_FLAG": "@", "CMAKE_C_RESPONSE_FILE_LINK_FLAG": "@",
        "TF_GAME_VERSION": serial, "TF_GAME_DIR": ROOT / "game", "TF_WORK_DIR": work,
        "TF_VULKAN": "OFF", "PS2X_SDL3": "ON", "TF_FSR_SDK": "OFF", "PS2X_ENABLE_FFMPEG": "OFF", "PS2X_ENABLE_SCCACHE": "OFF",
        "Python3_EXECUTABLE": sys.executable, "TF_LOGO_PYTHON": sys.executable, "TF_ICON_PYTHON": sys.executable,
        "FETCHCONTENT_FULLY_DISCONNECTED": "ON",
        "FETCHCONTENT_SOURCE_DIR_SSE2NEON": neon,
        "FETCHCONTENT_SOURCE_DIR_RAYLIB": deps / "raylib-5.5",
        "FETCHCONTENT_SOURCE_DIR_IMGUI": deps / "imgui-v1.92.7-docking",
        "FETCHCONTENT_SOURCE_DIR_RLIMGUI": deps / "rlimgui-Raylib_5_5",
    }
    run(["cmake", "-S", slashes(ROOT), "-B", slashes(BUILD), "-G", "Unix Makefiles"] + [f"-D{k}={slashes(v)}" for k, v in defines.items()])


def disc_picture():
    """The largest picture of the PC build's icon (transformers/icon.cmake: made from the player's disc); None without it."""
    import io
    from PIL import Image
    for folder in ("build", "build-vulkan"):
        ico = ROOT / "out" / folder / "transformers" / "tf_icon" / "transformers.ico"
        if ico.exists():
            data, best = ico.read_bytes(), None
            for i in range(struct.unpack_from("<H", data, 4)[0]):
                width, size, offset = data[6 + 16 * i] or 256, *struct.unpack_from("<II", data, 6 + 16 * i + 8)
                if data[offset:offset + 4] == b"\x89PNG" and (best is None or width > best[0]):
                    best = (width, data[offset:offset + size])
            if best:
                return Image.open(io.BytesIO(best[1])).convert("RGBA")
    return None


def livearea(folder):
    """The console's page of the program: its icon, background and start button (8-bit pictures of fixed sizes)."""
    from PIL import Image
    contents = folder / "livearea" / "contents"
    contents.mkdir(parents=True, exist_ok=True)
    picture = disc_picture()

    def save(size, scale, path):
        page = Image.new("RGBA", size, (14, 18, 34, 255))
        if picture:
            side = int(min(size) * scale)
            small = picture.resize((side, side), Image.LANCZOS)
            page.alpha_composite(small, ((size[0] - side) // 2, (size[1] - side) // 2))
        page.convert("RGB").quantize(256).save(path)

    save((128, 128), 1.0, folder / "icon0.png")
    save((840, 500), 0.7, contents / "bg.png")
    save((280, 158), 0.9, contents / "startup.png")
    (contents / "template.xml").write_text(
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<livearea style="a1" format-ver="01.00" content-rev="1">\n'
        '  <livearea-background><image>bg.png</image></livearea-background>\n'
        '  <gate><startup-image>startup.png</startup-image></gate>\n'
        '</livearea>\n', encoding="utf-8")


def films(folder):
    """The names of the disc's films, and the short black one the program puts where a film was left behind (fillFilms)."""
    game = ROOT / "game"
    names = sorted(p.relative_to(game).as_posix() for p in game.rglob("*") if p.suffix.upper() in (".PSS", ".M2V") and p.stem.upper() != "MAKINGOF")
    tool = ROOT / "out" / "film_to_pss" / "film_to_pss.exe"
    if not tool.exists():
        run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ROOT / "tools" / "film_to_pss" / "build.ps1"])
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "names.txt").write_text("".join(n + "\n" for n in names), encoding="utf-8", newline="\n")
    run([tool, "--black", "0.5", folder / "black.pss"])
    return [("films/names.txt", folder / "names.txt"), ("films/black.pss", folder / "black.pss")]


def pack(tools):
    """The linked program made the console's own kind, and the VPK around it."""
    bin_ = tools / "sdk" / "vitasdk" / "bin"
    out = BUILD / "vpk"
    out.mkdir(parents=True, exist_ok=True)
    elf = BUILD / "transformers" / "TransformersRecomp"
    stripped = out / "TransformersRecomp.elf"
    # (without its names and debugging tables: the whole one stays in transformers/, for a crash's addresses)
    run([bin_ / "arm-vita-eabi-strip.exe", "-g", "-o", stripped, elf])
    run([bin_ / "vita-elf-create.exe", stripped, out / "TransformersRecomp.velf"])
    # (no -s: such a program may not read ur0:, where libshacccg.suprx is and the first page looks for it - VitaShell
    # asks before it installs one with these permissions; -c: compressed)
    run([bin_ / "vita-make-fself.exe", "-c", out / "TransformersRecomp.velf", out / "eboot.bin"])
    # (ATTRIBUTE2 = 12: the most memory a program can have, 365 MB)
    run([bin_ / "vita-mksfoex.exe", "-s", f"TITLE_ID={TITLE_ID}", "-s", f"APP_VER={VERSION}", "-d", "ATTRIBUTE2=12", TITLE,
         out / "param.sfo"])
    page = out / "sce_sys"
    livearea(page)
    vpk = out / "TransformersArmada.vpk"
    names = ["icon0.png", "livearea/contents/bg.png", "livearea/contents/startup.png", "livearea/contents/template.xml"]
    run([bin_ / "vita-pack-vpk.exe", "-s", out / "param.sfo", "-b", out / "eboot.bin"]
        + [x for n in names for x in ("-a", f"{page / n}=sce_sys/{n}")]
        + [x for n, f in films(out / "films") for x in ("-a", f"{f}={n}")] + [vpk])
    print(f"{vpk}: {vpk.stat().st_size / 1e6:.1f} MB")


def main():
    beside = ROOT.parent
    p = argparse.ArgumentParser()
    p.add_argument("--tools", type=pathlib.Path, default=pathlib.Path(os.environ.get("TF_VITA_TOOLS", beside / "herramientas" / "vita")))
    p.add_argument("--work", type=pathlib.Path, default=beside / "tmp" / "vita_gen" / "work")
    p.add_argument("--make", type=pathlib.Path,
                   default=beside / "herramientas" / "android" / "ndk" / "prebuilt" / "windows-x86_64" / "bin" / "make.exe")
    p.add_argument("--serial", default="SLES-52388")
    p.add_argument("--configure", action="store_true")
    p.add_argument("--target", default="TransformersRecomp")
    p.add_argument("--keep-going", action="store_true")
    p.add_argument("--only-vpk", action="store_true", help="pack the program already linked")
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) - 4))
    a = p.parse_args()
    os.environ["VITASDK"] = slashes(a.tools / "sdk" / "vitasdk")
    os.environ["MAKE"] = slashes(a.make)  # (the link's own processes: -flto=8, program.cmake)
    if a.configure or not (BUILD / "CMakeCache.txt").exists():
        configure(a.tools, a.work, a.serial, a.make)
        if a.configure:
            return
    if not a.only_vpk:
        run(["cmake", "--build", BUILD, "--target", a.target, "-j", a.jobs, "--"] + (["-k"] if a.keep_going else []))
    if a.target == "TransformersRecomp":
        pack(a.tools)


if __name__ == "__main__":
    main()
