"""Steam's library folders and the game's install through them (Windows only): what the Data Builder (builder_cli.py,
extractor_gui.py) and convert_pc_save.py look in"""
import os

GAME_FOLDER = os.path.join("steamapps", "common", "TMNT")


def steam_libraries():
    """Steam's library folders (its install, then libraryfolders.vdf's), Windows only"""
    roots = []
    try:
        import winreg
        for hive, key in ((winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"),
                          (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam")):
            try:
                with winreg.OpenKey(hive, key) as k:
                    for value in ("SteamPath", "InstallPath"):
                        try:
                            roots.append(os.path.normpath(winreg.QueryValueEx(k, value)[0]))
                        except OSError:
                            pass
            except OSError:
                pass
    except ImportError:
        pass
    libraries = []
    for root in roots:
        libraries.append(root)
        vdf = os.path.join(root, "steamapps", "libraryfolders.vdf")
        if os.path.exists(vdf):
            for line in open(vdf, encoding="utf-8", errors="replace"):
                parts = line.strip().split('"')
                if len(parts) >= 4 and parts[1] == "path":
                    libraries.append(os.path.normpath(parts[3].replace("\\\\", "\\")))
    return list({os.path.normcase(p): p for p in reversed(libraries)}.values())[::-1]


def find_game(libraries=None):
    """The game's install folder through Steam, or "" """
    import build_romfs
    for lib in steam_libraries() if libraries is None else libraries:
        path = os.path.join(lib, GAME_FOLDER)
        if not build_romfs.check_game(path):
            return path
    return ""
