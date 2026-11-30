"""Make the Windows release: one zip with TMN3DS.cia (the app: no .3dsx, everyone installs the CIA) and the TMN3DS Data
Builder: its window (tools/databuilder, C++) and beside it builder/, its backend (tools/builder_cli.py frozen with
PyInstaller, Python and its packages inside), and in builder/bin/ what the backend runs: TMNTExtract (self-contained:
no .NET to install), tex3ds, ffmpeg and dspadpcm. None of the game's files go
in: the builder reads the player's own copy (TMNTExtract loads the game's assemblies from it), and the CIA gets the
port's own icon (tools/release/icon.png, from docs/banner.png), not icon.png (the game's art).

Usage:
    py tools/release/make_release.py [--version v] [--game <gameDir>]   (the game found through Steam unless given)
                                     [--skip-scan]

The app's build is checked by scan_crash_pattern.py (the Stage 15 crash's instruction pattern) before anything is
zipped: the release stops if it finds one, until that function is looked at (--skip-scan goes on anyway). At the end
it prints the zip's and the CIA's SHA-256 for the release notes.

Needs: the .NET 8 SDK, PyInstaller (py -m pip install pyinstaller), Visual Studio's C++ tools (the window),
devkitPro (make, tex3ds, makerom), ffmpeg (FFMPEG or on PATH), tools/dspadpcm/dspadpcm.exe, and the game (TMNTExtract compiles against its assemblies). Writes
dist/TMN3DS-<version>-windows.zip, and beside it (not in it) dist/TMN3DS-<version>.elf: the app's symbols, to read the
addresses in a player's crash.txt (arm-none-eabi-addr2line -f -e TMN3DS-<version>.elf <address>). The CIA's version
is --version's (0.0.0 for the default "dev").
"""
import ast
import glob
import json
import os
import shutil
import subprocess
import sys
import hashlib
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
REPO = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
sys.path.insert(0, HERE)
import build_romfs  # noqa: E402
import scan_crash_pattern  # noqa: E402
import steam  # noqa: E402

APP = "TMN3DS Data Builder"
BACKEND = "builder"  # (the backend's folder and exe beside the window: builder/builder.exe, what backend.cpp starts)
DEVKITPRO_BASH = r"C:\devkitPro\msys2\usr\bin\bash.exe"


def run(args, **kw):
    print(">", " ".join('"%s"' % a if " " in a else a for a in args), flush=True)
    subprocess.run(args, check=True, **kw)


def tool_imports():
    """Every module the pack scripts import that isn't one of them (PyInstaller can't see into scripts it only
    carries as files: these go in as hidden imports)"""
    local = {os.path.splitext(os.path.basename(f))[0] for f in glob.glob(os.path.join(TOOLS, "*.py"))}
    found = set()
    for f in glob.glob(os.path.join(TOOLS, "*.py")):
        for node in ast.walk(ast.parse(open(f, encoding="utf-8").read())):
            if isinstance(node, ast.Import):
                found |= {a.name for a in node.names}
            elif isinstance(node, ast.ImportFrom) and node.module and not node.level:
                found.add(node.module)
                found |= {node.module + "." + a.name for a in node.names if node.module == "PIL"}
    return sorted(m for m in found if m.split(".")[0] not in local)


def build_extract(stage, game):
    """TMNTExtract, self-contained (the .NET runtime beside it), into bin/TMNTExtract"""
    run(["dotnet", "publish", os.path.join(TOOLS, "TMNTExtract"), "-c", "Release", "-r", "win-x64", "--self-contained",
         "true", "-p:GameDir=" + game, "-o", os.path.join(stage, "bin", "TMNTExtract")])
    # (never the game's own: the project references them without copying, but make sure)
    for name in ("ParisEngine.dll", "ParisSerializers.dll", "TMNT.exe", "FNA.dll"):
        p = os.path.join(stage, "bin", "TMNTExtract", name)
        if os.path.exists(p):
            os.remove(p)


def build_cia(stage, version):
    """The app as a CIA with the port's own icon (RELEASE=1: tools/release/icon.png), in its own build folder and name:
    the dev build stays as it is. tools/cia/build_cia.sh gives TMN3DS_release the TMN3DS title (the same title ID)"""
    cia = os.path.join(REPO, "TMN3DS_release.cia")
    if os.path.exists(cia):
        os.remove(cia)
    # (the same version in the app, its title screen's corner, as on the CIA)
    v = version if version[:1].isdigit() else "0.0.0"
    run([DEVKITPRO_BASH, "-lc", "export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM; cd '%s' && make "
         "BUILD=build_release TARGET=TMN3DS_release RELEASE=1 VERSION='%s' && VERSION='%s' sh tools/cia/build_cia.sh "
         "TMN3DS_release" % (REPO.replace("\\", "/"), v, v)])
    shutil.copy2(cia, os.path.join(stage, "TMN3DS.cia"))


def build_backend(app_dir, work):
    """The window's backend, frozen (one folder: it starts at once, nothing to unpack; a console program the window
    starts without its console), the pack scripts beside it: app_dir/builder/builder.exe"""
    args = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--console", "--name", BACKEND,
            "--distpath", app_dir, "--workpath", os.path.join(work, "pyinstaller"), "--specpath", work,
            "--exclude-module", "tkinter", "--add-data", os.path.join(TOOLS, "*.py") + os.pathsep + "tools"]
    for m in tool_imports():
        args += ["--hidden-import", m]
    args.append(os.path.join(TOOLS, "builder_cli.py"))
    run(args)


def build_window(app_dir, version, work):
    """The window (tools/databuilder: C++, its C runtime linked in) as app_dir/TMN3DS Data Builder.exe"""
    out = os.path.join(work, "databuilder")
    run([sys.executable, os.path.join(TOOLS, "databuilder", "build.py"), "--version", version, "--out", out])
    shutil.copy2(os.path.join(out, APP + ".exe"), os.path.join(app_dir, APP + ".exe"))


def copy_tools(backend_dir):
    """tex3ds, ffmpeg, dspadpcm and t3xz into the backend's bin/, their licenses beside them"""
    bin_dir = os.path.join(backend_dir, "bin")
    os.makedirs(bin_dir, exist_ok=True)
    for name in ("tex3ds", "ffmpeg", "dspadpcm", "t3xz"):
        path, how = build_romfs.find_tool(name)
        if not path:
            sys.exit("%s not found" % name)
        shutil.copy2(path, os.path.join(bin_dir, name + ".exe"))
        lic = os.path.join(os.path.dirname(os.path.dirname(path)), "LICENSE")
        if name == "ffmpeg" and os.path.exists(lic):
            shutil.copy2(lic, os.path.join(bin_dir, "ffmpeg-LICENSE.txt"))


def copy_licenses(app_dir):
    """The bundled programs' license files into app_dir/licenses/ (THIRD_PARTY.txt lists them), each from the copy
    that went in: Python's and Pillow's from this Python, the .NET runtime pack's and Harmony's (MonoMod inside it) by
    the versions in TMNTExtract.deps.json, tex3ds's from devkitPro. (NumPy's are in builder/_internal's dist-info,
    FFmpeg's in builder/bin.) Stops if one is missing: no release without them."""
    import importlib.metadata
    extract = os.path.join(app_dir, BACKEND, "bin", "TMNTExtract")
    deps = json.load(open(os.path.join(extract, "TMNTExtract.deps.json"), encoding="utf-8"))["libraries"]
    def version(prefix):
        found = [k.split("/")[1] for k in deps if k.lower().startswith(prefix.lower() + "/")]
        if len(found) != 1:
            sys.exit("TMNTExtract.deps.json: no single %s" % prefix)
        return found[0]
    nuget = os.environ.get("NUGET_PACKAGES") or os.path.join(os.path.expanduser("~"), ".nuget", "packages")
    runtime = os.path.join(nuget, "microsoft.netcore.app.runtime.win-x64",
                           version("runtimepack.Microsoft.NETCore.App.Runtime.win-x64"))
    pillow = importlib.metadata.distribution("pillow")
    tex3ds = build_romfs.find_tool("tex3ds")[0]
    files = {
        "Python-LICENSE.txt": os.path.join(sys.base_prefix, "LICENSE.txt"),
        "Pillow-LICENSE.txt": str(pillow.locate_file(next(f for f in pillow.files if f.name == "LICENSE"))),
        "dotnet-LICENSE.txt": os.path.join(runtime, "LICENSE.TXT"),
        "dotnet-THIRD-PARTY-NOTICES.txt": os.path.join(runtime, "THIRD-PARTY-NOTICES.TXT"),
        "Harmony-LICENSE.txt": os.path.join(nuget, "lib.harmony", version("Lib.Harmony"), "LICENSE"),
        "MonoMod-LICENSE.txt": os.path.join(HERE, "licenses", "MonoMod-LICENSE.txt"),
        "tex3ds-COPYING.txt": os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(tex3ds))), "licenses",
                                           "tex3ds", "COPYING"),
    }
    out = os.path.join(app_dir, "licenses")
    os.makedirs(out, exist_ok=True)
    for name, src in files.items():
        if not os.path.isfile(src):
            sys.exit("%s: %s not found" % (name, src))
        shutil.copy2(src, os.path.join(out, name))


def main():
    args = sys.argv[1:]
    version = args[args.index("--version") + 1] if "--version" in args else "dev"
    game = args[args.index("--game") + 1] if "--game" in args else steam.find_game()
    if not game:
        sys.exit("The game wasn't found through Steam: give its folder with --game (TMNTExtract compiles against its "
                 "assemblies)")
    if build_romfs.check_game(game):
        sys.exit(build_romfs.check_game(game) + " (--game: TMNTExtract compiles against the game's assemblies)")
    dist = os.path.join(REPO, "dist")
    work = os.path.join(REPO, "build", "release")
    name = "TMN3DS-%s-windows" % version
    stage = os.path.join(work, name)
    shutil.rmtree(stage, ignore_errors=True)
    os.makedirs(stage)
    app_dir = os.path.join(stage, APP)
    os.makedirs(app_dir)
    build_backend(app_dir, work)
    build_window(app_dir, version, work)
    backend_dir = os.path.join(app_dir, BACKEND)
    build_extract(backend_dir, game)  # (bin/ beside builder.exe: where build_romfs.find_tool looks)
    copy_tools(backend_dir)
    build_cia(stage, version)  # (beside README.txt)
    risky = scan_crash_pattern.report(scan_crash_pattern.scan_file(os.path.join(REPO, "TMN3DS_release.elf")))
    if risky and "--skip-scan" not in args:
        sys.exit("The app has the Stage 15 crash's instruction pattern (RISKY above): look at those functions first "
                 "(--skip-scan to make the release anyway)")
    shutil.copy2(os.path.join(HERE, "README.txt"), os.path.join(stage, "README.txt"))
    shutil.copy2(os.path.join(HERE, "THIRD_PARTY.txt"), os.path.join(app_dir, "THIRD_PARTY.txt"))
    copy_licenses(app_dir)
    os.makedirs(dist, exist_ok=True)
    shutil.copy2(os.path.join(REPO, "TMN3DS_release.elf"), os.path.join(dist, "TMN3DS-%s.elf" % version))
    out = os.path.join(dist, name + ".zip")
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for root, _, files in os.walk(stage):
            for f in files:
                p = os.path.join(root, f)
                z.write(p, os.path.relpath(p, os.path.dirname(stage)))
    print("%s: %.1f MB" % (out, os.path.getsize(out) / 1048576))
    for label, path in (("zip", out), ("TMN3DS.cia", os.path.join(stage, "TMN3DS.cia"))):
        print("SHA-256 %-10s %s" % (label, hashlib.sha256(open(path, "rb").read()).hexdigest()))


if __name__ == "__main__":
    main()
