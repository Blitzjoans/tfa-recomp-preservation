#!/usr/bin/env python3
"""Puts together the folder a player gets: the program without the game's code, and what makes that code from their disc.

    python tools/make_package.py <out folder> --exe <TransformersRecomp.exe> --maker <tf-make-game.exe> --llvm <LLVM folder>
        [--film <film_to_pss.exe>] [--runtime <folder with the Visual C++ runtime's DLLs>]

--llvm is a Windows build of LLVM (bin/clang.exe, bin/lld.exe or ld.lld.exe, lib/clang/<n>/include): the official one, or the NDK's.
Nothing here comes from the disc. A release's is made on GitHub (.github/workflows/release.yml), where there is none.
Deps: Python 3.8+ standard library.
"""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RUNTIME = ("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")
NAME = "Transformers Armada.exe"


def copy(source: Path, to: Path) -> None:
    to.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, to)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", type=Path)
    ap.add_argument("--exe", type=Path, required=True)
    ap.add_argument("--maker", type=Path, required=True)
    ap.add_argument("--llvm", type=Path, required=True)
    ap.add_argument("--film", type=Path)
    ap.add_argument("--runtime", type=Path)
    args = ap.parse_args()
    out = args.out
    if out.exists():
        if any(out.iterdir()) and not (out / NAME).exists():
            print(f"make_package: {out} holds something else", file=sys.stderr)
            return 1
        shutil.rmtree(out)
    out.mkdir(parents=True)

    copy(args.exe, out / NAME)
    for dll in sorted(args.exe.parent.glob("*.dll")):
        copy(dll, out / dll.name)
    for name in RUNTIME if args.runtime else ():
        copy(args.runtime / name, out / name)
    if args.film:
        copy(args.film, out / "film_to_pss.exe")

    # The maker: the program, the compiler it runs, the sources and headers it compiles with, and each release's list of addresses.
    maker = out / "maker"
    copy(args.maker, maker / "tf-make-game.exe")
    copy(args.llvm / "bin" / "clang.exe", maker / "clang.exe")
    lld = next((p for p in (args.llvm / "bin" / "lld.exe", args.llvm / "bin" / "lld-link.exe", args.llvm / "bin" / "ld.lld.exe") if p.exists()), None)
    if not lld:
        print(f"make_package: no lld in {args.llvm}", file=sys.stderr)
        return 1
    copy(lld, maker / "lld.exe")
    for dll in ("libwinpthread-1.dll", "libxml2.dll"): # (the NDK's build wants them)
        if (args.llvm / "bin" / dll).exists():
            copy(args.llvm / "bin" / dll, maker / dll)
    subprocess.run([sys.executable, str(ROOT / "tools" / "make_module_support.py"), str(maker / "support")], check=True)
    versions = sorted((args.llvm / "lib" / "clang").iterdir(), key=lambda p: [int(x) if x.isdigit() else 0 for x in p.name.split(".")])
    shutil.copytree(versions[-1] / "include", maker / "support" / "clang" / "include", ignore=shutil.ignore_patterns("fuzzer", "sanitizer", "xray", "profile", "orc", "openmp_wrappers", "cuda_wrappers", "hlsl*", "opencl*"))
    shutil.copytree(ROOT / "game_module" / "config", maker / "config")
    shutil.copytree(ROOT / "assets" / "crisp_fonts", maker / "crisp_fonts")
    copy(ROOT / "tools" / "manual_pages" / "manual_pages.ps1", out / "tools" / "manual_pages" / "manual_pages.ps1")
    for name in ("steam_deck.py", "Add to Steam.desktop"): # (for the folder the setup makes for a Steam Deck)
        copy(ROOT / "installer" / "deck" / name, out / "deck" / name)

    # The screens' own pictures and letters, the settings' example, and the licences.
    shutil.copytree(ROOT / "assets" / "setup_screen", out / "setup_screen")
    copy(ROOT / "tools" / "hd_textures" / "typeface" / "texgyreadventor-bold.otf", out / "setup_screen" / "text.otf")
    copy(ROOT / "settings.example.ini", out / "settings.example.ini")
    for name in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
        copy(ROOT / name, out / "licences" / name)
    copy(ROOT / "tools" / "hd_textures" / "typeface" / "GUST-FONT-LICENSE.txt", out / "licences" / "GUST-FONT-LICENSE.txt")
    for name in ("LICENSE.TXT", "LICENSE.txt", "NOTICE"):
        if (args.llvm / name).exists():
            copy(args.llvm / name, out / "licences" / "LLVM-LICENSE.txt")
            break

    files = [p for p in out.rglob("*") if p.is_file()]
    print(f"make_package: {out}: {len(files)} files, {sum(p.stat().st_size for p in files) / 1e6:.0f} MB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
