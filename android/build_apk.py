"""The Android build: libmain.so with the NDK, then the APK (no Gradle: aapt2, javac, d8, zipalign, apksigner).

    python android/build_apk.py [--tools FOLDER] [--configure] [--only-native | --only-apk] [--target NAME] [--keep-going]
    python android/build_apk.py --without-game --compiler FOLDER [--spirv FILE] [--key FILE] ...

FOLDER (default: ../herramientas/android beside the repository, or TF_ANDROID_TOOLS) holds ndk, platform, build-tools, jdk
and sse2neon, each unpacked from Google's, Adoptium's and DLTcollab's archives. What the PC's Vulkan build has already
fetched and made (out/build-vulkan: SDL3, volk, the headers, VMA, the shaders as SPIR-V) is used from there: build that
first (build.ps1 -Vulkan). The APK is signed with a key of this checkout's own (out/build-android/debug.keystore).

The APK holds code made from the player's own disc: for the player's own phone, never to be passed on.

--without-game: the app for anyone, with nothing of the game in it. It makes the game's code on the phone, from the player's own disc
(game_module/README.md), so it carries what that takes: tf-make-game, and the compiler in --compiler (what the android-compiler.yml
workflow makes, unpacked: libtfcompile.so, clang/include, LLVM-LICENSE.txt). It is built apart, in out/build-android-app: release.yml does.
--spirv: the shaders a PC's Vulkan build baked, when that is not in out/build-vulkan. --key: the keystore to sign with (its alias
"debug"; its password in TF_ANDROID_KEY_PASSWORD, "android" without it): an app is only updated by one signed with the same.
"""
import argparse
import io
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
BUILD = ROOT / "out" / "build-android"
MAKER = ROOT / "out" / "build-android-maker" # (--without-game)
PC = ROOT / "out" / "build-vulkan"
PACKAGE = "org.tfarmada.recomp"
MIN_API, TARGET_API = 33, 34


def run(args, **kw):
    args = [str(a) for a in args]
    code = subprocess.run(args, **kw).returncode
    if code:
        sys.exit(f"{pathlib.Path(args[0]).name} failed ({code})")


def slashes(p):
    return str(p).replace("\\", "/")


def for_the_phone(tools):
    return {
        "CMAKE_TOOLCHAIN_FILE": tools / "ndk" / "build" / "cmake" / "android.toolchain.cmake",
        "CMAKE_MAKE_PROGRAM": tools / "ndk" / "prebuilt" / "windows-x86_64" / "bin" / "make.exe",
        "ANDROID_ABI": "arm64-v8a",
        "ANDROID_PLATFORM": f"android-{MIN_API}",
        "ANDROID_STL": "c++_static",
    }


def cmake(source, build, defines):
    run(["cmake", "-S", slashes(source), "-B", slashes(build), "-G", "Unix Makefiles"] + [f"-D{k}={slashes(v)}" for k, v in defines.items()])


def configure(tools, serial, without_game, baked):
    deps = ROOT / "out" / "deps"
    pc_deps = PC / "_deps"
    baked = baked or PC / "transformers" / "tf_vulkan_gen" / "nr_spirv_baked.cpp"
    if not baked.exists():
        sys.exit(f"{baked} is not there: build the PC's Vulkan version first (build.ps1 -Vulkan)")
    # (what is there already is not fetched again)
    fetched = {
        "SSE2NEON": tools / "sse2neon",
        "RAYLIB": deps / "raylib-5.5",
        "IMGUI": deps / "imgui-v1.92.7-docking",
        "RLIMGUI": deps / "rlimgui-Raylib_5_5",
        "PS2X_SDL3": pc_deps / "ps2x_sdl3-src",
        "TF_VMA": pc_deps / "tf_vma-src",
        "TF_VOLK": pc_deps / "tf_volk-src",
        "TF_VULKAN_HEADERS": pc_deps / "tf_vulkan_headers-src",
    }
    there = {k: v for k, v in fetched.items() if v.is_dir()}
    cmake(ROOT, BUILD, for_the_phone(tools) | {
        "CMAKE_BUILD_TYPE": "RelWithDebInfo",
        # (more objects than a Windows command line holds)
        "CMAKE_CXX_USE_RESPONSE_FILE_FOR_OBJECTS": 1, "CMAKE_C_USE_RESPONSE_FILE_FOR_OBJECTS": 1,
        "CMAKE_CXX_RESPONSE_FILE_LINK_FLAG": "@", "CMAKE_C_RESPONSE_FILE_LINK_FLAG": "@",
        "TF_GAME_VERSION": serial,
        "TF_GAME_DIR": ROOT / "game",
        "TF_GAME_MODULE": "ON" if without_game else "OFF",
        "TF_VULKAN": "ON", "PS2X_SDL3": "ON", "TF_FSR_SDK": "OFF", "PS2X_ENABLE_FFMPEG": "OFF", "PS2X_ENABLE_SCCACHE": "OFF",
        "TF_SPIRV_BAKED": baked,
        "Python3_EXECUTABLE": sys.executable, "TF_LOGO_PYTHON": sys.executable, "TF_ICON_PYTHON": sys.executable,
        "FETCHCONTENT_FULLY_DISCONNECTED": "ON" if there == fetched else "OFF",
    } | {f"FETCHCONTENT_SOURCE_DIR_{k}": v for k, v in there.items()})


def native(target, keep_going, jobs, build=None):
    run(["cmake", "--build", build or BUILD, "--target", target, "-j", jobs, "--"] + (["-k"] if keep_going else []))


def maker_files(tools, serial, compiler, tar):
    """What the phone makes the game's code with, but for the two programs: setup_android.cpp takes it out of the app."""
    folder = MAKER / "files"
    shutil.rmtree(folder, ignore_errors=True)
    neon = next((p for p in (tools / "sse2neon" / "sse2neon.h", BUILD / "_deps" / "sse2neon-src" / "sse2neon.h") if p.exists()), None)
    if not neon:
        sys.exit("sse2neon.h is not there")
    run([sys.executable, ROOT / "tools" / "make_module_support.py", folder / "support", "--sse2neon", neon])
    # (of the compiler's own headers, those for ARM and for every processor)
    headers = compiler / "clang" / "include"
    foreign = re.compile(r"(immintrin|x86|cpuid|.*mmintrin|.*(?<!arm_)intrin|altivec|vecintrin|s390|ppc|riscv|hexagon|hvx|wasm|cuda|opencl|hlsl|openmp|amdgpu|gpu|nvptx|spirv|velintrin|msa|lasx|lsx|larch|mips|xtensa).*", re.I)
    for f in sorted(p for p in headers.rglob("*") if p.is_file()):
        name = f.relative_to(headers)
        if len(name.parts) == 1 and (f.name.startswith(("arm_neon", "arm_acle", "arm_bf16", "arm_vector")) or not foreign.fullmatch(f.name)) and not f.name.startswith(("arm_sve", "arm_sme", "arm_mve", "arm_cde")):
            (folder / "support" / "clang" / "include").mkdir(parents=True, exist_ok=True)
            shutil.copy2(f, folder / "support" / "clang" / "include" / name)
    shutil.copytree(ROOT / "game_module" / "config" / serial, folder / "config" / serial)
    shutil.copytree(ROOT / "assets" / "crisp_fonts", folder / "crisp_fonts")
    with tarfile.open(tar, "w", format=tarfile.USTAR_FORMAT) as out:
        for f in sorted(p for p in folder.rglob("*") if p.is_file()):
            info = tarfile.TarInfo(f.relative_to(folder).as_posix())
            data = f.read_bytes()
            if f.suffix != ".png":
                data = data.replace(b"\r\n", b"\n")
            info.size = len(data)
            out.addfile(info, io.BytesIO(data))


def png_of(ico):
    """The largest picture of an .ico, when it is a PNG (icon.cmake's are)."""
    if not ico.exists():
        return None
    data = ico.read_bytes()
    entries = [struct.unpack_from("<BBBBHHII", data, 6 + 16 * i) for i in range(struct.unpack_from("<HHH", data)[2])]
    size, at = max((e[6], e[7]) for e in entries)
    png = data[at:at + size]
    return png if png.startswith(b"\x89PNG") else None


def java_home(tools):
    return dict(os.environ, JAVA_HOME=str(tools / "jdk"), PATH=str(tools / "jdk" / "bin") + os.pathsep + os.environ["PATH"])


def package(tools, serial, compiler=None, key=None):
    env = java_home(tools)
    here = ROOT / "android"
    work = BUILD / "apk"
    shutil.rmtree(work, ignore_errors=True)
    for d in ("classes", "dex", "res", "lib/arm64-v8a", "assets"):
        (work / d).mkdir(parents=True)
    bt, jar = tools / "build-tools", tools / "platform" / "android.jar"

    # the library, its symbols left beside it for a crash's addresses (llvm-addr2line)
    so = BUILD / "transformers" / "libmain.so"
    strip = tools / "ndk" / "toolchains" / "llvm" / "prebuilt" / "windows-x86_64" / "bin" / "llvm-strip.exe"
    libraries = work / "lib" / "arm64-v8a"
    run([strip, "--strip-unneeded", so, "-o", libraries / "libmain.so"])
    if compiler: # (programs, under the only kind of name Android puts in a folder where an app may run them)
        run([strip, "--strip-all", MAKER / "tf-make-game", "-o", libraries / "libtfmake.so"])
        shutil.copy2(compiler / "libtfcompile.so", libraries / "libtfcompile.so")

    # the resources: the icon, from the player's disc when the PC's build made one (else the app's own, make_icon.py)
    res = work / "src-res"
    shutil.copytree(here / "res", res)
    icon = None if compiler else png_of(PC / "transformers" / "tf_icon" / "transformers.ico")
    if icon:
        (res / "drawable" / "icon.xml").unlink()
        (res / "drawable" / "icon.png").write_bytes(icon)
    # (the number the F1 menu shows too: transformers/version.cmake)
    version = (ROOT / "EDITION").read_text(encoding="ascii").strip()
    major, minor = re.fullmatch(r"(\d+)\.(\d+)", version).groups()
    elf = serial.replace("-", "_")[:-2] + "." + serial[-2:] # (SLES-52388: SLES_523.88)
    (res / "values" / "made.xml").write_text(f'<?xml version="1.0" encoding="utf-8"?>\n<resources>\n'
        f'    <string name="elf_name" translatable="false">{elf}</string>\n    <string name="version" translatable="false">{version}</string>\n'
        "</resources>\n", encoding="utf-8")
    run([bt / "aapt2.exe", "compile", "--dir", res, "-o", work / "res.zip"])
    shutil.copy2(ROOT / "settings.example.ini", work / "assets" / "settings.example.ini")
    # the setup screen's pictures, when they were made from the player's disc (tools/setup_screen/README.md)
    # (without the game: what is drawn by our own tools, and the disc's are made on the phone, disc_art.h)
    screen = work / "assets" / "setup_screen"
    if compiler:
        shutil.copytree(ROOT / "assets" / "setup_screen", screen)
        shutil.copy2(ROOT / "tools" / "hd_textures" / "typeface" / "texgyreadventor-bold.otf", screen / "text.otf")
        maker_files(tools, serial, compiler, work / "assets" / "maker.tar")
        for f in (ROOT / "LICENSE", ROOT / "THIRD_PARTY_NOTICES.md", ROOT / "tools" / "hd_textures" / "typeface" / "GUST-FONT-LICENSE.txt", compiler / "LLVM-LICENSE.txt"):
            (work / "assets" / "licences").mkdir(exist_ok=True)
            shutil.copy2(f, work / "assets" / "licences" / f.name)
    elif (ROOT / "setup_screen").is_dir():
        shutil.copytree(ROOT / "setup_screen", screen)
    if screen.is_dir():
        names = sorted(f.name for f in screen.iterdir())
        (work / "assets" / "setup_screen.txt").write_text("\n".join(names) + "\n", encoding="utf-8", newline="\n") # (android_main.cpp)
    # the button prompts and the sharp letters (hd_textures/crisp_fonts), at half the PC's size: 4 times the game's own, for the
    # phone's memory. Beside them the game's own font images, which say where each goes (nr_hires.cpp).
    fonts = ROOT / "hd_textures" / "crisp_fonts"
    own = ROOT / "hd_textures" / "converted" / "textures" / "TFA2" / "FONTS"
    if not compiler and (fonts / "text_xbox").is_dir() and own.is_dir():
        from PIL import Image

        names = []
        def add(image, to):
            to = pathlib.Path("hd_textures") / to
            (work / "assets" / to).parent.mkdir(parents=True, exist_ok=True)
            image.save(work / "assets" / to, "PNG", optimize=True)
            names.append(to.as_posix())
        used = set()
        # (text_ps2: the touch controls' buttons, the console's own; only the images with buttons in them, the letters are text_ps5's)
        buttons = {f.stem for f in (fonts / "text_xbox").rglob("*.png")}
        for kind in ("text_ps5", "text_xbox", "text_switch", "text_keys", "text_ps2", "keys"):
            for f in sorted((fonts / kind).rglob("*.png")):
                if kind == "text_ps2" and f.stem not in buttons:
                    continue
                image = Image.open(f).convert("RGBA")
                size = (image.width // 2, image.height // 2)
                plain = image.getchannel("A").getextrema() == (255, 255)
                image = image.convert("RGB" if plain else "RGBa").resize(size, Image.BOX)
                add(image if plain else image.convert("RGBA"), f.relative_to(fonts.parent))
                used.add(f.stem)
        for f in sorted(own.glob("*.png")):
            if f.stem in used:
                add(Image.open(f), f.relative_to(ROOT / "hd_textures"))
        (work / "assets" / "fonts.txt").write_text("\n".join(names) + "\n", encoding="utf-8", newline="\n") # (android_main.cpp)
    base = work / "base.apk"
    run([bt / "aapt2.exe", "link", "-o", base, "-I", jar, "--manifest", here / "AndroidManifest.xml", "-A", work / "assets",
         "--version-name", version, "--version-code", int(major) * 1000 + int(minor), "--rename-manifest-package", PACKAGE, "--min-sdk-version", MIN_API, "--target-sdk-version", TARGET_API, "--java", work / "r", work / "res.zip"])

    # SDL's Java and the port's own
    sdl = next(p for p in (b / "_deps" / "ps2x_sdl3-src" / "android-project" / "app" / "src" / "main" / "java" for b in (PC, BUILD)) if p.is_dir())
    sources = sorted(sdl.rglob("*.java")) + sorted((here / "java").rglob("*.java")) + sorted((work / "r").rglob("*.java"))
    (work / "sources.txt").write_text("\n".join('"' + slashes(s) + '"' for s in sources), encoding="utf-8")
    run([tools / "jdk" / "bin" / "javac.exe", "-nowarn", "-encoding", "UTF-8", "--release", "11", "-classpath", jar, "-d", work / "classes",
         "@" + slashes(work / "sources.txt")], env=env)
    with zipfile.ZipFile(work / "classes.jar", "w") as z:
        for c in (work / "classes").rglob("*.class"):
            z.write(c, c.relative_to(work / "classes"))
    run([tools / "jdk" / "bin" / "java.exe", "-cp", bt / "lib" / "d8.jar", "com.android.tools.r8.D8", "--release", "--min-api", MIN_API,
         "--lib", jar, "--output", work / "dex", work / "classes.jar"], env=env)

    # put together (the library compressed, a third of its size: Android unpacks it when it installs), aligned and signed
    with zipfile.ZipFile(base, "a", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        z.write(work / "dex" / "classes.dex", "classes.dex")
        for library in sorted(libraries.iterdir()):
            z.write(library, f"lib/arm64-v8a/{library.name}")
    aligned = work / "aligned.apk"
    run([bt / "zipalign.exe", "-f", "-P", "16", "4", base, aligned])
    key = key or ROOT / "out" / "build-android" / "debug.keystore"
    password = os.environ.get("TF_ANDROID_KEY_PASSWORD") or "android"
    if not key.exists():
        key.parent.mkdir(parents=True, exist_ok=True)
        run([tools / "jdk" / "bin" / "keytool.exe", "-genkeypair", "-keystore", key, "-storepass", password, "-keypass", password, "-alias",
             "debug", "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname", "CN=Transformers Armada local build"], env=env)
    apk = BUILD / "TransformersArmada.apk"
    env["TF_ANDROID_KEY_PASSWORD"] = password
    run([tools / "jdk" / "bin" / "java.exe", "-jar", bt / "lib" / "apksigner.jar", "sign", "--ks", key, "--ks-pass", "env:TF_ANDROID_KEY_PASSWORD",
         "--key-pass", "env:TF_ANDROID_KEY_PASSWORD", "--out", apk, aligned], env=env)
    print(f"{apk} ({apk.stat().st_size / 1e6:.0f} MB)")


def main():
    global BUILD
    a = argparse.ArgumentParser()
    a.add_argument("--without-game", action="store_true")
    a.add_argument("--compiler", type=pathlib.Path)
    a.add_argument("--spirv", type=pathlib.Path)
    a.add_argument("--key", type=pathlib.Path)
    a.add_argument("--tools", default=os.environ.get("TF_ANDROID_TOOLS", str(ROOT.parent / "herramientas" / "android")))
    a.add_argument("--serial", default="SLES-52388")
    a.add_argument("--configure", action="store_true")
    a.add_argument("--only-native", action="store_true")
    a.add_argument("--only-apk", action="store_true")
    a.add_argument("--target", default="TransformersRecomp")
    a.add_argument("--keep-going", action="store_true")
    a.add_argument("--jobs", default=str(os.cpu_count() or 8))
    o = a.parse_args()
    tools = pathlib.Path(o.tools).resolve()
    if o.without_game:
        BUILD = ROOT / "out" / "build-android-app"
        if not o.only_native and not (o.compiler and (o.compiler / "libtfcompile.so").exists()):
            sys.exit("--without-game needs --compiler, the folder with libtfcompile.so")
    if not o.only_apk:
        if o.without_game:
            if o.configure or not (MAKER / "CMakeCache.txt").exists():
                cmake(ROOT / "game_module" / "maker", MAKER, for_the_phone(tools) | {"CMAKE_BUILD_TYPE": "Release"} | {f"FETCHCONTENT_SOURCE_DIR_{k.upper()}": v for k in ("elfio", "fmt", "libdwarf", "rabbitizer", "toml11")
                                                                      for v in (ROOT / "out" / "deps").glob(k + "-*") if v.is_dir()})
            native("tf-make-game", o.keep_going, o.jobs, MAKER)
        if o.configure or not (BUILD / "CMakeCache.txt").exists():
            configure(tools, o.serial, o.without_game, o.spirv)
        native(o.target, o.keep_going, o.jobs)
    if not o.only_native:
        package(tools, o.serial, o.compiler if o.without_game else None, o.key)


main()
