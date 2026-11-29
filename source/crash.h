// A crash (a CPU exception in one of the game's threads: a bad memory access, an undefined instruction) adds a report
// to sdmc:/3ds/TMN3DS/crash.txt: the version, the date, where in the game it was, the exception, the registers and the
// stack's words that point into the program (each one resolved with that version's .elf:
// arm-none-eabi-addr2line -f -e TMN3DS.elf <address>). The crash then goes on as if nothing had caught it (Luma3DS's
// exception screen). Needs Luma3DS, whose kernel hands a process its own CPU exceptions; without it nothing's written.
#pragma once

// Catches the calling thread's crashes, its name in the report ("main" first: then also every thread's without its own)
void crashCatch(const char* thread);
// Where in the game ("Stage_05 room 2", "menu"), and its frames counted from 0 (the playtest log's context and frames)
void crashSetWhere(const char* where);
void crashNewStage(void);
void crashFrame(void);
