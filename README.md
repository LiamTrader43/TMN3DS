![TMN3DS](docs/banner.png)

# TMN3DS

A port of **Teenage Mutant Ninja Turtles: Shredder's Revenge** to the Nintendo 3DS.

TMN3DS is a reimplementation of the game's engine in C. Every gameplay system is ported from the original and checked
against recordings of the real game. **It includes none of the game's files.** You make them from your own copy of the
game (the Windows version, from Steam or the Epic Games Store) with the TMN3DS Data Builder.

<p align="center">
  <img src="https://github.com/user-attachments/assets/e09c99be-42a9-407c-9178-e52fcc691271" width="800" alt="Leonardo fighting Foot Soldiers in Episode 1 on the 3DS">
</p>

<p align="center">
  <img src="https://github.com/user-attachments/assets/9ace72ba-383d-4cdc-9d11-2078407ddcbd" width="49%" alt="Leonardo fighting Bebop">
  <img src="https://github.com/user-attachments/assets/5e0c5ebe-476c-44ec-8b07-e25a038cb01c" width="49%" alt="Michelangelo in Radical Mode">
  <img src="https://github.com/user-attachments/assets/733b13f3-4f3b-49c6-8e42-2ac9fd140059" width="49%" alt="April O'Neil in Survival mode">
  <img src="https://github.com/user-attachments/assets/a533b7cc-4e1c-4ad0-9145-2bff65ff22ce" width="49%" alt="The Story mode world map">
</p>

<p align="center">
  <img src="https://github.com/user-attachments/assets/a2cf186e-ec61-485d-a734-b6fbcb02748c" width="100%" alt="The same frame of Episode 1 on PC and on the 3DS">
  <br>
  <em>The same frame on PC and on the 3DS. The dashed box shows the part of the PC picture that fits on the 3DS screen.</em>
</p>

## Playing

### What you need

- Any 3DS or 2DS model, original or New, with custom firmware and FBI (to install the CIA).
- Shredder's Revenge installed on a Windows PC, from Steam or the Epic Games Store. Survival mode also needs its
  Dimension Shellshock DLC.
- About 2 GB of free space on the PC while building, and about 650 MB on the SD card.

### Installing

1. Download `TMN3DS-<version>-windows.zip` from [Releases](https://github.com/LiamTrader43/TMN3DS/releases) and unzip it.
2. Put your 3DS's SD card in your PC and run `TMN3DS Data Builder\TMN3DS Data Builder.exe`. The first time, Windows
   may say "Windows protected your PC", because the program isn't signed. If it does, click **More info**, then
   **Run anyway**. The Data Builder finds your game through Steam, and your SD card. If it doesn't (or you have the
   Epic Games Store version), click **Change** under either one: pick the game's folder (`...\steamapps\common\TMNT`
   on Steam, or wherever the Epic Games Launcher installed it), or a folder on your PC to copy to the SD card later.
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
| L | Cheer up an ally next to you (costs 2 health points); hold next to a downed ally: revive them |
| R | Taunt (at maximum Ninja Power, once unlocked: Radical Mode) |
| START | Pause (hold during a cutscene: skip it) |

The pause menu's Move List shows every move with the 3DS buttons.

### Playing together

Two players can play Story, Arcade and Survival together over local wireless, each on their own 3DS. An Old 3DS and a
New 3DS can play together. Each 3DS needs TMN3DS and game data from the Data Builder, and they have to match: the same
version of TMN3DS, and data built from the same version of the game with the same DLC. The two 3DSes each run the game
and send each other only their button presses, so any difference would make them drift apart.

1. On one 3DS, pick a mode, then press **Y** (**Party Up**) in the character select and choose **Create party**.
2. On the other, press **Y** on the main menu or in a character select, choose **Join Friends**, and pick the party.
   The list shows each party's mode and difficulty.
3. Both pick a hero. When both are ready, the host's **A** starts the game.

The host doesn't have to wait: their **A** starts the game alone, with the party left open. A game that's going can take
the second player too, if its host makes a party in it (**Y** in the pause menu or on the world map). The other 3DS joins
it through **Join Friends** in the same way. The host's game waits while the newcomer's 3DS loads the stage and gets
a copy of the game, which can take up to about half a minute. The newcomer then picks a hero on their part of the
HUD: left and right for the hero, up and down for the palette, and **A** to jump in. A Survival run can be joined only
in its first three waves.

- **Story mode:** each player keeps their own save, with their heroes' power levels. The world map, the open episodes
  and the challenges already done are the host's. What you finish, complete or find together is saved on both 3DSes.
- **Arcade mode:** the continues are shared. A player who loses their last life while the other is still playing can
  spend one on their part of the HUD, and pick a hero again.
- **Achievements:** each player's count on their own 3DS.
- **Leaving:** **Return to main menu** in the pause menu leaves the game, and the other player plays on alone. If the
  other 3DS stops answering, the game says "Waiting for the other 3DS..." and **START+SELECT** leaves.

While you're in a party, closing the lid doesn't put the 3DS to sleep, so the other player isn't left waiting.

### What's in it

- Story mode: the world map, all 16 episodes, challenges, collectables, cameos, side missions, power levels, the Turtle
  Lair and saved progress.
- Arcade mode: all 16 episodes, every enemy and boss.
- Survival mode (with the Dimension Shellshock DLC): all six dimensions, perks, arena modifiers, mutations, crystals and
  the palettes they unlock, the Crystal Collection and Dimension Skip.
- Two-player co-op over local wireless in every mode, with joining and leaving a game as it goes (see
  [Playing together](#playing-together)).
- All 30 achievements, tracked in the Turtle Lair's Dojo.
- All 11 playable characters with their palettes (the four DLC characters when their files are in your install). Casey
  Jones unlocks when you finish Story mode.

### What isn't

- Online play over the internet, including Survival's leaderboards.
- Co-op for more than two players, or for two players on one 3DS.
- Custom Game and control remapping.
- A language option.
- Stereoscopic 3D: normal builds ignore the 3D slider (see [The 3DS app](#the-3ds-app)).

## FAQ

**Do I need the game?** Yes: Shredder's Revenge for Windows, from Steam or the Epic Games Store. TMN3DS includes none
of its files. The Data Builder makes the 3DS data from your copy.

**Which versions work?** The Windows version from Steam or the Epic Games Store. The Data Builder reads that version's
files, and loads the game's own code to export them. The console versions and the Microsoft Store / Game Pass version
aren't supported.

**Does it run on an Old 3DS?** Yes, on every 3DS and 2DS model with custom firmware.

**Is there co-op?** Yes, for two players over local wireless, each on their own 3DS. See
[Playing together](#playing-together). There's no online play.

**Does it run in Azahar?** Yes. Install `TMN3DS.cia` with File → Install CIA, and put the data in Azahar's SD card
folder (`%APPDATA%\Azahar\sdmc` in a normal install): pick that folder as the Data Builder's output folder, or copy the
`3ds` folder into it.

**Can I share the data I built, or get it from someone else?** No. The built `3ds/TMN3DS` folder is the game's art,
sound and text. Please don't upload it or link to it: everyone builds their own from their own copy.

### If something goes wrong

- **The build stops.** Click **Show log** in the Data Builder to see why, and **Check tools** (bottom right) to make
  sure everything it needs is there. It needs about 2 GB free while it runs. If the log says the game's install is
  missing files, check them in Steam (the game's Properties → Installed Files → Verify integrity of game files) or in
  the Epic Games Launcher (the game's ⋯ menu in your Library → Manage → Verify).
- **There's no Survival in the main menu.** Survival comes from the Dimension Shellshock DLC, and Steam only downloads
  its files when you own it. The build log says "DLC Dimension Shellshock (Survival): not in the game's install, left
  out". Install the DLC, then build again.
- **The top screen stays black and the bottom screen says it can't read `sdmc:/3ds/TMN3DS/characters.bin`.** The game
  data isn't where TMN3DS looks. The SD card needs the `3ds/TMN3DS` folder the Data Builder made (about 650 MB), at the
  card's root.
- **The bottom screen says the game data on the SD card is from another version of TMN3DS.** A new release can need new
  data. Build it again with the Data Builder from the same release as the `TMN3DS.cia` you installed.
- **A party shows "Different version" in Join Friends, or joining says "Both systems need the same version of TMN3DS
  and the same game data."** Install the same TMN3DS release on both 3DSes, and build both systems' data with that
  release's Data Builder, from the same version of the game with the same DLC. A 3DS whose data has the DLC characters
  can't play with one whose data doesn't.
- **A party says "Local wireless isn't available."** Switch the 3DS's wireless on.
- **FBI can't install the CIA.** Copy `TMN3DS.cia` to the card again, and check its SHA-256 against the one on the
  release page: a file that didn't copy fully won't install.
- **It crashes.** Luma3DS shows its crash screen, and TMN3DS first writes what went wrong to `/3ds/TMN3DS/crash.txt`.
  Please attach that file when you [open an issue](https://github.com/LiamTrader43/TMN3DS/issues).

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
| `BOSS_TEST=<n>` | Every game starts in Stage `<n>`, just before its boss, with the intro cutscenes off |

Give a build with options its own `BUILD=<folder>` and `TARGET=<name>` so it doesn't mix with the normal one.

### The CIA

Run `make` first. The CIA also needs `makerom` (from Project_CTR) and `bannertool` in `$DEVKITPRO/tools/bin`. Its HOME
Menu banner is `tools/cia/banner3d.cgfx`, a 3D model of `docs/banner.png`'s letters and weapons (made with pycgfx) that
the HOME Menu turns itself, faster when the microphone hears something, with a short synthesized guitar chord
(`tools/cia/banner.wav`). The flat picture banner
is still there: `tools/cia/banner.cgfx`, which `py tools/cia/make_banner_cgfx.py` makes from `tools/cia/banner.png`
(256x128); `BANNER=tools/cia/banner.cgfx` builds the CIA with it. In devkitPro's shell:

```sh
sh tools/cia/build_cia.sh
```

This builds `TMN3DS.cia`, version 1.0.2 (`VERSION=x.y.z sh tools/cia/build_cia.sh` for another).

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
  the game's assemblies and loads them from your install; they're never copied. To leave out `-p:GameDir`, set
  `GameDir` in `tools/TMNTExtract/TMNTExtract.local.props` (git ignores it; without it, the game is looked for in
  Steam's default library):

  ```xml
  <Project>
    <PropertyGroup>
      <GameDir>D:\SteamLibrary\steamapps\common\TMNT</GameDir>
    </PropertyGroup>
  </Project>
  ```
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
with `py`.

`py tools/release/make_release.py --version <v>` makes the release zip (`--game <gameDir>` if the game isn't found
through Steam): the window, `builder_cli.py` frozen with PyInstaller beside it, a self-contained TMNTExtract, tex3ds,
ffmpeg, dspadpcm, t3xz, their license files, and `TMN3DS.cia` (built with `RELEASE=1` and the port's own icon, version
`<v>`; no `.3dsx`). It needs PyInstaller, Visual Studio's C++ tools, the .NET 8 SDK, makerom and bannertool, and writes
`dist/TMN3DS-<v>-windows.zip`. `tools/release/RELEASING.md` lists every step of a release, from the build to the
release notes and checksums.

### Verifying against the game

The port is checked frame by frame against the real game. TMNTExtract's `scene`, `survival` and `howtoplay` commands run
the game headless in its own engine with a scripted player and record every object's state and every random number
drawn. `tools/scene_test` replays that run through the port's C code and reports the first frame that differs.

The recordings aren't in the repository: they go in `extracted/scene/`, made from your copy of the game. They can be kept
xz-compressed (`py tools/scene_test/unxz.py --pack <files>`, about 200 times smaller); the test unpacks them as it reads
them. The test needs a native gcc such as MinGW on PATH, not devkitPro's.

```sh
bash tools/scene_test/run.sh
bash tools/scene_test/run_all.sh [filter]
```

`run.sh` builds the test and replays a Stage 1 recording. `run_all.sh` replays the Arcade, Story and How To Play
recordings, 8 at a time; it adds CLion's MinGW to PATH, so change that line if yours is elsewhere. Survival's recordings
go through the same `scene_test` program, with each dimension's level and stage files. Every stage and all six
dimensions have recordings, and all of them replay exactly.

Smaller tests check one system each against its own recordings: `tools/camera_test/run_all.sh`,
`tools/physics_test/run_all.sh` and `tools/player_test/run_all.sh` (each script's first lines name the TMNTExtract
command that records its traces), and `tools/random_test/random_test.c` (the game's random numbers, from `TMNTExtract
random`; build it with `source/random.c`). `tools/dialog_test/run.sh` lays out the story cutscenes' dialog text, to
compare with `TMNTExtract dialoglines`. `tools/net_test/run.sh` tests co-op's lockstep, and the copy of the game a
joining player gets, over a simulated link that drops packets.

## Credits

- **Tribute Games and Dotemu**, for Teenage Mutant Ninja Turtles: Shredder's Revenge.
- **[devkitPro](https://devkitpro.org/)**: devkitARM, libctru, citro3d, citro2d and tex3ds. `source/libctru_apt.c` is
  an altered copy of libctru's `apt.c` (zlib license).
- **[Project_CTR](https://github.com/3DSGuy/Project_CTR)**'s makerom and **bannertool**, for the CIA.
- **[pycgfx](https://github.com/skyfloogle/pycgfx)**, for the 3D HOME Menu banner.
- **[FFmpeg](https://ffmpeg.org/)**, **[Python](https://www.python.org/)**, **[NumPy](https://numpy.org/)**,
  **[Pillow](https://python-pillow.org/)**, **[PyInstaller](https://pyinstaller.org/)** and
  **[.NET](https://dotnet.microsoft.com/)**, in the Data Builder.
- **[Harmony](https://github.com/pardeike/Harmony)**, in TMNTExtract's recordings of the real game.
- **[Azahar](https://azahar-emu.org/)**, for testing.

## Legal

Copyright (C) 2026 LiamTrader43. TMN3DS is free software under the GNU General Public License, version 3; see
[LICENSE](LICENSE).

TMN3DS is a fan project, not affiliated with or endorsed by Dotemu, Tribute Games, Paramount or Nickelodeon. Teenage
Mutant Ninja Turtles and Shredder's Revenge belong to their owners. The repository and the releases contain none of the
game's code, art, audio or text. Never commit or share them: `extracted/`, `romfs/` and `decompiled/` are ignored for
that reason. To play you need your own copy of the game.

The release bundles third-party programs under their own licenses; see `THIRD_PARTY.txt` in the release.
