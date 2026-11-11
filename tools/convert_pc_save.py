"""Makes the 3DS port's save (story.sav) from a PC save of Shredder's Revenge (GameSave.sav, the game's SaveGame): story
progress, power levels, side missions, survival, achievements and stats. One way: the new file replaces the 3DS's
progress, and nothing is merged with it.

The save's encryption settings are read from the player's own ParisEngine.dll, so the game has to be installed.

Usage:
    py tools/convert_pc_save.py [GameSave.sav] [-o story.sav] [--game <gameDir>] [--force]

With no save named, it takes the newest one in Steam Cloud's folder or Documents. Copy the result to the SD card as
3ds/TMN3DS/story.sav.
"""
import argparse
import glob
import hashlib
import os
import struct
import sys
import zlib

STEAM_APP_ID = "1361510"
PC_SAVE_VERSION = 16  # (SaveGame.SAVEGAME_CURRENTVERSION)

# source/save.h
SAVE_VERSION = 4
SAVE_MAX_HEROES = 16
SAVE_MAX_LEVELS = 20
SAVE_MAX_IDS = 16
SAVE_NAME_LEN = 16
SAVE_MAX_ACHIEVEMENTS = 32
SAVE_MAX_STATS = 16
SAVE_SURVIVAL_DIMENSIONS = 6
SAVE_SIZE = 17392  # (sizeof(SaveGame))

# source/achievements.h's order (AchievementID, then StatID)
ACHIEVEMENTS = ["SpecialReport", "PipedPieper", "Buffoons", "EmpireStrikes", "WhosGoingTo", "CompleteSeason",
                "CompleteCast", "ClassicCouch", "LikeTheOldDays", "MasterOfOne", "MostFearsome", "Teamwork",
                "KindBrother", "SharingIsCaring", "BiggestFan", "Multitasker", "BewareLawbreakers", "Elephant",
                "Ineffective", "ButtonMasher", "AB", "Mode7", "Cowabunga", "ComeOn", "WhoNeedsADock", "PizzaTime",
                "AntiqueStore", "NoNeedMutagen", "GettingAlong", "ReturnSender"]
STATS = ["STAT_TIMEPLAYED", "STAT_NB_DEATH", "STAT_NB_PIZZAS_EATEN", "STAT_NB_BREAKABLES_DESTROYED",
         "STAT_NB_ENEMIES_TOSSED_AT_SCREEN", "STAT_NB_CAMEOS_FREED", "STAT_NB_ENDINGS_VIEWED",
         "STAT_NB_KICKFLIPS_ON_CHEAPSKATE", "STAT_NB_PROJECTILES_DEFLECTED", "STAT_NB_HEROES_MAXED_OUT",
         "STAT_NB_COLLECTIBLE_PICKED_UP", "STAT_NB_TEAM_ATTACKS_PERFORMED", "STAT_NB_SIDEMISSIONS_COMPLETED"]
STAT_TYPE_INT, STAT_TYPE_FLOAT = 0, 1
DIFFICULTIES = ["Easy", "Normal", "Hard"]


class ConvertError(Exception):
    pass


# ---- The encryption: AES-256 CBC, the key from .NET's PasswordDeriveBytes

def string_heap(dll):
    """A .NET assembly's user strings (its #US heap), in order"""
    pe = struct.unpack_from("<I", dll, 0x3C)[0]
    coff = pe + 4
    sections, optional_size = struct.unpack_from("<H", dll, coff + 2)[0], struct.unpack_from("<H", dll, coff + 16)[0]
    optional = coff + 20
    directories = optional + (112 if struct.unpack_from("<H", dll, optional)[0] == 0x20B else 96)
    table = [struct.unpack_from("<IIII", dll, optional + optional_size + 40 * i + 8) for i in range(sections)]

    def offset(rva):
        for virtual_size, virtual_address, raw_size, raw_pointer in table:
            if virtual_address <= rva < virtual_address + max(virtual_size, raw_size):
                return rva - virtual_address + raw_pointer
        raise ConvertError("not a .NET assembly")

    clr = struct.unpack_from("<I", dll, directories + 14 * 8)[0]
    metadata = offset(struct.unpack_from("<I", dll, offset(clr) + 8)[0])
    if dll[metadata:metadata + 4] != b"BSJB":
        raise ConvertError("not a .NET assembly")
    p = metadata + 16 + struct.unpack_from("<I", dll, metadata + 12)[0]
    streams = struct.unpack_from("<H", dll, p + 2)[0]
    p += 4
    heap = None
    for _ in range(streams):
        stream_offset, size = struct.unpack_from("<II", dll, p)
        name = dll[p + 8:dll.index(b"\0", p + 8)]
        p += 8 + ((len(name) + 4) & ~3)
        if name == b"#US":
            heap = (metadata + stream_offset, size)
    if not heap:
        raise ConvertError("the assembly has no strings")
    start, size = heap
    strings, i = [], 1
    while i < size:
        c = dll[start + i]
        if c < 0x80:
            length, i = c, i + 1
        elif c < 0xC0:
            length, i = ((c & 0x3F) << 8) | dll[start + i + 1], i + 2
        else:
            length, i = struct.unpack_from(">I", dll, start + i)[0] & 0x1FFFFFFF, i + 4
        if length:
            strings.append(dll[start + i:start + i + length - 1].decode("utf-16-le", "replace"))
            i += length
    return strings


def save_key(game_dir):
    """The AES key and IV of the game's saves (SaveSystem's settings, whose literals sit around "SHA1" in the heap)"""
    path = os.path.join(game_dir, "ParisEngine.dll")
    if not os.path.isfile(path):
        raise ConvertError("%s isn't there. Point --game at your Shredder's Revenge install." % path)
    with open(path, "rb") as f:
        strings = string_heap(f.read())
    if "SHA1" not in strings:
        raise ConvertError("Couldn't find the save settings in ParisEngine.dll.")
    i = strings.index("SHA1")
    passphrase, salt, vector = strings[i - 2], strings[i - 1], strings[i + 1]
    # PasswordDeriveBytes with 2 iterations: the base hash, then hashes of it with a counter in front
    base = hashlib.sha1((passphrase + salt).encode("ascii")).digest()
    key = (hashlib.sha1(base).digest() + hashlib.sha1(b"1" + base).digest())[:32]
    return key, vector.encode("ascii")


def _xtime(a):
    return ((a << 1) ^ 0x1B) & 0xFF if a & 0x80 else a << 1


def _aes_tables():
    sbox, p, q = [0] * 256, 1, 1
    while True:
        p = p ^ _xtime(p)  # (times 3)
        q ^= q << 1
        q ^= q << 2
        q ^= q << 4
        q &= 0xFF
        if q & 0x80:
            q ^= 0x09  # (divided by 3)
        rotl = lambda v, n: ((v << n) | (v >> (8 - n))) & 0xFF  # noqa: E731
        sbox[p] = q ^ rotl(q, 1) ^ rotl(q, 2) ^ rotl(q, 3) ^ rotl(q, 4) ^ 0x63
        if p == 1:
            break
    sbox[0] = 0x63
    inverse = [0] * 256
    for i, v in enumerate(sbox):
        inverse[v] = i

    def times(a, b):
        r = 0
        while b:
            if b & 1:
                r ^= a
            a, b = _xtime(a), b >> 1
        return r

    return sbox, inverse, [[times(i, n) for i in range(256)] for n in (9, 11, 13, 14)]


SBOX, INV_SBOX, (MUL9, MUL11, MUL13, MUL14) = _aes_tables()
_INV_SHIFT = [0, 13, 10, 7, 4, 1, 14, 11, 8, 5, 2, 15, 12, 9, 6, 3]


def _expand_key(key):
    words = [list(key[i:i + 4]) for i in range(0, 32, 4)]
    rcon = 1
    for i in range(8, 60):
        w = list(words[i - 1])
        if i % 8 == 0:
            w = [SBOX[b] for b in w[1:] + w[:1]]
            w[0] ^= rcon
            rcon = _xtime(rcon)
        elif i % 8 == 4:
            w = [SBOX[b] for b in w]
        words.append([a ^ b for a, b in zip(words[i - 8], w)])
    return [sum(words[i:i + 4], []) for i in range(0, 60, 4)]


def _decrypt_block(block, round_keys):
    s = [a ^ b for a, b in zip(block, round_keys[14])]
    for r in range(13, -1, -1):
        s = [INV_SBOX[s[_INV_SHIFT[i]]] for i in range(16)]
        s = [a ^ b for a, b in zip(s, round_keys[r])]
        if r:
            m = []
            for c in range(0, 16, 4):
                a, b, d, e = s[c:c + 4]
                m += [MUL14[a] ^ MUL11[b] ^ MUL13[d] ^ MUL9[e], MUL9[a] ^ MUL14[b] ^ MUL11[d] ^ MUL13[e],
                      MUL13[a] ^ MUL9[b] ^ MUL14[d] ^ MUL11[e], MUL11[a] ^ MUL13[b] ^ MUL9[d] ^ MUL14[e]]
            s = m
    return s


def decrypt(data, key, iv):
    """AES-256 CBC with PKCS7 padding"""
    if not data or len(data) % 16:
        raise ConvertError("That file isn't a Shredder's Revenge save (wrong size).")
    round_keys = _expand_key(key)
    out, previous = bytearray(), iv
    for i in range(0, len(data), 16):
        block = data[i:i + 16]
        out += bytes(a ^ b for a, b in zip(_decrypt_block(block, round_keys), previous))
        previous = block
    pad = out[-1]
    if not 1 <= pad <= 16 or out[-pad:] != bytes([pad]) * pad:
        raise ConvertError("That file isn't a Shredder's Revenge save (it doesn't decrypt).")
    return bytes(out[:-pad])


# ---- The PC save (SaveGame.Read)

class Reader:
    """.NET's BinaryReader"""

    def __init__(self, data):
        self.data, self.pos = data, 0

    def _unpack(self, fmt):
        v = struct.unpack_from(fmt, self.data, self.pos)[0]
        self.pos += struct.calcsize(fmt)
        return v

    def i32(self):
        return self._unpack("<i")

    def i64(self):
        return self._unpack("<q")

    def u8(self):
        return self._unpack("<B")

    def f32(self):
        return self._unpack("<f")

    def boolean(self):
        return self.u8() != 0

    def string(self):
        length = shift = 0
        while True:
            b = self.u8()
            length |= (b & 0x7F) << shift
            shift += 7
            if not b & 0x80:
                break
        if self.pos + length > len(self.data):
            raise IndexError("string past the end")
        v = self.data[self.pos:self.pos + length].decode("utf-8")
        self.pos += length
        return v

    def guid(self):
        """A Guid, its bytes in the order the port keeps them (the digits' order; .NET's has its first 3 groups
        little endian)"""
        b = self.data[self.pos:self.pos + 16]
        if len(b) != 16:
            raise IndexError("guid past the end")
        self.pos += 16
        return b[3::-1] + b[5:3:-1] + b[7:5:-1] + b[8:]

    def guids(self):
        return [self.guid() for _ in range(self.i32())]

    def guid_lists(self):
        """A Dictionary<type, List<Guid>>'s lists, in one"""
        out = []
        for _ in range(self.i32()):
            self.i32()
            out += self.guids()
        return out


def read_pc_save(data):
    r = Reader(data)
    version = r.i32()
    if version != PC_SAVE_VERSION:
        raise ConvertError("This save is version %d and only version %d is supported. Play a little in the current PC "
                           "game so it saves again, then convert that." % (version, PC_SAVE_VERSION))
    s = {"achievements": {}, "stats": {}, "levels": [], "heroes": []}
    r.i32()  # (StatsAchievementsSave's version)
    for _ in range(r.i32()):
        name = r.string()
        s["achievements"][name] = r.u8()
    for _ in range(r.i32()):
        name = r.string()
        kind = r.u8()
        if kind == STAT_TYPE_FLOAT:
            s["stats"][name] = r.f32() + r.f32()
        elif kind == STAT_TYPE_INT:
            s["stats"][name] = float(r.i32() + r.i32())
        else:
            raise ValueError("stat type")
    r.u8(), r.u8()  # (PlayerIndex, SaveSlot)
    r.string()  # (the leaderboard's username)
    r.string()  # (PlayerName)
    r.boolean()  # (Vibration)
    s["difficulty"] = r.u8()
    for _ in range(r.i32()):
        level = {"stage": r.string(), "completions": r.i32(), "best": r.f32()}
        level["challenges"], level["cameos"], level["collectibles"] = r.guids(), r.guids(), r.guids()
        s["levels"].append(level)
    s["last_stage"] = r.string()
    s["waypoint"] = r.guid()
    s["collectibles"] = r.guid_lists()
    r.guid_lists()  # (UnlockedSideMissionNPCsToReveal: on the 3DS, the found ones not revealed)
    s["revealed"] = r.guid_lists()
    s["completed_side"] = r.guids()
    s["redeemable"] = r.guids()
    for _ in range(r.i32()):
        hero = {"name": r.string(), "score": r.i32(), "power": r.i32(), "ending": r.boolean()}
        hero["crystals"] = [r.u8() for _ in range(SAVE_SURVIVAL_DIMENSIONS)]
        hero["lock"] = r.u8()
        s["heroes"].append(hero)
    s["how_to_story"], s["how_to_arcade"] = r.boolean(), r.boolean()
    s["survival"] = r.i32()
    if r.i32() >= 2:  # (CustomGameConfig: settings the 3DS doesn't have)
        for _ in range(r.i32()):
            r.string()
            r.boolean()
    r.i64()  # (Timestamp)
    if r.pos != len(data):
        raise ValueError("%d bytes left over" % (len(data) - r.pos))
    return s


# ---- The 3DS save (source/save.h)

def name_field(text):
    return text.encode("ascii", "replace")[:SAVE_NAME_LEN - 1].ljust(SAVE_NAME_LEN, b"\0")


def fit(items, limit, what, warnings):
    """The list, no longer than the 3DS save has room for"""
    if len(items) > limit:
        warnings.append("%s: %d, the 3DS save keeps %d" % (what, len(items), limit))
    return items[:limit]


def guid_array(items):
    return b"".join(items).ljust(16 * SAVE_MAX_IDS, b"\0")


def unique(items):
    return list(dict.fromkeys(items))


def build_save(s, warnings):
    heroes = fit(s["heroes"], SAVE_MAX_HEROES, "characters", warnings)
    levels = fit(s["levels"], SAVE_MAX_LEVELS, "stages", warnings)

    out = bytearray(b"TSAV")
    out += struct.pack("<Iii", SAVE_VERSION, s["difficulty"], int(s["how_to_story"]))
    out += name_field(s["last_stage"]) + s["waypoint"]
    out += struct.pack("<ii", len(heroes), len(levels))

    hero_bytes = b"".join(name_field(h["name"]) + struct.pack("<iiBBxx", h["score"], h["power"], int(h["ending"]),
                                                              h["lock"] + 1) for h in heroes)
    out += hero_bytes.ljust(28 * SAVE_MAX_HEROES, b"\0")

    level_bytes = bytearray()
    for l in levels:
        lists = [fit(unique(l[k]), SAVE_MAX_IDS, "%s %s" % (l["stage"], k), warnings)
                 for k in ("challenges", "cameos", "collectibles")]
        level_bytes += name_field(l["stage"]) + struct.pack("<ifBBBx", l["completions"], l["best"], *map(len, lists))
        for ids in lists:
            level_bytes += guid_array(ids)
    out += bytes(level_bytes).ljust(796 * SAVE_MAX_LEVELS, b"\0")

    revealed = fit(unique(s["revealed"]), SAVE_MAX_IDS, "revealed cameos", warnings)
    completed = fit(unique(s["completed_side"]), SAVE_MAX_IDS, "completed side missions", warnings)
    redeemable = fit(unique(s["redeemable"]), SAVE_MAX_IDS, "redeemable side missions", warnings)
    out += struct.pack("<BBBB", len(revealed), len(completed), len(redeemable), int(s["how_to_arcade"]))
    out += guid_array(revealed) + guid_array(completed) + guid_array(redeemable)

    out += bytes(s["achievements"].get(a, 0) for a in ACHIEVEMENTS).ljust(SAVE_MAX_ACHIEVEMENTS, b"\0")
    out += struct.pack("<%df" % SAVE_MAX_STATS, *[s["stats"].get(n, 0.0) for n in STATS],
                       *[0.0] * (SAVE_MAX_STATS - len(STATS)))

    out += struct.pack("<i", s["survival"])
    out += b"".join(bytes(h["crystals"]) for h in heroes).ljust(SAVE_SURVIVAL_DIMENSIONS * SAVE_MAX_HEROES, b"\0")

    if len(out) != SAVE_SIZE:
        raise ConvertError("Internal error: built %d bytes, the 3DS save is %d." % (len(out), SAVE_SIZE))
    unknown = sorted(set(s["achievements"]) - set(ACHIEVEMENTS))
    if unknown:
        warnings.append("achievements the 3DS doesn't have, skipped: " + ", ".join(unknown))
    unknown = sorted(set(s["stats"]) - set(STATS))
    if unknown:
        warnings.append("stats the 3DS doesn't have, skipped: " + ", ".join(unknown))
    in_levels = {g for l in s["levels"] for g in l["collectibles"]}
    lost = [g for g in s["collectibles"] if g not in in_levels]
    if lost:
        warnings.append("%d collectibles have no stage record, so the 3DS won't count them" % len(lost))
    return bytes(out) + struct.pack("<I", zlib.crc32(bytes(out)) & 0xFFFFFFFF)


# ---- Finding the files

def steam_libraries():
    try:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import extractor_gui
        return extractor_gui.steam_libraries()
    except ImportError:
        return []


def find_game(libraries=None):
    for library in steam_libraries() if libraries is None else libraries:
        path = os.path.join(library, "steamapps", "common", "TMNT")
        if os.path.isfile(os.path.join(path, "ParisEngine.dll")):
            return path
    return ""


def find_pc_save(libraries=None):
    """The most recently written GameSave.sav: the game keeps it in Steam Cloud's folder while Steam runs (libraries:
    Steam's library folders, when the caller has them)"""
    candidates = []
    for library in steam_libraries() if libraries is None else libraries:
        candidates += glob.glob(os.path.join(glob.escape(library), "userdata", "*", STEAM_APP_ID, "remote",
                                             "GameSave.sav"))
    home = os.path.expanduser("~")
    for documents in (os.path.join(home, "Documents"), os.path.join(home, "OneDrive", "Documents")):
        candidates += glob.glob(os.path.join(glob.escape(documents), "Tribute Games", "*", "GameSave.sav"))
    return max(candidates, key=os.path.getmtime) if candidates else ""


def convert(source, game):
    """(story.sav's bytes, the PC save as read, warnings) from the PC save at `source`; ConvertError if it can't"""
    with open(source, "rb") as f:
        encrypted = f.read()
    key, iv = save_key(game)
    plain = decrypt(encrypted, key, iv)
    try:
        save = read_pc_save(plain)
    except (struct.error, IndexError, ValueError) as e:
        raise ConvertError("Couldn't read that save (%s)." % e)
    warnings = []
    return build_save(save, warnings), save, warnings


def summary(save, warnings):
    """What the converted save has, as lines"""
    difficulty = save["difficulty"]
    lines = ["Story     %d stages completed, %s" % (sum(l["completions"] > 0 for l in save["levels"]),
                                                    DIFFICULTIES[difficulty] if difficulty < 3 else difficulty),
             "Side      %d completed, %d cameos on the map" % (len(save["completed_side"]), len(save["revealed"])),
             "Survival  highest level %d" % save["survival"],
             "Heroes    " + ", ".join("%s PL%d" % (h["name"], h["power"]) for h in save["heroes"])]
    unlocked = sum(save["achievements"].get(a, 0) != 0 for a in ACHIEVEMENTS)
    lines.append("Achieved  %d of %d" % (unlocked, len(ACHIEVEMENTS)))
    return lines + ["Warning   " + w for w in warnings]


def main():
    parser = argparse.ArgumentParser(description="Make the 3DS port's story.sav from a PC GameSave.sav.")
    parser.add_argument("save", nargs="?", help="the PC save (default: the newest one found)")
    parser.add_argument("-o", "--output", default="story.sav", help="the 3DS save to write (default: story.sav here)")
    parser.add_argument("--game", help="the Shredder's Revenge install folder (default: found through Steam)")
    parser.add_argument("--force", action="store_true", help="overwrite the output if it's already there")
    args = parser.parse_args()

    try:
        source = args.save or find_pc_save()
        if not source or not os.path.isfile(source):
            raise ConvertError("Couldn't find a PC save. Give its path: py tools/convert_pc_save.py <GameSave.sav>")
        game = args.game or find_game()
        if not game:
            raise ConvertError("Couldn't find the game through Steam. Give its folder with --game <gameDir>.")
        if os.path.exists(args.output) and not args.force:
            raise ConvertError("%s is already there. Use --force to overwrite it." % args.output)
        result, save, warnings = convert(source, game)
        with open(args.output, "wb") as f:
            f.write(result)
    except ConvertError as e:
        sys.exit(str(e))

    print("Read      %s" % source)
    print("Wrote     %s (%d bytes)" % (os.path.abspath(args.output), len(result)))
    for line in summary(save, warnings):
        print(line)
    print("Copy it to the SD card as 3ds/TMN3DS/story.sav. It replaces the 3DS's progress, so keep a copy of the old one.")


if __name__ == "__main__":
    main()
