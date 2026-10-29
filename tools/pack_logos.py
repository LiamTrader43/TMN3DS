"""Pack the logo screen's own content (LogoScreen: the logos before the opening video) for source/logos.c. Its animated
logos are animation sets the animations step packs already (anim/Global/Tribute, anim/Global/Dotemu); this packs the
rest:

  menu/NickelodeonLogo.t3x, .btn   Menu\\Logos\\Nickelodeon (an HD texture: drawn in a 1920-wide space at 0.65, so a
                                   quarter of that on the game's 480-wide screen), scaled down to that size (u16 width,
                                   u16 height in the .btn, as pack_buttons.py's)
  music/TributeLogoSFX.mus,        Global\\TributeLogoSFX and Global\\DotEmuLogoSFX (SoundEffect content of their own,
  music/DotEmuLogoSFX.mus          not the AudioManager's sounds): as music streams, played once at the sounds' volume

Usage:
    py tools/pack_logos.py <gameDir> <romfsDir>
"""
import os
import struct
import sys
import tempfile
import zlib

import numpy as np
from PIL import Image

import pack_sounds as ps
import xnb
from pack_buttons import save_glyph

LOGO = "Menu\\Logos\\Nickelodeon"
LOGO_SCALE = 0.65 * 480 / 1920  # (LogoInfo's scale, in the HD pass's 1920-wide space, on the 480-wide game screen)
SOUNDS = ["Global\\TributeLogoSFX", "Global\\DotEmuLogoSFX"]


def content(game_dir, path, ext):
    return os.path.join(game_dir, "Content", path.replace("\\", os.sep) + ext)


def scaled_logo(game_dir):
    """The logo at its size on the game's screen: resampled premultiplied (as the texture is, XNA's content), then
    unpremultiplied for the port's drawing (C2D blends straight alpha)."""
    img = xnb.load_texture(content(game_dir, LOGO, ".zxnb")).astype(np.float32) / 255
    h, w = img.shape[:2]
    size = (round(w * LOGO_SCALE), round(h * LOGO_SCALE))
    planes = [np.asarray(Image.fromarray(img[..., c]).resize(size, Image.LANCZOS)) for c in range(4)]
    out = np.clip(np.stack(planes, axis=-1), 0, 1)
    a = out[..., 3:4]
    rgb = np.where(a > 0, np.clip(out[..., :3] / np.maximum(a, 1e-6), 0, 1), 0)
    return np.round(np.concatenate([rgb, a], axis=-1) * 255).astype(np.uint8)


def sound_wav(game_dir, path, wav):
    """A SoundEffect .zxnb's PCM as a .wav (its WAVEFORMATEX and data, as XNA's SoundEffectReader reads them)"""
    data = zlib.decompressobj(-15).decompress(open(content(game_dir, path, ".zxnb"), "rb").read())
    if data[:3] != b"XNB":
        raise ValueError(f"{path}: not an XNB file")
    i = 10
    readers, i = xnb._read7(data, i)
    for _ in range(readers):
        n, i = xnb._read7(data, i)
        name = data[i:i + n].decode()
        i += n + 4
    if "SoundEffectReader" not in name:
        raise ValueError(f"{path}: not a sound effect ({name})")
    _, i = xnb._read7(data, i)  # shared resource count
    _, i = xnb._read7(data, i)  # type id of the primary object
    fmt_size, = struct.unpack_from("<i", data, i)
    fmt = data[i + 4:i + 4 + fmt_size]
    i += 4 + fmt_size
    size, = struct.unpack_from("<i", data, i)
    pcm = data[i + 4:i + 4 + size]
    with open(wav, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(pcm)) + b"WAVE")
        f.write(b"fmt " + struct.pack("<I", len(fmt)) + fmt)
        f.write(b"data" + struct.pack("<I", len(pcm)) + pcm)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    game_dir, romfs_dir = sys.argv[1:3]
    menu_dir = os.path.join(romfs_dir, "menu")
    os.makedirs(menu_dir, exist_ok=True)
    save_glyph(scaled_logo(game_dir), menu_dir, "NickelodeonLogo")
    os.makedirs(os.path.join(romfs_dir, "music"), exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        for path in SOUNDS:
            name = path.split("\\")[-1]
            wav = os.path.join(tmp, name + ".wav")
            sound_wav(game_dir, path, wav)
            size, _, n = ps.write_music(os.path.join(romfs_dir, "music", name + ".mus"), None, wav, tmp)
            print(f"music/{name}.mus: {n / ps.RATE:.1f} s, {size / 1024:.0f} KB", flush=True)


if __name__ == "__main__":
    main()
