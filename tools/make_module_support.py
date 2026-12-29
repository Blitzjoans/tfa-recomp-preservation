#!/usr/bin/env python3
"""The folder of sources tf-make-game compiles the game's code with (its --support), put together for a package.

    python tools/make_module_support.py <out folder> [--sse2neon <sse2neon.h>]

The module's own two files and headers (game_module/), and copies of the few of the runtime's that the translated code
uses. For Android also sse2neon.h (what android/build_apk.py fetches). Nothing here comes from the disc.
Deps: Python 3.8+ standard library.
"""
import argparse
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RUNTIME = ["ps2_runtime_macros.h", "ps2_register_cache.h", "ps2_call_list.h", "runtime/ps2_address.h", "runtime/ps2_context.h",
           "runtime/ps2_memory_map.h", "runtime/ps2_vu1_state.h"]
GAME = ["scratchpad_hot.h", "scratchpad_hot_begin.inc", "scratchpad_hot_end.inc", "vu1_math.h"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("out", type=Path)
    parser.add_argument("--sse2neon", type=Path)
    args = parser.parse_args()
    module, include = ROOT / "game_module", args.out / "include"
    if args.out.exists():
        assert (args.out / "module.cpp").exists() or not any(args.out.iterdir()), f"{args.out} holds something else"
        shutil.rmtree(args.out)
    shutil.copytree(module / "include", include)
    for name in ("game_module_api.h", "game_module_number.h"):
        shutil.copy(module / name, include)
    for name in ("module.cpp", "grass.cpp"):
        shutil.copy(module / name, args.out)
    for name in RUNTIME:
        shutil.copy(ROOT / "PS2Recomp/ps2xRuntime/include" / name, include / name)
    for name in GAME:
        shutil.copy(ROOT / "transformers/src" / name, include)
    if args.sse2neon:
        shutil.copy(args.sse2neon, include / "sse2neon.h")
    print(f"{args.out}: {sum(p.stat().st_size for p in args.out.rglob('*') if p.is_file()) // 1024} KB")


if __name__ == "__main__":
    main()
