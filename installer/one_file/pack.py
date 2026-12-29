#!/usr/bin/env python3
"""The one file a player downloads: one_file.exe with a package (tools/make_package.py) behind it.

    python installer/one_file/pack.py <one_file.exe> <package folder> <out.exe>

Behind the program: a raw deflate stream of every file (the length of its name, its size, its name, its bytes), and 32 bytes that say
where it starts and what it adds up to (one_file.cpp, Tail). The same package always gives the same file.
Deps: Python 3.8+ standard library.
"""
import struct
import sys
import zlib
from pathlib import Path


def main():
    program, folder, out = (Path(a) for a in sys.argv[1:4])
    files = sorted(p for p in folder.rglob("*") if p.is_file())
    if not (folder / "Transformers Armada.exe").exists():
        sys.exit(f"{folder} is not a package")
    if (folder / "game").exists():
        sys.exit(f"{folder} has a game in it: a package for others has none")
    out.parent.mkdir(parents=True, exist_ok=True)
    pack = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    crc = whole = packed = 0
    with open(out, "wb") as f:
        f.write(program.read_bytes())

        def put(data):
            nonlocal crc, whole, packed
            crc, whole = zlib.crc32(data, crc), whole + len(data)
            part = pack.compress(data)
            packed += len(part)
            f.write(part)

        for p in files:
            name = p.relative_to(folder).as_posix().encode()
            data = p.read_bytes()
            put(struct.pack("<IQ", len(name), len(data)) + name)
            put(data)
        rest = pack.flush()
        packed += len(rest)
        f.write(rest + struct.pack("<8sQQII", b"TFAPACK1", packed, whole, crc, len(files)))
    print(f"{out}: {len(files)} files, {whole / 1e6:.0f} MB in {out.stat().st_size / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
