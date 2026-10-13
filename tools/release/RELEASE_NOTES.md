# TMN3DS 0.1

The first release of TMN3DS: Teenage Mutant Ninja Turtles: Shredder's Revenge on the New Nintendo 3DS.

**You need your own copy of the game** (the Windows Steam version). This download doesn't include any of its files. The
TMN3DS Data Builder in it makes them from your copy.

## Installing

1. Unzip `TMN3DS-0.1-windows.zip`.
2. Run `TMN3DS Data Builder\TMN3DS Data Builder.exe`. It finds the game through Steam; if it doesn't, pick the game's
   folder (`...\steamapps\common\TMNT`).
3. Pick an output folder (or your SD card) and click **Build**. It takes a while, and needs about 1 GB free while it
   runs.
4. Copy the `3ds` folder it made to the root of your SD card (about 400 MB), merging it with the one that's there.
5. Start TMN3DS from the Homebrew Launcher.

## What's in it

- **Arcade mode**: all 16 episodes, every enemy and boss.
- **All 11 characters**: Leonardo, Michelangelo, Raphael, Donatello, April, Splinter, Casey Jones, Usagi, Karai, Mondo
  Gecko and Mona Lisa, with their palettes.
- Easy, normal and hard, with lives, continues and game over.
- Super attacks for every character.
- The title screen, the difficulty and character select, title cards, the story intro, stage and character endings,
  the credits.
- The pause menu, with volume and screen shake options and the move list (with the 3DS's buttons).
- The game's music, sound effects and voices.

The gameplay is ported from the original engine and verified frame by frame against recordings of the real game.

## Controls

Circle Pad / D-Pad move (double-tap to run) · B jump · Y attack · A backflip · X super attack · L taunt · START pause

## Not in this release

- Radical Mode
- Story mode and survival mode
- Co-op and online play
- The main menu (the title goes straight to the difficulty select) and unlocks (every character is available)

## Known issues

- Only tested on the New 3DS family. The original 3DS and 2DS aren't supported.
- The bottom screen shows developer stats (frame times, memory). The pause menu's Debug Menu item has the developer
  options (stage and character select, collision view).

## Included programs

The Data Builder bundles Python, NumPy, Pillow, the .NET runtime, FFmpeg (GPL) and tex3ds (GPL-3.0), each under its
own license. See `THIRD_PARTY.txt` for the licenses and links to the source code.
