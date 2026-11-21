"""Make tools/cia/banner.cgfx, the HOME Menu banner's model, from tools/cia/banner.png: bannertool's own CGFX with the
texture in RGB565 instead of RGBA4. From a PNG, bannertool keeps only the top 4 bits of each channel (16 shades,
always rounded down), which bands the dark background and its soft shadows into blotches on the console. RGB565 is
the same size (16 bits a pixel), so nothing else in the CGFX moves. build_cia.sh gives the result to bannertool
(-ci), which compresses it into the banner as it does its own. Run it again when banner.png changes.

Usage:
    py tools/cia/make_banner_cgfx.py
"""
import os
import struct
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import lz11  # noqa: E402

BANNERTOOL = "C:/devkitPro/tools/bin/bannertool.exe"
W, H = 256, 128
# (the texture's fields, from its TXOB: GL format and type, then the PICA format)
GL_RGBA_NATIVE_DMP, GL_RGB_NATIVE_DMP = 0x6752, 0x6754
GL_UNSIGNED_SHORT_4_4_4_4, GL_UNSIGNED_SHORT_5_6_5 = 0x8033, 0x8363
PICA_RGB565, PICA_RGBA4 = 3, 4


def bannertool_cgfx(png, wav):
    """The CGFX bannertool makes from the PNG (taken out of its .bnr: the CBMD's common CGFX, LZ11)."""
    with tempfile.TemporaryDirectory() as tmp:
        bnr = os.path.join(tmp, "banner.bnr")
        subprocess.run([BANNERTOOL, "makebanner", "-i", png, "-a", wav, "-o", bnr], check=True,
                       stdout=subprocess.DEVNULL)
        data = open(bnr, "rb").read()
    assert data[:4] == b"CBMD"
    return bytearray(lz11.decompress(data[struct.unpack_from("<I", data, 0x8)[0]:]))


def texture(cgfx):
    """The offset of the banner's image texture (TXOB, 256x128)."""
    i = cgfx.find(b"TXOB")
    while i >= 0:
        t = i - 4
        if struct.unpack_from("<I", cgfx, t)[0] == 0x20000011 and struct.unpack_from("<II", cgfx, t + 0x18) == (H, W):
            return t
        i = cgfx.find(b"TXOB", i + 4)
    raise ValueError("no 256x128 image texture in bannertool's CGFX")


def rgb565_tiles(img):
    """The image as the GPU reads an RGB565 texture: 8x8 tiles left to right, top row of tiles first, the pixels of
    a tile in Morton (Z) order, each pixel little-endian with red in the top 5 bits."""
    a = np.asarray(img.convert("RGB"), dtype=np.uint32)
    r = (a[:, :, 0] * 31 + 127) // 255
    g = (a[:, :, 1] * 63 + 127) // 255
    b = (a[:, :, 2] * 31 + 127) // 255
    px = (r << 11 | g << 5 | b).astype("<u2")
    order = []
    for i in range(64):
        x = sum(((i >> (2 * k)) & 1) << k for k in range(3))
        y = sum(((i >> (2 * k + 1)) & 1) << k for k in range(3))
        order.append((y, x))
    ys, xs = np.array(order).T
    tiles = px.reshape(H // 8, 8, W // 8, 8).transpose(0, 2, 1, 3)    # (tile row, tile col, y, x)
    return tiles[:, :, ys, xs].tobytes()


def main():
    png, wav, out = (os.path.join(HERE, n) for n in ("banner.png", "banner.wav", "banner.cgfx"))
    img = Image.open(png)
    assert img.size == (W, H), "banner.png must be 256x128"
    cgfx = bannertool_cgfx(png, wav)
    t = texture(cgfx)
    gl_format, gl_type = struct.unpack_from("<II", cgfx, t + 0x20)
    pica, size, rel, bpp = (struct.unpack_from("<I", cgfx, t + o)[0] for o in (0x34, 0x44, 0x48, 0x50))
    assert (gl_format, gl_type, pica, size, bpp) == (GL_RGBA_NATIVE_DMP, GL_UNSIGNED_SHORT_4_4_4_4, PICA_RGBA4,
                                                     W * H * 2, 16), "bannertool's texture isn't RGBA4 any more"
    data = t + 0x48 + rel
    struct.pack_into("<II", cgfx, t + 0x20, GL_RGB_NATIVE_DMP, GL_UNSIGNED_SHORT_5_6_5)
    struct.pack_into("<I", cgfx, t + 0x34, PICA_RGB565)
    cgfx[data:data + size] = rgb565_tiles(img)
    open(out, "wb").write(cgfx)
    print("wrote %s (%d bytes, texture RGB565)" % (out, len(cgfx)))


if __name__ == "__main__":
    main()
