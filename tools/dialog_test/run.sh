#!/bin/sh
# Builds the dialog layout test and lays out the story cutscenes' dialogs (compare with TMNTExtract dialoglines).
set -e
cd "$(dirname "$0")/../.."
gcc -O2 -std=c11 -Wall -Wextra -Isource tools/dialog_test/dialog_test.c source/dialog.c -o tools/dialog_test/dialog_test.exe
tools/dialog_test/dialog_test.exe romfs StoryIntro StoryEnding PizzaParty Stage16_CharacterEnding_April \
    Stage16_CharacterEnding_Casey Stage16_CharacterEnding_Donatello Stage16_CharacterEnding_Karai \
    Stage16_CharacterEnding_Leo Stage16_CharacterEnding_Michelangelo Stage16_CharacterEnding_Mona \
    Stage16_CharacterEnding_Mondo Stage16_CharacterEnding_Raphael Stage16_CharacterEnding_Splinter \
    Stage16_CharacterEnding_Usagi
