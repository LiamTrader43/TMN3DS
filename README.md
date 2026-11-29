![TMN3DS](docs/banner.png)

# TMN3DS

A port of **Teenage Mutant Ninja Turtles: Shredder's Revenge** to the Nintendo 3DS.

TMN3DS is a reimplementation of the game's engine in C. Every gameplay system is ported from the original and checked
against recordings of the real game. **It includes none of the game's files.** You make them from your own copy of the
game (the Windows Steam version) with the TMN3DS Data Builder.

## Playing

### What you need

- A Nintendo 3DS, 2DS, New 3DS or New 2DS XL with custom firmware and FBI (to install the CIA).
- Shredder's Revenge installed through Steam on a Windows PC. Survival mode also needs its Dimension Shellshock DLC.
- About 2 GB of free space on the PC while building, and about 650 MB on the SD card.

### Installing

1. Download `TMN3DS-<version>-windows.zip` from [Releases](https://github.com/LiamTrader43/TMN3DS/releases) and unzip it.
2. Put your 3DS's SD card in your PC and run `TMN3DS Data Builder\TMN3DS Data Builder.exe`. It finds your game
   through Steam and your SD card. If it doesn't, click **Change** under either one: pick the game's folder
   (`...\steamapps\common\TMNT`), or a folder on your PC to copy to the SD card later.
3. Click **Build**. It takes 5 to 15 minutes and puts the game's data in `/3ds/TMN3DS/` on the card. If you built
   into a folder, copy the `3ds` folder in it to the root of your SD card, merging it with the one that's there.
4. Copy `TMN3DS.cia` from the zip to your SD card, install it with FBI, and start TMN3DS from the HOME Menu.

Your progress is saved in `/3ds/TMN3DS/story.sav` and your options in `/3ds/TMN3DS/settings.cfg`.

### Bringing over your PC save

The Data Builder can bring your PC progress over as it builds: story progress, power levels, achievements and survival
progress. Leave **Bring over my PC save** on (it uses the newest save it finds through Steam; the settings button picks
another) and it writes the save as `3ds/TMN3DS/story.sav`. If there's already a `story.sav` there, it asks first, and
keeps the old one as `story.sav.bak`.

`tools/convert_pc_save.py` does the same on its own. It runs from a copy of this repository and only needs Python 3.
Your game has to be installed, because the tool reads the save's encryption settings from it.

```sh
py tools/convert_pc_save.py -o story.sav
```

It finds your newest save (Steam Cloud or Documents) and your game through Steam. If it doesn't, name the save file and
add `--game <gameDir>`. Copy `story.sav` to `/3ds/TMN3DS/` on the SD card. This replaces the progress that's there, so
keep a copy of the old file.

### Controls

| Button | Action |
| --- | --- |
| Circle Pad / D-Pad | Move (double-tap to run) |
| B | Jump (twice quickly: super jump) |
| Y | Attack (hold, then release: heavy swing) |
| A | Backflip (with a direction: roundoff) |
| X | Super attack |
| L | Taunt (at maximum Ninja Power, once unlocked: Radical Mode) |
| START | Pause (hold during a cutscene: skip it) |

The pause menu's Move List shows every move with the 3DS buttons.

### What's in it

- Story mode: the world map, all 16 episodes, challenges, collectables, cameos, side missions, power levels, the Turtle
  Lair and saved progress.
- Arcade mode: all 16 episodes, every enemy and boss.
- Survival mode (with the Dimension Shellshock DLC): all six dimensions, perks, arena modifiers, mutations, crystals and
  the palettes they unlock, the Crystal Collection and Dimension Skip.
- All 30 achievements, tracked in the Turtle Lair's Dojo.
- All 11 playable characters with their palettes (the four DLC characters when their files are in your install). Casey
  Jones unlocks when you finish Story mode.

### What isn't

- Co-op and online play, including Survival's leaderboards.
- Custom Game and control remapping.
- A language option.
- Stereoscopic 3D: normal builds ignore the 3D slider (see [The 3DS app](#the-3ds-app)).

## Building from source

### The 3DS app

Needs [devkitPro](https://devkitpro.org/) with devkitARM, libctru, citro3d and citro2d (the `3ds-dev` group).

```sh
make
```

This builds `TMN3DS.3dsx`. The game data goes in the SD card's `/3ds/TMN3DS/` (see below). If there's an `icon.png` in
the repo's root, the app uses it as its icon; `py tools/make_icon.py <gameDir> icon.png` makes one from your copy of the
game. Don't commit it: it's the game's art.

Make options:

| Option | Effect |
| --- | --- |
| `RELEASE=1` | Leaves out the performance log (`/3ds/TMN3DS/playtest.log`) that other builds write, and uses the port's own icon (`tools/release/icon.png`) instead of `icon.png` |
| `STEREO3D=1` | Builds in stereoscopic 3D for the stages |
| `PLAYTEST=1` | Keeps your lives topped up, for playthroughs |
| `DEBUG_MENU=1` | Adds a Debug menu item to the pause menu (stage, character and difficulty select, collision view, stats on the bottom screen) |
| `RECORDER=1` | Adds Record and Play the recording to the debug menu (turns on `DEBUG_MENU` too) |
| `SURVIVAL_TEST=1` | Runs the survival flow by itself, with scripted menu presses and a bot |

Give a build with options its own `BUILD=<folder>` and `TARGET=<name>` so it doesn't mix with the normal one.

### The CIA

Run `make` first. The CIA also needs `makerom` (from Project_CTR) and `bannertool` in `$DEVKITPRO/tools/bin`. Its HOME
Menu banner is `tools/cia/banner.png` (256x128, from `docs/banner.png`) with a short synthesized guitar chord
(`tools/cia/banner.wav`); the picture goes in as `tools/cia/banner.cgfx`, which `py tools/cia/make_banner_cgfx.py` makes
from the PNG (run it again when the PNG changes). In devkitPro's shell:

```sh
sh tools/cia/build_cia.sh
```

This builds `TMN3DS.cia`, version 1.0.0 (`VERSION=x.y.z sh tools/cia/build_cia.sh` for another).

### The game data

`tools/build_romfs.py` runs every step from the game's install to the data folder: TMNTExtract exports what the port
needs, then the `tools/pack_*.py` scripts pack it for the 3DS.

```sh
py tools/build_romfs.py "<gameDir>" romfs --work extracted
```

Copy the contents of `romfs` to `/3ds/TMN3DS/` on the SD card. A game install without the Dimension Shellshock DLC's
files builds without Survival, and DLC characters whose files are missing are left out.

It needs:
- TMNTExtract: `dotnet build -c Release tools/TMNTExtract -p:GameDir=<gameDir>`, with the .NET 8 SDK. It compiles against
  the game's assemblies and loads them from your install; they're never copied.
- Python 3 with numpy and Pillow.
- tex3ds (devkitPro).
- ffmpeg (on PATH, or set `FFMPEG`).
- `tools/dspadpcm/dspadpcm.exe`, built from `tools/dspadpcm/dspadpcm.c`.
- Optional: `tools/t3xz/t3xz.exe`, built from `tools/t3xz/t3xz.c`. It compresses the sheets exactly as tex3ds's
  `-z auto` does, several times faster (without it, tex3ds does it). Both are built with MinGW:
  `gcc -O2 -o <name>.exe <name>.c -lm`.

`--list` shows the steps; `--from <step>` and `--only <step>` rerun part of it.

`tools/databuilder` is the Data Builder's window (C++, Win32 and Direct2D). `py tools/databuilder/build.py` builds it
with Visual Studio's C++ tools into `build/databuilder`. The window does the work through `tools/builder_cli.py` (`probe`,
`check`, `build`): a build of the window from this repository finds that script by going up from the exe and runs it
with `py`. (`tools/extractor_gui.py` is the older Python window.) `py tools/release/make_release.py --version <v> --game
<gameDir>` makes the release zip: the window, `builder_cli.py` frozen with PyInstaller beside it, a self-contained
TMNTExtract, tex3ds, ffmpeg, dspadpcm, t3xz, and `TMN3DS.cia` (built with `RELEASE=1` and the port's own icon, version
`<v>`; no `.3dsx`). It needs PyInstaller, Visual Studio's C++ tools, the .NET 8 SDK, makerom and bannertool, and writes
`dist/TMN3DS-<v>-windows.zip`.

### Verifying against the game

The port is checked frame by frame against the real game. TMNTExtract's `scene`, `survival` and `howtoplay` commands run
the game headless in its own engine with a scripted player and record every object's state and every random number
drawn. `tools/scene_test` replays that run through the port's C code and reports the first frame that differs.

The recordings aren't in the repository: they go in `extracted/scene/`, made from your copy of the game. The test needs
a native gcc such as MinGW on PATH, not devkitPro's.

```sh
bash tools/scene_test/run.sh
bash tools/scene_test/run_all.sh [filter]
```

`run.sh` builds the test and replays a Stage 1 recording. `run_all.sh` replays the Arcade, Story and How To Play
recordings, 8 at a time; it adds CLion's MinGW to PATH, so change that line if yours is elsewhere. Survival's recordings
go through the same `scene_test` program, with each dimension's level and stage files. Every stage and all six
dimensions have recordings, and all of them replay exactly.

## Legal

TMN3DS is a fan project, not affiliated with or endorsed by Dotemu, Tribute Games, Paramount or Nickelodeon. Teenage
Mutant Ninja Turtles and Shredder's Revenge belong to their owners. The repository and the releases contain none of the
game's code, art, audio or text. Never commit or share them: `extracted/`, `romfs/` and `decompiled/` are ignored for
that reason. To play you need your own copy of the game.

The release bundles third-party programs under their own licenses; see `THIRD_PARTY.txt` in the release.
