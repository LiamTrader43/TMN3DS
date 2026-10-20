"""Put a playtest's last screenshots side by side (Azahar's top screen only, half size) in one image.

Usage:
    py tools/playtest/grid.py <shotDir> [count=3] [out=<shotDir>/grid.png]
"""
import glob
import os
import sys

from PIL import Image

TOP = (88, 64, 870, 533)  # (the top screen inside Azahar's window, at its default size)


def main():
    d = sys.argv[1]
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 3
    out = sys.argv[3] if len(sys.argv) > 3 else os.path.join(d, "grid.png")
    shots = sorted(glob.glob(os.path.join(d, "shot_*.png")))[-n:]
    if not shots:
        sys.exit("no screenshots in " + d)
    w, h = (TOP[2] - TOP[0]) // 2, (TOP[3] - TOP[1]) // 2
    grid = Image.new("RGB", (w * len(shots), h))
    for i, s in enumerate(shots):
        grid.paste(Image.open(s).crop(TOP).resize((w, h)), (i * w, 0))
    grid.save(out)
    print(out, [os.path.basename(s) for s in shots])


if __name__ == "__main__":
    main()
