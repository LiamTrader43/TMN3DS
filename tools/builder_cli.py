"""The Data Builder's backend: what the TMN3DS Data Builder window (tools/databuilder, C++) runs, as its own process,
for everything that needs the pack scripts. Its output is lines of tab-separated fields, UTF-8, one thing a line.

    builder_cli.py probe [--game <gameDir>] [--save <GameSave.sav>]
        The game (found through Steam unless given), what's in its install and the PC save (the newest one found
        through Steam unless given):
            game <path>                     ("" when none was found)
            how steam|given|none
            problem <message>               (the folder isn't a Shredder's Revenge install)
            part <name> 1|0                 (the base game, the DLC characters, Survival: found or not)
            save <path>                     (the newest PC save, "" when none)
            saveline <text>                 (what's in it: convert_pc_save.summary's lines)
            saveerror <message>             (it can't be read)
            end
    builder_cli.py check
            tool <name> 1|0 <how it was found, or why it's needed>
            end 1|0
    builder_cli.py build <gameDir> <sdRoot> --work <dir> [--keep-work] [--save <GameSave.sav>]
        Builds <sdRoot>/3ds/TMN3DS (and its story.sav from the PC save, the one there kept as story.sav.bak):
            step <index> <count> <title>    (each step as it starts)
            jobs <index> <done> <total> <fraction> <prelude>
                                            (the running batch of the step's jobs; fraction: how far the step is,
                                            0-1; prelude 1: a step's few first jobs, before its many)
            log <line>
            done <seconds>  |  failed <message>  |  cancelled
        A line "cancel" on its input stops it (every running job killed).
    builder_cli.py --run-script <script> [args]   (one of the build's jobs: how a release runs the pack scripts)
"""
import os
import re
import shutil
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_romfs  # noqa: E402
import convert_pc_save  # noqa: E402
import steam  # noqa: E402

_out_lock = threading.Lock()

# A step's batch of this many jobs or fewer is its prelude (the export's lists before its many jobs, the levels' prop
# sets before the levels): the first PRELUDE_SHARE of the step's way, so the step's fraction never goes back
PRELUDE_JOBS = 6
PRELUDE_SHARE = 0.05


class Build(build_romfs.Build):
    """build_romfs's Build, knowing whether the batch of jobs it's running is a step's prelude"""

    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.step, self.prelude, self.after_prelude = 0, False, False

    def parallel(self, jobs, workers):
        self.prelude = len(jobs) <= PRELUDE_JOBS
        try:
            return super().parallel(jobs, workers)
        finally:
            self.prelude = False


def emit(*fields):
    """One line of output (tabs and line breaks inside a field become spaces)"""
    line = "\t".join(str(f).replace("\t", " ").replace("\r", " ").replace("\n", " ") for f in fields)
    with _out_lock:
        sys.stdout.write(line + "\n")
        sys.stdout.flush()


def watch_input(cancel):
    """Sets cancel on a line "cancel" on the input, or when the input's closed (the window gone). On Windows a pipe
    is only looked at (PeekNamedPipe) and read once something's there, never with a read left waiting: a waiting
    read on stdin holds up any other thread asking about that handle, which a DLL's C runtime does as it loads
    (numpy's import hung behind it)."""
    if sys.platform != "win32":
        for line in sys.stdin:
            if line.strip() == "cancel":
                break
        cancel.set()
        return
    import ctypes
    import msvcrt
    from ctypes import wintypes

    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.PeekNamedPipe.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p,
                                  ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
    k32.PeekNamedPipe.restype = wintypes.BOOL
    k32.GetFileType.argtypes = [wintypes.HANDLE]
    try:
        fd = sys.stdin.fileno()
        handle = msvcrt.get_osfhandle(fd)
    except (AttributeError, OSError, ValueError):
        return  # (no input at all: nothing can cancel)
    if k32.GetFileType(handle) != 3:  # (FILE_TYPE_PIPE; a console or a file: run by hand, no cancel from it)
        return
    pending = b""
    avail = wintypes.DWORD()
    while not cancel.is_set():
        if not k32.PeekNamedPipe(handle, None, 0, None, ctypes.byref(avail), None):
            break  # (the window's end of the pipe closed)
        if not avail.value:
            time.sleep(0.2)
            continue
        data = os.read(fd, avail.value)  # (that much is there: doesn't wait)
        if not data:
            break
        pending += data
        lines = pending.split(b"\n")
        pending = lines.pop()
        if any(line.strip() == b"cancel" for line in lines):
            break
    cancel.set()


def probe(args):
    libraries = steam.steam_libraries()
    if "--game" in args:
        game, how = os.path.abspath(args[args.index("--game") + 1]), "given"
    else:
        game = ""
        for lib in libraries:
            path = os.path.join(lib, steam.GAME_FOLDER)
            if not build_romfs.check_game(path):
                game = path
                break
        how = "steam" if game else "none"
    emit("game", game)
    emit("how", how)
    problem = build_romfs.check_game(game) if game else None
    if problem:
        emit("problem", problem)
    elif game:
        emit("part", "Base game", 1)
        for dlc, chars in build_romfs.DLC_CHARACTERS.items():
            emit("part", " and ".join(chars), int(all(build_romfs.character_files(game, c) for c in chars)))
        missing = build_romfs.survival_missing(game, build_romfs.SURVIVAL_DIMENSION_NAMES)
        emit("part", "Survival", int(not missing))
    save = os.path.abspath(args[args.index("--save") + 1]) if "--save" in args else convert_pc_save.find_pc_save(libraries)
    emit("save", save)
    if save and game and not problem:
        try:
            _, s, warnings = convert_pc_save.convert(save, game)
            for line in convert_pc_save.summary(s, warnings):
                emit("saveline", line)
        except (convert_pc_save.ConvertError, OSError) as e:
            emit("saveerror", e)
    emit("end")
    return 0


def check(args):
    ok = True
    for name, why in (("TMNTExtract", "exports the game's data"), ("tex3ds", "makes the 3DS textures"),
                      ("ffmpeg", "converts the sounds"), ("dspadpcm", "encodes the sounds for the 3DS")):
        path, how = build_romfs.find_tool(name)
        emit("tool", name, int(path is not None), how if path else why)
        ok &= path is not None
    for module in ("numpy", "PIL"):
        try:
            __import__(module)
            emit("tool", module, 1, "ok")
        except ImportError:
            emit("tool", module, 0, "py -m pip install %s" % ("Pillow" if module == "PIL" else module))
            ok = False
    emit("end", int(ok))
    return 0 if ok else 1


def build(args):
    opts = {}
    for flag in ("--work", "--save"):
        if flag in args:
            i = args.index(flag)
            opts[flag] = args[i + 1]
            del args[i:i + 2]
    keep = "--keep-work" in args
    args = [a for a in args if a != "--keep-work"]
    if len(args) != 2 or not opts.get("--work"):
        emit("failed", "usage: build <gameDir> <sdRoot> --work <dir> [--keep-work] [--save <file>]")
        return 2
    game, root = args
    started = time.time()
    cancel = threading.Event()

    threading.Thread(target=watch_input, args=(cancel,), daemon=True).start()

    def log(line):
        emit("log", line)

    try:
        err = build_romfs.check_game(game)
        if err:
            raise build_romfs.BuildError(err)
        lines = []
        if not build_romfs.check_tools(lines.append):
            raise build_romfs.BuildError("Some tools are missing: " + "; ".join(l for l in lines if "MISSING" in l))
        save = None
        if opts.get("--save"):  # (read before the build: a save that can't be read stops it at once)
            try:
                data, s, warnings = convert_pc_save.convert(opts["--save"], game)
            except (convert_pc_save.ConvertError, OSError) as e:
                raise build_romfs.BuildError("Couldn't bring over the PC save: %s" % e)
            save = data, ["PC save   " + opts["--save"]] + convert_pc_save.summary(s, warnings)
        b = Build(game, os.path.join(root, "3ds", "TMN3DS"), opts["--work"], log=log, cancel=cancel)
        log("---- Building into %s" % b.out)

        def progress(i, n, title):
            # (run's progress: each step as it starts, then within it "<title> (<done>/<total>)" as its jobs finish)
            m = re.search(r" \((\d+)/(\d+)\)$", title)
            if m:
                done, total = int(m.group(1)), int(m.group(2))
                if b.prelude:  # (a step's few first jobs: its first bit of the way)
                    frac = PRELUDE_SHARE * done / total
                    if done == total:
                        b.after_prelude = True
                else:
                    start = PRELUDE_SHARE if b.after_prelude else 0
                    frac = start + (1 - start) * done / total
                emit("jobs", b.step, done, total, "%.4f" % frac, int(b.prelude))
            elif i < n:
                b.step, b.after_prelude = int(i), False
                emit("step", int(i), n, title)

        build_romfs.run(b, progress=progress)
        if save:  # (the PC save as story.sav, the one there kept as story.sav.bak)
            data, lines = save
            target = os.path.join(b.out, "story.sav")
            if os.path.exists(target):
                os.replace(target, target + ".bak")
                log("Kept the old story.sav as story.sav.bak")
            with open(target, "wb") as f:
                f.write(data)
            for line in lines:
                log(line)
            log("Wrote story.sav from the PC save")
        if not keep:
            log("Removing the work folder")
            shutil.rmtree(b.work, ignore_errors=True)
        emit("done", int(time.time() - started))
        return 0
    except build_romfs.BuildError as e:
        if cancel.is_set():
            emit("cancelled")
            return 3
        emit("failed", e)
        return 1
    except Exception as e:  # (anything else: the window shows it, the log has the details)
        import traceback
        for line in traceback.format_exc().splitlines():
            log(line)
        emit("failed", "%s: %s" % (type(e).__name__, e))
        return 1


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--run-script":
        build_romfs.run_script(sys.argv[2:])
        return 0
    for stream in (sys.stdout, sys.stderr):
        if stream is not None:
            stream.reconfigure(encoding="utf-8", errors="replace")
    commands = {"probe": probe, "check": check, "build": build}
    if len(sys.argv) < 2 or sys.argv[1] not in commands:
        sys.stdout.write(__doc__)
        return 2
    return commands[sys.argv[1]](sys.argv[2:])


if __name__ == "__main__":
    sys.exit(main())
