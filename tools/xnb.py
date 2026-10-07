"""Minimal reader for the game's .zxnb files (raw-deflate-wrapped XNA Texture2D, SurfaceFormat.Color only)."""
import struct
import zlib

import numpy as np


def _read7(b, i):
    r = s = 0
    while True:
        c = b[i]
        i += 1
        r |= (c & 0x7F) << s
        s += 7
        if not c & 0x80:
            return r, i


def load_texture(path):
    """Return an HxWx4 uint8 RGBA array for the top mip of a .zxnb/.xnb texture."""
    data = open(path, "rb").read()
    if path.endswith(".zxnb"):
        data = zlib.decompressobj(-15).decompress(data)
    if data[:3] != b"XNB":
        raise ValueError(f"{path}: not an XNB file")
    i = 10
    reader_count, i = _read7(data, i)
    for _ in range(reader_count):
        n, i = _read7(data, i)
        name = data[i:i + n].decode()
        i += n + 4
    if "Texture2DReader" not in name:
        raise ValueError(f"{path}: not a texture ({name})")
    _, i = _read7(data, i)  # shared resource count
    _, i = _read7(data, i)  # type id of the primary object
    fmt, w, h, _mips = struct.unpack_from("<iiii", data, i)
    i += 16
    if fmt != 0:
        raise ValueError(f"{path}: unsupported surface format {fmt}")
    size, = struct.unpack_from("<i", data, i)
    i += 4
    return np.frombuffer(data, np.uint8, size, i).reshape(h, w, 4)
