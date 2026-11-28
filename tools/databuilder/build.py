"""Builds the TMN3DS Data Builder window (C++, Win32 + Direct2D) with Visual Studio's compiler (found with vswhere):
build/databuilder/TMN3DS Data Builder.exe, the C runtime linked in (nothing to install beside it).

    py tools/databuilder/build.py [--version 1.0.0] [--out <dir>]

Its generated files (version.h, icon.ico from tools/release/icon.png) go in build/databuilder/gen. The window runs the
backend, tools/builder_cli.py: in a release builder/builder.exe beside it (make_release.py), else the repo's script
with py (a build run from build/databuilder finds it by going up)."""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
SOURCES = ["main.cpp", "app.cpp", "gfx.cpp", "backend.cpp", "platform.cpp"]


def vcvars():
    """vcvars64.bat of the newest Visual Studio with the C++ tools"""
    vswhere = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                           "Microsoft Visual Studio", "Installer", "vswhere.exe")
    if not os.path.exists(vswhere):
        sys.exit("Visual Studio (with its C++ tools) wasn't found")
    path = subprocess.run([vswhere, "-latest", "-products", "*", "-requires",
                           "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
                          capture_output=True, text=True).stdout.strip()
    bat = os.path.join(path, "VC", "Auxiliary", "Build", "vcvars64.bat")
    if not path or not os.path.exists(bat):
        sys.exit("Visual Studio's C++ tools weren't found (install \"Desktop development with C++\")")
    return bat


def version_numbers(version):
    parts = [int(p) if p.isdigit() else 0 for p in version.split(".")[:3]] if version[:1].isdigit() else [0, 0, 0]
    return (parts + [0, 0, 0])[:3] + [0]


def main():
    args = sys.argv[1:]
    version = args[args.index("--version") + 1] if "--version" in args else "dev"
    out = os.path.abspath(args[args.index("--out") + 1]) if "--out" in args else os.path.join(REPO, "build", "databuilder")
    gen = os.path.join(out, "gen")
    obj = os.path.join(out, "obj")
    os.makedirs(gen, exist_ok=True)
    os.makedirs(obj, exist_ok=True)

    nums = version_numbers(version)
    with open(os.path.join(gen, "version.h"), "w", encoding="utf-8") as f:
        f.write('#define TMN_VERSION L"%s"\n#define TMN_VERSION_STR "%s"\n#define TMN_VERSION_NUM %s\n'
                % (version, version, ",".join(map(str, nums))))
    from PIL import Image  # (the icon: the release's 48 px one, at the sizes Windows asks for)
    Image.open(os.path.join(REPO, "tools", "release", "icon.png")).convert("RGBA").save(
        os.path.join(gen, "icon.ico"), sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48)])

    src = os.path.join(HERE, "src")
    exe = os.path.join(out, "TMN3DS Data Builder.exe")
    res = os.path.join(obj, "app.res")
    cl = ['cl', '/nologo', '/O2', '/MT', '/EHsc', '/std:c++17', '/W4', '/utf-8', '/permissive-', '/DUNICODE',
          '/D_UNICODE', '/D_CRT_SECURE_NO_WARNINGS', '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX', '/I"%s"' % gen, '/Fo"%s\\\\"' % obj] + \
         ['"%s"' % os.path.join(src, s) for s in SOURCES] + \
         ['"%s"' % res, '/Fe"%s"' % exe, '/link', '/SUBSYSTEM:WINDOWS', '/MANIFEST:NO']
    rc = ['rc', '/nologo', '/I"%s"' % gen, '/I"%s"' % src, '/fo"%s"' % res, '"%s"' % os.path.join(src, "app.rc")]
    script = os.path.join(obj, "build.cmd")
    with open(script, "w", encoding="utf-8") as f:
        f.write('@echo off\r\ncall "%s" >nul 2>&1 || exit /b 1\r\n%s || exit /b 1\r\n%s || exit /b 1\r\n'
                % (vcvars(), " ".join(rc), " ".join(cl)))
    r = subprocess.run(["cmd", "/c", script], capture_output=True, text=True, errors="replace")
    lines = [l for l in (r.stdout + r.stderr).splitlines() if l.strip() and not l.strip().endswith(".cpp")]
    if lines:
        print("\n".join(lines))
    if r.returncode != 0 or not os.path.exists(exe):
        sys.exit("build failed")
    print("built %s (%s)" % (exe, version))


if __name__ == "__main__":
    main()
