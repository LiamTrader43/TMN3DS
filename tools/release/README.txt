TMN3DS: Teenage Mutant Ninja Turtles: Shredder's Revenge on the Nintendo 3DS
============================================================================

TMN3DS is a reimplementation of the game's engine. It doesn't include any of the game's files: you make them
from your own copy of the game (the Windows Steam version) with the Data Builder in this download.

What you need
- A New Nintendo 3DS or New 2DS XL with the Homebrew Launcher, or an original 3DS or 2DS that can install CIAs.
- Teenage Mutant Ninja Turtles: Shredder's Revenge installed on this PC through Steam. Survival mode also needs its
  Dimension Shellshock DLC.
- About 2 GB of free space while building, and about 550 MB on the SD card.

Steps
1. Run "TMN3DS Data Builder\TMN3DS Data Builder.exe".
2. It finds your game through Steam. If it doesn't, click Browse and pick the game's folder
   (...\steamapps\common\TMNT).
3. Pick an output folder (or your SD card), then click Build. It takes a while.
4. When it's done, copy the "3ds" folder from the output folder to the root of your SD card, merging it with the
   one that's there. This puts TMN3DS.3dsx in /3ds/ and the game's data in /3ds/TMN3DS/.
5. Start TMN3DS from the Homebrew Launcher. Or install TMN3DS.cia (next to this file) with FBI and start it from the
   HOME Menu.

Original 3DS and 2DS: these need the CIA instead of the .3dsx, because only the CIA gets the 80 MB memory mode the game
needs on them. Copy TMN3DS.cia to your SD card and install it with FBI. The game's data goes in /3ds/TMN3DS/ as above.

Your progress is saved in /3ds/TMN3DS/story.sav and your options in /3ds/TMN3DS/settings.cfg.

Your PC progress: tick "Bring over my PC save" before you click Build, and the Data Builder converts your PC save
(found through Steam; Browse picks another) into 3ds/TMN3DS/story.sav in the output folder: story progress, power
levels, achievements and survival. Copying it to the SD card replaces the progress there, so keep a copy of the card's
story.sav first.

If the build stops, the log in the window says why. "Check tools" makes sure everything it needs is there.

DLC: Survival mode comes from the Dimension Shellshock DLC, and Steam only downloads its files when you own it. A build
from a copy of the game without them has no Survival in the main menu (the log says "DLC Dimension Shellshock
(Survival): not in the game's install, left out"). Buy and install the DLC, then build again to get it.
