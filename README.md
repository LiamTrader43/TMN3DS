![TMN3DS](docs/banner.png)

# TMN3DS

A port of **Teenage Mutant Ninja Turtles: Shredder's Revenge** to the Nintendo 3DS.

TMN3DS is a reimplementation of the game's engine in C. Every gameplay system is ported from the original and checked
against recordings of the real game. **It includes none of the game's files.** You make them from your own copy of the
game (the Windows Steam version) with the TMN3DS Data Builder.

## Playing

### What you need

- A New Nintendo 3DS or New 2DS XL with the Homebrew Launcher, or an original 3DS or 2DS that can install CIAs (see
  [Original 3DS and 2DS](#original-3ds-and-2ds)).
- Shredder's Revenge installed through Steam on a Windows PC. Survival mode also needs its Dimension Shellshock DLC.
- About 2 GB of free space on the PC while building, and about 550 MB on the SD card.

### Installing

1. Download `TMN3DS-<version>-windows.zip` from [Releases](https://github.com/LiamTrader43/TMN3DS/releases) and unzip it.
2. Run `TMN3DS Data Builder\TMN3DS Data Builder.exe`. It finds your game through Steam; if it doesn't, click Browse and
   pick the game's folder (`...\steamapps\common\TMNT`).
3. Pick an output folder (or your SD card) and click **Build**. It takes a while.
4. Copy the `3ds` folder from the output folder to the root of your SD card, merging it with the one that's there.
   That puts `TMN3DS.3dsx` in `/3ds/` and the game's data in `/3ds/TMN3DS/`.
5. Start TMN3DS from the Homebrew Launcher. Or install `TMN3DS.cia` from the zip with FBI and start it from the HOME
   Menu.

Your progress is saved in `/3ds/TMN3DS/story.sav` and your options in `/3ds/TMN3DS/settings.cfg`.

### Original 3DS and 2DS

These need the CIA instead of the `.3dsx`: only the CIA gets the 80 MB memory mode the game needs on them. Copy
`TMN3DS.cia` from the zip to your SD card and install it with FBI. The game's data goes in `/3ds/TMN3DS/` as above.

### Bringing over your PC save

The Data Builder can bring your PC progress over as it builds: story progress, power levels, achievements and survival
progress. Tick **Bring over my PC save** (it finds your save through Steam; Browse picks another) and it writes the save
as `3ds/TMN3DS/story.sav` in the output folder. If there's already a `story.sav` there, it asks first and keeps the old
one as `story.sav.bak`. Copying it to the SD card replaces the progress there, so keep a copy of the card's `story.sav`.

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

Run `make` first. The CIA also needs `makerom` (from Project_CTR) in `$DEVKITPRO/tools/bin`. In devkitPro's shell:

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

`--list` shows the steps; `--from <step>` and `--only <step>` rerun part of it.

`tools/extractor_gui.py` is the Data Builder's window. `py tools/release/make_release.py --version <v> --game <gameDir>`
makes the release zip: the Data Builder frozen with PyInstaller, a self-contained TMNTExtract, tex3ds, ffmpeg, dspadpcm,
`TMN3DS.3dsx` and `TMN3DS.cia` (built with `RELEASE=1` and libctru's default icon). It needs PyInstaller and the .NET 8
SDK, and writes `dist/TMN3DS-<v>-windows.zip`.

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
