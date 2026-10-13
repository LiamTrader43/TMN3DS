# TMN3DS

A port of **Teenage Mutant Ninja Turtles: Shredder's Revenge** to the New Nintendo 3DS.

TMN3DS is a reimplementation of the game's engine in C. Every gameplay system is ported from the original and checked
against recordings of the real game. **It includes none of the game's files.** You make them from your own copy of the
game (the Windows Steam version) with the TMN3DS Data Builder.

## Playing

### What you need

- A New Nintendo 3DS or New 2DS XL with the Homebrew Launcher. The original 3DS and 2DS haven't been tested.
- Shredder's Revenge installed through Steam on a Windows PC.
- About 1 GB of free space on the PC while building, and about 400 MB on the SD card.

### Installing

1. Download `TMN3DS-<version>-windows.zip` from [Releases](https://github.com/LiamTrader43/TMN3DS/releases) and unzip it.
2. Run `TMN3DS Data Builder\TMN3DS Data Builder.exe`. It finds your game through Steam; if it doesn't, click Browse and
   pick the game's folder (`...\steamapps\common\TMNT`).
3. Pick an output folder (or your SD card) and click **Build**. It takes a while.
4. Copy the `3ds` folder from the output folder to the root of your SD card, merging it with the one that's there.
   That puts `TMN3DS.3dsx` in `/3ds/` and the game's data in `/3ds/TMN3DS/`.
5. Start TMN3DS from the Homebrew Launcher.

### Controls

| Button | Action |
| --- | --- |
| Circle Pad / D-Pad | Move (double-tap to run) |
| B | Jump (twice quickly: super jump) |
| Y | Attack (hold: heavy swing) |
| A | Backflip (with a direction: roundoff) |
| X | Super attack |
| L | Taunt |
| START | Pause |

The pause menu's Move List shows every move with the 3DS buttons.

### What's in it

- Arcade mode: all 16 episodes, every enemy and boss.
- All 11 playable characters with their palettes.
- Easy, normal and hard difficulty, lives and continues, game over.
- Every character's super attacks (ground, dive and flying).
- The title screen, difficulty and character select, stage title cards, the story intro, the stage endings, the
  character endings and the credits.
- The pause menu: options (volume and screen shake, saved to the SD card) and the move list.
- The game's music, sound effects and voices.

### What isn't

- Radical Mode.
- Story mode (its map, challenges, collectables, cameos and saves) and survival mode.
- Co-op and online play.
- The main menu: the title goes straight to the arcade's difficulty select.
- Unlocks: every character is available from the start.

## Building from source

### The 3DS app

Needs [devkitPro](https://devkitpro.org/) with devkitARM, libctru and citro2d.

```sh
make
```

This builds `TMN3DS.3dsx`. The game data goes in the SD card's `/3ds/TMN3DS/` (see below). If there's an `icon.png` in
the repo's root, the app uses it as its icon; `py tools/make_icon.py <gameDir> icon.png` makes one from your copy of the
game. Don't commit it: it's the game's art.

### The game data

`tools/build_romfs.py` runs every step from the game's install to the data folder: TMNTExtract exports what the port
needs, then the `tools/pack_*.py` scripts pack it for the 3DS.

```sh
py tools/build_romfs.py "<gameDir>" romfs --work extracted
```

It needs:
- TMNTExtract: `dotnet build -c Release tools/TMNTExtract -p:GameDir=<gameDir>`. It compiles against the game's
  assemblies and loads them from your install; they're never copied.
- Python 3 with numpy and Pillow.
- tex3ds (devkitPro).
- ffmpeg (on PATH, or set `FFMPEG`).
- `tools/dspadpcm/dspadpcm.exe`, built from `tools/dspadpcm/dspadpcm.c`.

`--list` shows the steps; `--from <step>` and `--only <step>` rerun part of it.

`tools/extractor_gui.py` is the Data Builder's window. `tools/release/make_release.py --version <v>` makes the
release zip: the Data Builder frozen with PyInstaller, a self-contained TMNTExtract, tex3ds, ffmpeg, dspadpcm and
`TMN3DS.3dsx` (with libctru's default icon). It writes `dist/TMN3DS-<v>-windows.zip`.

### Verifying against the game

The port is checked frame by frame against the real game. TMNTExtract's `scene` command runs a whole stage headless
in the game's own engine with a scripted player and records every object's state and every random number drawn.
`tools/scene_test` replays that run through the port's C code and reports the first frame that differs.

```sh
bash tools/scene_test/run.sh
```

`run.sh` replays a Stage 1 recording; every stage has recordings, and all of them replay exactly.

## Legal

TMN3DS is a fan project, not affiliated with or endorsed by Dotemu, Tribute Games, Paramount or Nickelodeon. Teenage
Mutant Ninja Turtles and Shredder's Revenge belong to their owners. The repository and the releases contain none of the
game's code, art, audio or text. Never commit or share them: `extracted/`, `romfs/` and `decompiled/` are ignored for
that reason. To play you need your own copy of the game.

The release bundles third-party programs under their own licenses; see `THIRD_PARTY.txt` in the release.
