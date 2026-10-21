"""Shared sprite-sheet packing for the TMN3DS data packers.

Images are trimmed, deduplicated, split into pieces that fit a 3DS texture, skyline-packed into sheets and
converted to .t3x with tex3ds. Each placed piece records where it is drawn relative to its owner's origin.
"""
import hashlib
import os
import struct
import subprocess

import numpy as np
from PIL import Image

MAX_TEX = 1024
PAD = 1


def find_tex3ds():
    if os.environ.get("TEX3DS"):
        return os.environ["TEX3DS"]
    # DEVKITPRO is often an MSYS path like /opt/devkitpro that native Windows Python can't use.
    for root in (os.environ.get("DEVKITPRO", ""), r"C:\devkitPro", "/opt/devkitpro"):
        for exe in ("tex3ds.exe", "tex3ds"):
            path = os.path.join(root, "tools", "bin", exe)
            if root and os.path.isfile(path):
                return path
    return "tex3ds"


TEX3DS = find_tex3ds()

# tex3ds silently falls back to another format for names it doesn't know (e.g. "rgb5a1" gave RGB888 with
# no alpha), so only allow names known to be right.
SHEET_FORMATS = {"rgba8", "rgba5551", "l8", "a8", "rgba4"}


def convert_sheet(png, t3x, fmt):
    if fmt not in SHEET_FORMATS:
        raise ValueError(f"unsupported sheet format {fmt}")
    subprocess.run([TEX3DS, "-f", fmt, "-z", "auto", "-o", t3x, png], check=True, stdout=subprocess.DEVNULL)


class Strings:
    """NUL-terminated string blob with deduplicated offsets."""

    def __init__(self):
        self.blob = bytearray()
        self.index = {}

    def add(self, s):
        s = s or ""
        if s not in self.index:
            self.index[s] = len(self.blob)
            self.blob += s.encode("utf8") + b"\0"
        return self.index[s]


def trim(img):
    """Crop fully transparent borders. Returns (cropped, dx, dy) or None if nothing is visible.

    img is HxWx4 RGBA, or HxW palette indices where 0 is transparent."""
    alpha = img[..., 3] if img.ndim == 3 else img
    rows = np.flatnonzero(alpha.any(axis=1))
    if rows.size == 0:
        return None
    cols = np.flatnonzero(alpha.any(axis=0))
    y0, y1, x0, x1 = rows[0], rows[-1] + 1, cols[0], cols[-1] + 1
    return img[y0:y1, x0:x1], int(x0), int(y0)


def split(img, dx, dy):
    """Split an image into tiles that fit in a 3DS texture."""
    h, w = img.shape[:2]
    lim = MAX_TEX - 2 * PAD
    for ty in range(0, h, lim):
        for tx in range(0, w, lim):
            yield img[ty:ty + lim, tx:tx + lim], dx + tx, dy + ty


def cover(img, n):
    """Rectangles (x, y, w, h) covering an image's visible pixels: its non-empty n x n cells, as runs along each
    cell row merged downward while they stay the same, each cropped to what it holds. Sparse images (effects:
    lightning, speed lines, sparks) keep a fraction of their area."""
    alpha = (img[..., 3] if img.ndim == 3 else img) > 0
    h, w = alpha.shape
    rows, cols = -(-h // n), -(-w // n)
    padded = np.zeros((rows * n, cols * n), bool)
    padded[:h, :w] = alpha
    occupied = padded.reshape(rows, n, cols, n).any(axis=(1, 3))
    spans, open_spans = [], {}
    for r in range(rows):
        runs, c = [], 0
        while c < cols:
            if occupied[r, c]:
                start = c
                while c < cols and occupied[r, c]:
                    c += 1
                runs.append((start, c))
            else:
                c += 1
        still_open = {run: open_spans.pop(run, r) for run in runs}
        spans += [(run, r0, r) for run, r0 in open_spans.items()]
        open_spans = still_open
    spans += [(run, r0, rows) for run, r0 in open_spans.items()]
    rects = []
    for (c0, c1), r0, r1 in spans:
        ys, xs = np.nonzero(alpha[r0 * n:r1 * n, c0 * n:c1 * n])
        rects.append((c0 * n + int(xs.min()), r0 * n + int(ys.min()), int(xs.max() - xs.min()) + 1,
                      int(ys.max() - ys.min()) + 1))
    return rects


def pow2(n):
    p = 8
    while p < n:
        p *= 2
    return p


class Skyline:
    """Bottom-left skyline packing of rectangles into a w x h bin."""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.segs = [[0, 0, w]]  # [x, y, width], left to right

    def find(self, w, h):
        """The best spot for a w x h rectangle (lowest top, then leftmost): (top, x, y, index) or None."""
        best = None
        segs = self.segs
        for i in range(len(segs)):
            x = segs[i][0]
            if x + w > self.w:
                break
            y, left, j = 0, w, i
            while left > 0:
                y = max(y, segs[j][1])
                left -= segs[j][2]
                j += 1
            if y + h <= self.h and (best is None or (y + h, x) < best[:2]):
                best = (y + h, x, y, i)
        return best

    def place(self, spot, w, h):
        _, x, y, i = spot
        segs = self.segs
        new = [x, y + h, w]
        j, end = i, x + w
        while j < len(segs) and segs[j][0] < end:
            j += 1
        tail = segs[j - 1]
        rest = tail[0] + tail[2] - end
        segs[i:j] = [new] + ([[end, tail[1], rest]] if rest > 0 else [])
        # merge neighbours at the same height
        k = 0
        while k < len(segs) - 1:
            if segs[k][1] == segs[k + 1][1]:
                segs[k][2] += segs[k + 1][2]
                del segs[k + 1]
            else:
                k += 1


def _pack_greedy(items, w, h):
    """Pack what fits of (key, h, w) items into one w x h sheet, in order: ({key: (x, y)}, the items left)."""
    sky = Skyline(w - PAD, h - PAD)
    out, rest = {}, []
    for key, ih, iw in items:
        spot = sky.find(iw + PAD, ih + PAD)
        if spot is None:
            rest.append((key, ih, iw))
            continue
        sky.place(spot, iw + PAD, ih + PAD)
        out[key] = (spot[1] + PAD, spot[2] + PAD)
    return out, rest


SIZES = sorted(((1 << a, 1 << b) for a in range(3, 11) for b in range(3, 11)), key=lambda s: (s[0] * s[1], -s[0]))
SPLIT_FILL = 0.8          # (a sheet less full than this is tried as two)
SPLIT_MIN_SAVING = 65536  # (texels: worth a texture more)


def _split_two(items, area):
    """A sheet's (key, h, w) items as two smaller sheets, if that's at least SPLIT_MIN_SAVING texels smaller than
    `area`: [(layout, w, h), (layout, w, h)], else None. The first is the biggest of the sizes under `area` it can
    fill, the second the smallest that holds the rest."""
    best = None
    for aw, ah in SIZES:
        if aw * ah >= area or aw * ah < area // 4:
            continue
        first, rest = _pack_greedy(items, aw, ah)
        if not rest or not first:
            continue
        need = sum((w + PAD) * (h + PAD) for _, h, w in rest)
        for bw, bh in SIZES:
            if bw * bh < need:
                continue
            if aw * ah + bw * bh >= (best[0] if best else area - SPLIT_MIN_SAVING + 1):
                break
            second = _pack_run(rest, bw, bh)
            if second:
                best = (aw * ah + bw * bh, [(first, aw, ah), (second, bw, bh)])
                break
    return best[1] if best else None


def _pack_run(items, w, h):
    """Pack (key, h, w) items into one w x h sheet: {key: (x, y)}, or None if they don't all fit."""
    sky = Skyline(w - PAD, h - PAD)
    out = {}
    for key, ih, iw in items:
        spot = sky.find(iw + PAD, ih + PAD)
        if spot is None:
            return None
        sky.place(spot, iw + PAD, ih + PAD)
        out[key] = (spot[1] + PAD, spot[2] + PAD)
    return out


def shelf_pack(images, sheet_per_group=False, split=True):
    """Place (key, h, w, group) images into sheets, a group's images together (tallest first within it);
    sheet_per_group: each group on sheets of its own; split: a mostly empty sheet may become two smaller ones (not
    for a single-sheet user, as a font). Returns ({key: (sheet, x, y)}, [(w, h) per sheet]).

    Skyline packing, one transparent texel between images and at the sheet's left and top (and right and bottom
    of each image), then each sheet shrunk to the smallest power-of-two size its images fit. A set with several
    groups fills one sheet at a time so a group's images stay together; one group fills any sheet with room."""
    ordered = sorted(images, key=lambda t: (t[3], -t[1], -t[2]))
    groups = {g for *_, g in ordered}
    sheets = []  # [Skyline, [(key, h, w)]]
    group = None
    for key, h, w, g in ordered:
        if sheet_per_group and g != group:
            sheets.append([Skyline(MAX_TEX - PAD, MAX_TEX - PAD), []])
        group = g
        spot, target = None, None
        candidates = sheets if len(groups) == 1 else sheets[-1:]
        for s in candidates:
            spot = s[0].find(w + PAD, h + PAD)
            if spot:
                target = s
                break
        if spot is None:
            target = [Skyline(MAX_TEX - PAD, MAX_TEX - PAD), []]
            sheets.append(target)
            spot = target[0].find(w + PAD, h + PAD)
        target[0].place(spot, w + PAD, h + PAD)
        target[1].append((key, h, w, spot[1] + PAD, spot[2] + PAD))
    placed, sizes = {}, []
    for _, items in sheets:
        used_w = pow2(max(x + w + PAD for _, h, w, x, y in items))
        used_h = pow2(max(y + h + PAD for _, h, w, x, y in items))
        layout = {key: (x, y) for key, h, w, x, y in items}
        need = sum((w + PAD) * (h + PAD) for _, h, w, *_ in items)
        # A smaller sheet, if a fresh packing fits them (most often the last one)
        for cw, ch in sorted(((1 << a, 1 << b) for a in range(3, 11) for b in range(3, 11)),
                             key=lambda s: (s[0] * s[1], -s[0])):
            if cw * ch >= used_w * used_h:
                break
            if cw * ch < need:
                continue
            got = _pack_run([(key, h, w) for key, h, w, *_ in items], cw, ch)
            if got:
                layout, used_w, used_h = got, cw, ch
                break
        # Mostly empty (most often the last): as two smaller sheets, if that's smaller
        if split and need < SPLIT_FILL * used_w * used_h:
            two = _split_two([(key, h, w) for key, h, w, *_ in items], used_w * used_h)
            if two:
                for part, pw, ph in two:
                    for key, xy in part.items():
                        placed[key] = (len(sizes), *xy)
                    sizes.append((pw, ph))
                continue
        for key, xy in layout.items():
            placed[key] = (len(sizes), *xy)
        sizes.append((used_w, used_h))
    return placed, sizes


class Atlas:
    """Collects images for one output file and packs them into sheets.

    indexed=True means images are HxW palette indices (0 = transparent) written as L8 sheets; otherwise
    they are RGBA, written as RGBA5551, or RGBA8 for images with partial alpha."""

    def __init__(self, indexed=False, sheet_per_group=False, apart=()):
        self.indexed = indexed
        self.sheet_per_group = sheet_per_group
        self.apart = set(apart)  # (groups packed on sheets of their own, after the others: rarely drawn ones)
        self.unique = {}   # content hash -> (pixels, translucent, group)
        self.layout = {}   # content hash -> (sheet, x, y)
        self.sheet_files = []

    def add(self, img, off_x, off_y, group=0, cell=0):
        """Add an image drawn with its top-left at (off_x, off_y). Returns a list of (key, x, y) pieces.
        Images of the same group are packed next to each other (an image already added keeps its group).
        cell > 0 cuts the image into the rectangles of cover(img, cell) (drawn as separate pieces)."""
        t = trim(img)
        if t is None:
            return []
        img, dx, dy = t
        parts = [(img, 0, 0)]
        if cell:
            parts = [(img[y:y + h, x:x + w], x, y) for x, y, w, h in cover(img, cell)]
        tiles = [tile for part, x, y in parts for tile in split(part, off_x + dx + x, off_y + dy + y)]
        pieces = []
        for tile, px, py in tiles:
            tile = np.array(tile)
            translucent = False
            if tile.ndim == 3:
                a = tile[..., 3]
                tile[a == 0] = 0
                translucent = bool(((a > 0) & (a < 255)).any())
            key = hashlib.sha1(tile.tobytes() + struct.pack("<2i", *tile.shape[:2])).digest()
            self.unique.setdefault(key, (tile, translucent, group))
            pieces.append((key, px, py))
        return pieces

    def _pack(self, group):
        """shelf_pack, the apart groups' images on sheets of their own after the others'"""
        main = [t for t in group if t[3] not in self.apart]
        rest = [t for t in group if t[3] in self.apart]
        placed, sizes = shelf_pack(main, self.sheet_per_group) if main else ({}, [])
        if rest:
            p2, s2 = shelf_pack(rest, self.sheet_per_group)
            placed.update({k: (s + len(sizes), x, y) for k, (s, x, y) in p2.items()})
            sizes = sizes + s2
        return placed, sizes

    def write(self, romfs_dir, rel_prefix):
        """Pack and convert sheets to <romfs_dir>/<rel_prefix>_<n>.t3x. Returns their romfs-relative paths."""
        for translucent in (False, True):
            group = [(k, img.shape[0], img.shape[1], g) for k, (img, tr, g) in self.unique.items() if tr == translucent]
            if not group:
                continue
            placed, sizes = self._pack(group)
            first = len(self.sheet_files)
            channels = () if self.indexed else (4,)
            canvases = [np.zeros((h, w) + channels, np.uint8) for w, h in sizes]
            for k, (s, x, y) in placed.items():
                img = self.unique[k][0]
                canvases[s][y:y + img.shape[0], x:x + img.shape[1]] = img
                self.layout[k] = (first + s, x, y)
            for i, canvas in enumerate(canvases):
                rel = f"{rel_prefix}_{first + i}.t3x"
                png = os.path.join(romfs_dir, rel[:-4] + ".png")
                os.makedirs(os.path.dirname(png), exist_ok=True)
                if self.indexed:
                    # tex3ds L8 takes luminance; a gray image keeps index values exact.
                    Image.fromarray(np.stack([canvas] * 3, axis=-1)).save(png)
                    fmt = "l8"
                else:
                    Image.fromarray(canvas).save(png)
                    fmt = "rgba8" if translucent else "rgba5551"
                convert_sheet(png, os.path.join(romfs_dir, rel), fmt)
                if not os.environ.get("KEEP_PNG"):
                    os.remove(png)
                self.sheet_files.append(rel)
        return self.sheet_files

    def sheet_area(self):
        """Texels of the sheets write() would make (without making them)."""
        total = 0
        for translucent in (False, True):
            group = [(k, img.shape[0], img.shape[1], g) for k, (img, tr, g) in self.unique.items() if tr == translucent]
            if group:
                total += sum(w * h for w, h in self._pack(group)[1])
        return total

    def piece(self, key, off_x, off_y):
        """TanmPiece-compatible tuple (sheet, x, y, w, h, offX, offY) for a placed piece."""
        s, x, y = self.layout[key]
        img = self.unique[key][0]
        return s, x, y, img.shape[1], img.shape[0], off_x, off_y

    def pixels(self):
        return sum(img.shape[0] * img.shape[1] for img, *_ in self.unique.values())
