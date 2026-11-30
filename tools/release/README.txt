TMN3DS: Teenage Mutant Ninja Turtles: Shredder's Revenge on the Nintendo 3DS
============================================================================

TMN3DS is a reimplementation of the game's engine. It doesn't include any of the game's files: you make them
from your own copy of the game (the Windows Steam version) with the Data Builder in this download.

What you need
- A Nintendo 3DS, 2DS, New 3DS or New 2DS XL with custom firmware and FBI (to install the CIA).
- Teenage Mutant Ninja Turtles: Shredder's Revenge installed on this PC through Steam. Survival mode also needs its
  Dimension Shellshock DLC.
- About 2 GB of free space while building, and about 650 MB on the SD card.

Steps
1. Put your 3DS's SD card in this PC.
2. Run "TMN3DS Data Builder\TMN3DS Data Builder.exe". The first time, Windows may say "Windows protected your PC",
   because the program isn't signed. If it does, click "More info", then "Run anyway". The Data Builder finds your
   game through Steam and your SD card. If it doesn't, click Change under either one: pick the game's folder
   (...\steamapps\common\TMNT), or a folder on this PC to copy to the SD card later.
3. Click Build. It takes 5 to 15 minutes and puts the game's data in /3ds/TMN3DS/ on the card. (If you built into a
   folder, copy the "3ds" folder in it to the root of your SD card, merging it with the one that's there.)
4. Copy TMN3DS.cia (next to this file) to your SD card, install it with FBI, and start TMN3DS from the HOME Menu.

Your progress is saved in /3ds/TMN3DS/story.sav and your options in /3ds/TMN3DS/settings.cfg.

Your PC progress: leave "Bring over my PC save" on, and the Data Builder converts your PC save (the newest one found
through Steam; the settings button picks another) into /3ds/TMN3DS/story.sav: story progress, power levels,
achievements and survival. If there's already a story.sav there, it asks first, and keeps the old one as story.sav.bak.

If the build stops, "Show log" says why. "Check tools" (bottom right) makes sure everything it needs is there.

DLC: Survival mode comes from the Dimension Shellshock DLC, and Steam only downloads its files when you own it. A build
from a copy of the game without them has no Survival in the main menu (the log says "DLC Dimension Shellshock
(Survival): not in the game's install, left out"). Buy and install the DLC, then build again to get it.

If the game crashes: Luma3DS shows its crash screen, and TMN3DS first writes what went wrong to /3ds/TMN3DS/crash.txt
on the SD card. Please include that file when you report the crash.
