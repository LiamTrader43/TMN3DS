# TMN3DS 0.1

The first release of TMN3DS: Teenage Mutant Ninja Turtles: Shredder's Revenge on the Nintendo 3DS.

**You need your own copy of the game** (the Windows Steam version). This download doesn't include any of its files. The
TMN3DS Data Builder in it makes them from your copy.

## Installing

1. Unzip `TMN3DS-0.1-windows.zip`.
2. Run `TMN3DS Data Builder\TMN3DS Data Builder.exe`. It finds the game through Steam; if it doesn't, pick the game's
   folder (`...\steamapps\common\TMNT`).
3. Pick an output folder (or your SD card) and click **Build**. It takes a while, and needs about 2 GB free while it
   runs.
4. Copy the `3ds` folder it made to the root of your SD card (about 550 MB), merging it with the one that's there.
5. Start TMN3DS from the Homebrew Launcher. Or install `TMN3DS.cia` from the zip with FBI and start it from the HOME
   Menu.

**On an original 3DS or 2DS**, use the CIA instead of the `.3dsx`: only the CIA gets the 80 MB memory mode the game needs
on them.

## What's in it

- **Story mode**: the world map, all 16 episodes, challenges, collectables, cameos, side missions, power levels, the
  Turtle Lair and saved progress.
- **Arcade mode**: all 16 episodes, every enemy and boss.
- **Survival mode** (with the Dimension Shellshock DLC): all six dimensions, perks, arena modifiers, mutations, crystals
  and the palettes they unlock, the Crystal Collection and Dimension Skip.
- **All 30 achievements**, tracked in the Turtle Lair's Dojo.
- **All 11 characters**: Leonardo, Michelangelo, Raphael, Donatello, April, Splinter, Casey Jones, Usagi, Karai, Mondo
  Gecko and Mona Lisa, with their palettes (the four DLC characters when their files are in your install). Casey Jones
  unlocks when you finish Story mode.

The gameplay is ported from the original engine and verified frame by frame against recordings of the real game.

## Controls

Circle Pad / D-Pad move (double-tap to run) · B jump · Y attack · A backflip · X super attack · L taunt (at maximum Ninja
Power, once unlocked: Radical Mode) · START pause

## Not in this release

- Co-op and online play, including Survival's leaderboards
- Custom Game and control remapping
- A language option
- Stereoscopic 3D (the 3D slider does nothing)

## Known issues

- The pause menu still has a Debug menu item with the developer options (stage and character select, collision view,
  debug stats on the bottom screen).

## Included programs

The Data Builder bundles Python, NumPy, Pillow, the .NET runtime, FFmpeg (GPL) and tex3ds (GPL-3.0), each under its
own license. See `THIRD_PARTY.txt` for the licenses and links to the source code.
