# Making a release (1.0.1 and on)

1. **Fix, commit and push.** The release's tag is made from `main` when the release is published.

2. **Build it:**

   ```powershell
   py tools/release/make_release.py --version 1.0.1
   ```

   It builds the CIA with `RELEASE=1` (the version shows on the title screen and in FBI), checks the app for the
   Stage 15 crash's instruction pattern (`scan_crash_pattern.py`; it stops if it finds it), and writes
   `dist/TMN3DS-1.0.1-windows.zip` and `dist/TMN3DS-1.0.1.elf`. Its last lines are the zip's and the CIA's SHA-256.
   Keep the `.elf`: it turns the addresses in a player's `crash.txt` into function names
   (`arm-none-eabi-addr2line -f -e TMN3DS-1.0.1.elf <address>`).

3. **Do players need to rebuild their data?** Only when what the Data Builder makes has changed. See what changed in
   the data tools since the last release:

   ```powershell
   git diff --stat v1.0.0 HEAD -- tools/*.py tools/TMNTExtract tools/dspadpcm tools/t3xz
   ```

   Nothing listed, or only comments and paths (`git diff v1.0.0 HEAD -- <file>` shows them): no rebuild. Anything else:
   build the data with the new zip's Data Builder and compare it with the last release's (same files, same bytes: no
   rebuild). A new `LVL_VERSION` (`tools/level_format.py`) always needs
   one: the app can't load the old levels.

4. **Test it on a console.** Install the new CIA over the old one with FBI (saves and options stay), check the title
   screen's version, and play a stage of each mode.

5. **Make the release** as a draft, then add the files:

   ```powershell
   gh release create v1.0.1 --draft --title "TMN3DS 1.0.1" --notes-file notes.md
   ```

   Upload `TMN3DS-1.0.1-windows.zip` and `TMN3DS.cia` (from `build/release/TMN3DS-1.0.1-windows/`). On a connection
   that drops big uploads, use the release page in the browser. When replacing a file, upload the new one before
   removing the old.

6. **The notes:** what changed, "Rebuild your data: yes/no" (from step 3), and the SHA-256 table from step 2. Then
   publish, and add the version to the GBAtemp thread's changelog.
