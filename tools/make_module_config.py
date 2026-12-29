#!/usr/bin/env python3
"""A release's settings for tf-make-game (game_module/README.md), from what build.ps1 leaves in work/.

    python tools/make_module_config.py            # writes game_module/config/<serial>/

build.ps1 finds the functions of the player's executable and writes the recompiler's settings from them. Making the
game module on a player's device skips that search: its results are kept here, per release - where each function
starts and ends and its name, where each jump table is and how long. Nothing of the executable's contents: the maker
reads the tables' entries and the microcode from the player's own disc.
Deps: Python 3.8+ standard library.
"""
import json
import os
import re
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path[:0] = [str(HERE), str(ROOT / "transformers/tools")]


def main():
    work = ROOT / "work"
    toml = (work / "transformers.toml").read_text(encoding="utf-8").replace("\r\n", "\n")
    serial = re.search(r'input = ".*/([A-Z]{4})_(\d{3})\.(\d{2})"', toml)
    elf_name = f"{serial.group(1)}_{serial.group(2)}.{serial.group(3)}"
    serial = f"{serial.group(1)}-{serial.group(2)}{serial.group(3)}"
    os.environ["TF_GAME_VERSION"] = serial
    from ps2elf import load_game_config
    from sync_generated import scratchpad_hot
    import make_vu1_grass

    game = load_game_config(serial)
    elf = (work / elf_name).read_bytes()
    assert len(elf) == game["elf_size"] and f"{zlib.crc32(elf):08x}" == game["elf_crc32"], "work/ is of another executable"
    out = ROOT / "game_module/config" / serial
    out.mkdir(parents=True, exist_ok=True)

    def write(name, text):
        (out / name).write_bytes(text.encode("utf-8"))
        print(f"{name}: {len(text)} bytes")

    start, tables = toml.index("[general]"), toml.index("[jump_tables]")
    after = re.search(r"^\[(?!\[?jump_tables)", toml[tables:], re.M)
    end = tables + after.start() if after else len(toml)
    body = (toml[start:tables] + toml[end:]).split("\n")[1:]
    write("recompile.toml", "\n".join(l for l in body if not re.match(r"(input|ghidra_output|output) = ", l)).rstrip("\n") + "\n")
    write("functions.csv", (work / "functions.csv").read_text(encoding="utf-8").replace("\r\n", "\n"))

    header = struct.unpack_from("<I", elf, 28)[0]
    segments = [struct.unpack_from("<8I", elf, header + 32 * i) for i in range(struct.unpack_from("<H", elf, 44)[0])]

    def word(address):
        kind = next(s for s in segments if s[0] == 1 and s[2] <= address < s[2] + s[4])
        return struct.unpack_from("<I", elf, kind[1] + address - kind[2])[0]

    lines = ["# address entries"]
    for table in toml[tables:end].split("[[jump_tables.table]]")[1:]:
        address = int(re.search(r'address = "0x([0-9A-F]+)"', table).group(1), 16)
        entries = re.findall(r'index = (\d+), target = "0x([0-9A-F]+)"', table)
        for i, (index, target) in enumerate(entries):
            assert int(index) == i and word(address + 4 * i) == int(target, 16), f"the table at {address:#x} is not a plain one"
        lines.append(f"{address:08x} {len(entries)}")
    write("jump_tables.txt", "\n".join(lines) + "\n")
    write("scratchpad_hot.txt", "".join(f"{n}\n" for n in sorted(scratchpad_hot())))

    code = make_vu1_grass.assemble(elf)
    grass = ["# The grass's VU1 program (tools/make_vu1_grass.py): its pieces (VU1 address, offset in the executable, bytes),",
             "# where it is entered, and how far back its lagging reads look (tools/vu1_grass47dd_lags.json)"]
    grass += [f"piece {vu:x} {offset:x} {size}" for vu, offset, size in make_vu1_grass.PIECES]
    grass += [f"crc32 {zlib.crc32(code):08x}", "entry 10", "entry f8", "call 1380"]
    for pc, kinds in json.load(open(make_vu1_grass.LAGS)).items():
        grass += [f"lag {pc} {kind} {lag}" for kind, lag in kinds.items()]
    write("grass.txt", "\n".join(grass) + "\n")
    write("release.txt", f"serial {serial}\nelf_name {elf_name}\nelf_size {len(elf)}\nelf_crc32 {zlib.crc32(elf):08x}\n")


if __name__ == "__main__":
    main()
