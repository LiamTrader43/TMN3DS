"""Pack the opening video (GameSettings.OpeningVideoPath, Content/Videos/TMNT_GameIntro.mp4) for source/video.c.

Usage:
    py tools/pack_video.py <gameDir> <romfsDir>

video/TMNT_GameIntro.m1v: its picture as an MPEG-1 video stream (decoded by pl_mpeg), 30 fps, fitted to the 3DS's top
screen as VideoContext fits it to the game's (the smaller scale: 1920x1080 to 400x225, centered, black above and
below). music/TMNT_GameIntro.mus: its sound, as the music streams (pack_sounds.write_music; SOUND_CACHE caches it).
Needs ffmpeg (FFMPEG, as pack_sounds finds it).
"""
import os
import subprocess
import sys
import tempfile

import pack_sounds as ps

VIDEO = "TMNT_GameIntro"
WIDTH, HEIGHT, FPS = 400, 240, 30
QUALITY = 6  # (mpeg1video's -q:v: 1 best, 31 worst)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    game_dir, romfs_dir = sys.argv[1:3]
    src = os.path.join(game_dir, "Content", "Videos", VIDEO + ".mp4")
    h = round(1080 * WIDTH / 1920)
    os.makedirs(os.path.join(romfs_dir, "video"), exist_ok=True)
    out = os.path.join(romfs_dir, "video", VIDEO + ".m1v")
    tmp_out = "%s.%d.tmp" % (out, os.getpid())
    subprocess.run([ps.FFMPEG, "-y", "-loglevel", "error", "-i", src, "-an",
                    "-vf", "scale=%d:%d:flags=lanczos,pad=%d:%d:0:%d:black" % (WIDTH, h, WIDTH, HEIGHT, (HEIGHT - h) // 2),
                    "-r", str(FPS), "-c:v", "mpeg1video", "-q:v", str(QUALITY), "-f", "mpeg1video", tmp_out], check=True)
    os.replace(tmp_out, out)
    print(f"video/{VIDEO}.m1v: {WIDTH}x{HEIGHT} at {FPS} fps, {os.path.getsize(out) / 1048576:.2f} MB", flush=True)
    os.makedirs(os.path.join(romfs_dir, "music"), exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        size, _, n = ps.write_music(os.path.join(romfs_dir, "music", VIDEO + ".mus"), None, src, tmp)
    print(f"music/{VIDEO}.mus: {n / ps.RATE:.0f} s, {size / 1048576:.2f} MB", flush=True)


if __name__ == "__main__":
    main()
