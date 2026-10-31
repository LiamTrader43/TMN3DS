"""LZ11 (the GBA BIOS's LZ77 variant, tex3ds's compression), as source/lz11.c decodes it: a header (0x11, the decoded
size in 24 bits; 0 there and 32 bits after for 16 MB or more), then groups of eight items under a flag byte (high bit
first): a literal byte, or a copy of 3 to 65808 bytes from 1 to 4096 back.

    compress(data) -> bytes, decompress(data) -> bytes"""

WINDOW = 4096
MIN_MATCH = 3
MAX_MATCH = 0x10110
CHAIN = 24  # (the most recent places a three-byte key was seen, tried for a match)


def _match_length(data, a, b, limit):
    """How many bytes from b repeat those from a (a < b; the copy may overlap), up to limit"""
    n = 0
    while n < limit:
        step = min(64, limit - n)
        if data[a + n:a + n + step] == data[b + n:b + n + step]:
            n += step
            continue
        while n < limit and data[a + n] == data[b + n]:
            n += 1
        return n
    return n


def compress(data):
    data = bytes(data)
    size = len(data)
    out = bytearray([0x11, size & 0xFF, (size >> 8) & 0xFF, (size >> 16) & 0xFF] if size < (1 << 24)
                    else [0x11, 0, 0, 0] + list(size.to_bytes(4, "little")))
    chains = {}
    i = 0

    def remember(pos):
        if pos + MIN_MATCH <= size:
            key = data[pos:pos + MIN_MATCH]
            c = chains.get(key)
            if c is None:
                chains[key] = [pos]
            else:
                c.append(pos)
                if len(c) > CHAIN * 2:
                    del c[:-CHAIN]

    while i < size:
        flag_at = len(out)
        out.append(0)
        flags = 0
        for bit in range(8):
            if i >= size:
                break
            limit = min(MAX_MATCH, size - i)
            best_len = best_disp = 0
            if i > 0 and limit >= MIN_MATCH and data[i] == data[i - 1]:  # (a run of the byte before: distance 1)
                run = data[i:i + limit]
                best_len = limit - len(run.lstrip(data[i - 1:i]))
                best_disp = 1
            if best_len < limit and limit >= MIN_MATCH:
                for p in reversed(chains.get(data[i:i + MIN_MATCH], ())[-CHAIN:]):
                    disp = i - p
                    if disp > WINDOW:
                        break
                    if disp == 1 or data[p + best_len:p + best_len + 1] != data[i + best_len:i + best_len + 1]:
                        continue
                    n = _match_length(data, p, i, limit)
                    if n > best_len:
                        best_len, best_disp = n, disp
                        if n == limit:
                            break
            if best_len >= MIN_MATCH:
                flags |= 0x80 >> bit
                d = best_disp - 1
                if best_len <= 16:
                    out += bytes([((best_len - 1) << 4) | (d >> 8), d & 0xFF])
                elif best_len <= 0x110:
                    n = best_len - 0x11
                    out += bytes([n >> 4, ((n & 0xF) << 4) | (d >> 8), d & 0xFF])
                else:
                    n = best_len - 0x111
                    out += bytes([0x10 | (n >> 12), (n >> 4) & 0xFF, ((n & 0xF) << 4) | (d >> 8), d & 0xFF])
                # (a run's inside isn't remembered: its first places will do)
                for k in range(i, i + (best_len if best_disp > 1 else min(best_len, MIN_MATCH))):
                    remember(k)
                i += best_len
            else:
                out.append(data[i])
                remember(i)
                i += 1
        out[flag_at] = flags
    return bytes(out)


def decompress(data):
    if not data or data[0] != 0x11:
        raise ValueError("not LZ11")
    size = data[1] | data[2] << 8 | data[3] << 16
    p = 4
    if size == 0:
        size = int.from_bytes(data[4:8], "little")
        p = 8
    out = bytearray()
    while len(out) < size:
        flags = data[p]
        p += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if not flags & (0x80 >> bit):
                out.append(data[p])
                p += 1
                continue
            b0 = data[p]
            if b0 >> 4 == 0:
                n = (((b0 & 0xF) << 4) | (data[p + 1] >> 4)) + 0x11
                d = (((data[p + 1] & 0xF) << 8) | data[p + 2]) + 1
                p += 3
            elif b0 >> 4 == 1:
                n = (((b0 & 0xF) << 12) | (data[p + 1] << 4) | (data[p + 2] >> 4)) + 0x111
                d = (((data[p + 2] & 0xF) << 8) | data[p + 3]) + 1
                p += 4
            else:
                n = (b0 >> 4) + 1
                d = (((b0 & 0xF) << 8) | data[p + 1]) + 1
                p += 2
            for _ in range(min(n, size - len(out))):
                out.append(out[-d])
    return bytes(out)
