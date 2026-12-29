"""The Android build: libmain.so with the NDK, then the APK (no Gradle: aapt2, javac, d8, zipalign, apksigner).

    python android/build_apk.py [--tools FOLDER] [--configure] [--only-native | --only-apk] [--target NAME] [--keep-going]

FOLDER (default: ../herramientas/android beside the repository, or TF_ANDROID_TOOLS) holds ndk, platform, build-tools, jdk
and sse2neon, each unpacked from Google's, Adoptium's and DLTcollab's archives. What the PC's Vulkan build has already
fetched and made (out/build-vulkan: SDL3, volk, the headers, VMA, the shaders as SPIR-V) is used from there: build that
first (build.ps1 -Vulkan). The APK is signed with a key of this checkout's own (out/build-android/debug.keystore).

The APK holds code made from the player's own disc: for the player's own phone, never to be passed on.
"""
import argparse
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
BUILD = ROOT / "out" / "build-android"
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


def configure(tools, serial):
    deps = ROOT / "out" / "deps"
    pc_deps = PC / "_deps"
    baked = PC / "transformers" / "tf_vulkan_gen" / "nr_spirv_baked.cpp"
    if not baked.exists():
        sys.exit(f"{baked} is not there: build the PC's Vulkan version first (build.ps1 -Vulkan)")
    make = tools / "ndk" / "prebuilt" / "windows-x86_64" / "bin" / "make.exe"
    defines = {
        "CMAKE_TOOLCHAIN_FILE": tools / "ndk" / "build" / "cmake" / "android.toolchain.cmake",
        "CMAKE_MAKE_PROGRAM": make,
        "ANDROID_ABI": "arm64-v8a",
        "ANDROID_PLATFORM": f"android-{MIN_API}",
        "ANDROID_STL": "c++_static",
        "CMAKE_BUILD_TYPE": "RelWithDebInfo",
        # (more objects than a Windows command line holds)
        "CMAKE_CXX_USE_RESPONSE_FILE_FOR_OBJECTS": 1, "CMAKE_C_USE_RESPONSE_FILE_FOR_OBJECTS": 1,
        "CMAKE_CXX_RESPONSE_FILE_LINK_FLAG": "@", "CMAKE_C_RESPONSE_FILE_LINK_FLAG": "@",
        "TF_GAME_VERSION": serial,
        "TF_GAME_DIR": ROOT / "game",
        "TF_VULKAN": "ON", "PS2X_SDL3": "ON", "TF_FSR_SDK": "OFF", "PS2X_ENABLE_FFMPEG": "OFF", "PS2X_ENABLE_SCCACHE": "OFF",
        "TF_SPIRV_BAKED": baked,
        "Python3_EXECUTABLE": sys.executable, "TF_LOGO_PYTHON": sys.executable, "TF_ICON_PYTHON": sys.executable,
        "FETCHCONTENT_FULLY_DISCONNECTED": "ON",
        "FETCHCONTENT_SOURCE_DIR_SSE2NEON": tools / "sse2neon",
        "FETCHCONTENT_SOURCE_DIR_RAYLIB": deps / "raylib-5.5",
        "FETCHCONTENT_SOURCE_DIR_IMGUI": deps / "imgui-v1.92.7-docking",
        "FETCHCONTENT_SOURCE_DIR_RLIMGUI": deps / "rlimgui-Raylib_5_5",
        "FETCHCONTENT_SOURCE_DIR_PS2X_SDL3": pc_deps / "ps2x_sdl3-src",
        "FETCHCONTENT_SOURCE_DIR_TF_VMA": pc_deps / "tf_vma-src",
        "FETCHCONTENT_SOURCE_DIR_TF_VOLK": pc_deps / "tf_volk-src",
        "FETCHCONTENT_SOURCE_DIR_TF_VULKAN_HEADERS": pc_deps / "tf_vulkan_headers-src",
    }
    run(["cmake", "-S", slashes(ROOT), "-B", slashes(BUILD), "-G", "Unix Makefiles"] + [f"-D{k}={slashes(v)}" for k, v in defines.items()])


def native(target, keep_going, jobs):
    run(["cmake", "--build", BUILD, "--target", target, "-j", jobs, "--"] + (["-k"] if keep_going else []))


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


def package(tools, serial):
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
    run([strip, "--strip-unneeded", so, "-o", work / "lib" / "arm64-v8a" / "libmain.so"])

    # the resources: the icon, from the player's disc when the PC's build made one
    res = work / "src-res"
    shutil.copytree(here / "res", res)
    icon = png_of(PC / "transformers" / "tf_icon" / "transformers.ico")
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
    if (ROOT / "setup_screen").is_dir():
        shutil.copytree(ROOT / "setup_screen", work / "assets" / "setup_screen")
        names = sorted(f.name for f in (ROOT / "setup_screen").iterdir())
        (work / "assets" / "setup_screen.txt").write_text("\n".join(names) + "\n", encoding="utf-8", newline="\n") # (android_main.cpp)
    # the button prompts and the sharp letters (hd_textures/crisp_fonts), at half the PC's size: 4 times the game's own, for the
    # phone's memory. Beside them the game's own font images, which say where each goes (nr_hires.cpp).
    fonts = ROOT / "hd_textures" / "crisp_fonts"
    own = ROOT / "hd_textures" / "converted" / "textures" / "TFA2" / "FONTS"
    if (fonts / "text_xbox").is_dir() and own.is_dir():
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
        for kind in ("text_ps5", "text_xbox", "text_switch", "text_ps2"):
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
    sdl = PC / "_deps" / "ps2x_sdl3-src" / "android-project" / "app" / "src" / "main" / "java"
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
        z.write(work / "lib" / "arm64-v8a" / "libmain.so", "lib/arm64-v8a/libmain.so")
    aligned = work / "aligned.apk"
    run([bt / "zipalign.exe", "-f", "-P", "16", "4", base, aligned])
    key = BUILD / "debug.keystore"
    if not key.exists():
        run([tools / "jdk" / "bin" / "keytool.exe", "-genkeypair", "-keystore", key, "-storepass", "android", "-keypass", "android", "-alias",
             "debug", "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname", "CN=Transformers Armada local build"], env=env)
    apk = BUILD / "TransformersArmada.apk"
    run([tools / "jdk" / "bin" / "java.exe", "-jar", bt / "lib" / "apksigner.jar", "sign", "--ks", key, "--ks-pass", "pass:android",
         "--key-pass", "pass:android", "--out", apk, aligned], env=env)
    print(f"{apk} ({apk.stat().st_size / 1e6:.0f} MB)")


def main():
    a = argparse.ArgumentParser()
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
    if not o.only_apk:
        if o.configure or not (BUILD / "CMakeCache.txt").exists():
            configure(tools, o.serial)
        native(o.target, o.keep_going, o.jobs)
    if not o.only_native:
        package(tools, o.serial)


main()
