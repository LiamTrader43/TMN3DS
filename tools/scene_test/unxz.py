"""Unpacks an .xz recording to stdout for scene_test (the recordings in extracted/scene are kept xz-compressed: they
shrink about 200 times): first its unpacked size, 8 bytes little-endian (read from the file's index, so scene_test
allocates once), then the data.

    py tools/scene_test/unxz.py <file.xz>          (scene_test runs it itself for a .scn or .rng it finds only as .xz)
    py tools/scene_test/unxz.py --pack <files...>  (compresses each file to <file>.xz, checks it unpacks to the same
                                                    bytes, then deletes the original)
"""
import hashlib
import lzma
import os
import shutil
import struct
import sys


def varint(b, i):
    """An xz multibyte integer at b[i]: (value, next index)"""
    v = s = 0
    while True:
        c = b[i]
        i += 1
        v |= (c & 0x7F) << s
        s += 7
        if not c & 0x80:
            return v, i


def unpacked_size(path):
    """The sum of the streams' blocks' uncompressed sizes, from each stream's index (the file's end backwards)"""
    total = 0
    with open(path, "rb") as f:
        f.seek(0, os.SEEK_END)
        end = f.tell()
        while end > 0:
            while end >= 4:  # (stream padding: zero words)
                f.seek(end - 4)
                if f.read(4) != b"\0\0\0\0":
                    break
                end -= 4
            f.seek(end - 12)
            footer = f.read(12)
            if footer[10:12] != b"YZ":
                raise ValueError("not an xz file: " + path)
            index_size = (struct.unpack_from("<I", footer, 4)[0] + 1) * 4
            f.seek(end - 12 - index_size)
            index = f.read(index_size)
            count, i = varint(index, 1)
            unpadded = 0
            for _ in range(count):
                u, i = varint(index, i)
                n, i = varint(index, i)
                unpadded += (u + 3) & ~3
                total += n
            end -= 12 + index_size + unpadded + 12  # (the stream's footer, index, blocks and header)
    return total


def pack(path):
    with open(path, "rb") as src, lzma.open(path + ".xz", "wb", preset=1) as dst:
        shutil.copyfileobj(src, dst, 1 << 22)
    h1, h2 = hashlib.sha256(), hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 22), b""):
            h1.update(chunk)
    with lzma.open(path + ".xz", "rb") as f:
        for chunk in iter(lambda: f.read(1 << 22), b""):
            h2.update(chunk)
    if h1.digest() != h2.digest() or unpacked_size(path + ".xz") != os.path.getsize(path):
        os.remove(path + ".xz")
        raise RuntimeError("the packed copy differs: " + path)
    before, after = os.path.getsize(path), os.path.getsize(path + ".xz")
    os.remove(path)
    return before, after


def main():
    if sys.argv[1] == "--pack":
        for p in sys.argv[2:]:
            before, after = pack(p)
            print("%s: %.1f MB -> %.2f MB" % (p, before / 1e6, after / 1e6), flush=True)
        return
    out = sys.stdout.buffer
    out.write(struct.pack("<Q", unpacked_size(sys.argv[1])))
    with lzma.open(sys.argv[1], "rb") as f:
        shutil.copyfileobj(f, out, 1 << 22)
    out.flush()


if __name__ == "__main__":
    main()
