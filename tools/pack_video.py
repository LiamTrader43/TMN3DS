"""Pack the opening video (GameSettings.OpeningVideoPath, Content/Videos/TMNT_GameIntro.mp4) for source/video.c.

Usage:
    py tools/pack_video.py <gameDir> <romfsDir>

video/TMNT_GameIntro.etc: its picture, 30 fps, fitted to the 3DS's top screen as VideoContext fits it to the game's (the
smaller scale: 1920x1080 to 400x225, centered, black above and below), every frame an ETC1 texture (the GPU's own
compressed format, tex3ds's: nothing to decode on the 3DS). The file: a header (include/video_format.h), then each frame's
400x240 as the GPU keeps it, 30 rows of 50 8x8 tiles (each four 4x4 ETC1 blocks), top row first: the first 50 tiles of
each of a 512-wide texture's first 30 tile rows. music/TMNT_GameIntro.mus: its sound, as the music streams
(pack_sounds.write_music; SOUND_CACHE caches it). Needs ffmpeg (FFMPEG, as pack_sounds finds it) and tex3ds.
"""
import os
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image

import pack_sounds as ps
from sheets import TEX3DS

VIDEO = "TMNT_GameIntro"
WIDTH, HEIGHT, FPS = 400, 240, 30
TEX_W, TEX_H = 512, 256  # (the texture the frames are drawn from; tex3ds encodes that size)
TILE_BYTES = 32          # (an 8x8 ETC1 tile: four 8-byte 4x4 blocks)
FRAME_BYTES = (WIDTH // 8) * (HEIGHT // 8) * TILE_BYTES
MAGIC, VERSION = b"TETC", 1
HEADER_BYTES = 32  # (VideoHeader: magic, then version, width, height, fps (u16), frame count, frame bytes (u32), reserved)
BATCH = 64
TEX3DS_AT_ONCE = 16  # (at most, fewer with fewer cores: each takes ~15 MB, and the build's other jobs run beside it)


def frames(src):
    """The source's frames at the 3DS's size and the video's rate, as HxWx3 RGB"""
    h = round(1080 * WIDTH / 1920)
    p = subprocess.Popen([ps.FFMPEG, "-loglevel", "error", "-i", src, "-an",
                          "-vf", "scale=%d:%d:flags=lanczos,pad=%d:%d:0:%d:black" % (WIDTH, h, WIDTH, HEIGHT, (HEIGHT - h) // 2),
                          "-r", str(FPS), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], stdout=subprocess.PIPE)
    n = WIDTH * HEIGHT * 3
    while True:
        b = p.stdout.read(n)
        if len(b) < n:
            break
        yield np.frombuffer(b, np.uint8).reshape(HEIGHT, WIDTH, 3)
    if p.wait() != 0:
        raise SystemExit("ffmpeg failed on " + src)


def etc1(img, tmp, i):
    """One frame's tiles (FRAME_BYTES): tex3ds's ETC1 of it at the top left of a TEX_W x TEX_H texture, cut down"""
    canvas = np.zeros((TEX_H, TEX_W, 3), np.uint8)
    canvas[:HEIGHT, :WIDTH] = img
    png, raw = os.path.join(tmp, "f%05d.png" % i), os.path.join(tmp, "f%05d.bin" % i)
    Image.fromarray(canvas).save(png)
    subprocess.run([TEX3DS, "-f", "etc1", "-r", "-z", "none", "-o", raw, png], check=True, stdout=subprocess.DEVNULL)
    tex = open(raw, "rb").read()[-(TEX_W * TEX_H // 2):]  # (after its 4-byte header)
    os.remove(png)
    os.remove(raw)
    row = (TEX_W // 8) * TILE_BYTES
    return b"".join(tex[r * row:r * row + (WIDTH // 8) * TILE_BYTES] for r in range(HEIGHT // 8))


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    game_dir, romfs_dir = sys.argv[1:3]
    src = os.path.join(game_dir, "Content", "Videos", VIDEO + ".mp4")
    os.makedirs(os.path.join(romfs_dir, "video"), exist_ok=True)
    out = os.path.join(romfs_dir, "video", VIDEO + ".etc")
    tmp_out = "%s.%d.tmp" % (out, os.getpid())
    count = 0
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(min(os.cpu_count() or 4, TEX3DS_AT_ONCE)) as pool, \
            open(tmp_out, "wb") as o:
        o.write(bytes(HEADER_BYTES))  # (the header once the frames are counted)
        batch = []
        for f in frames(src):  # (a batch at a time: not every frame in memory at once)
            batch.append(f)
            if len(batch) == BATCH:
                o.writelines(pool.map(etc1, batch, [tmp] * len(batch), range(count, count + len(batch))))
                count += len(batch)
                batch = []
        o.writelines(pool.map(etc1, batch, [tmp] * len(batch), range(count, count + len(batch))))
        count += len(batch)
        o.seek(0)
        o.write(MAGIC + struct.pack("<HHHHII", VERSION, WIDTH, HEIGHT, FPS, count, FRAME_BYTES))
    os.replace(tmp_out, out)
    old = os.path.join(romfs_dir, "video", VIDEO + ".m1v")  # (the MPEG-1 one it replaced)
    if os.path.exists(old):
        os.remove(old)
    print(f"video/{VIDEO}.etc: {count} frames, {WIDTH}x{HEIGHT} at {FPS} fps, {os.path.getsize(out) / 1048576:.1f} MB",
          flush=True)
    os.makedirs(os.path.join(romfs_dir, "music"), exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        size, _, n = ps.write_music(os.path.join(romfs_dir, "music", VIDEO + ".mus"), None, src, tmp)
    print(f"music/{VIDEO}.mus: {n / ps.RATE:.0f} s, {size / 1048576:.2f} MB", flush=True)


if __name__ == "__main__":
    main()
