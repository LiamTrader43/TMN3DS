// The game's sound (Paris.Engine.Audio.AudioManager, SFX, SFXGroup, SFXChannel, Song) on the 3DS DSP.
//
// Every sound's logic runs as in the game whatever audio a level has loaded: its instances play for the sound's
// own length (the game's 48 kHz one, at the instance's pitch), so cooldowns, channels, queued plays and the random
// picks (variant, chance, pitch: the game's shared random generator) come out the same. The audio itself is DSP-ADPCM
// (tools/pack_sounds.py): a level's bank and the player character's, and music streamed from the data.
#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

// The game's shared random generator, as the scene draws from it (ParisMath.GetRandom(int, int) inclusive and
// GetRandom(float, float); site names as the game's call stacks).
typedef struct {
	int   (*randInt)(void* ctx, const char* site, int start, int end);
	float (*randFloat)(void* ctx, const char* site, float start, float end);
	void* ctx;
} AudioRandom;

// Starts the DSP (false if it can't: no dspfirm.cdc; the logic runs silently then) and reads sound/sounds.bin.
// (Again while it's running: nothing; it keeps its banks, songs and sounds.)
bool audioInit(void);
void audioExit(void);
bool audioHasDSP(void);
void audioSetRandom(const AudioRandom* random);
// Loads sound/<name>.bnk's audio (a level's or a character's) / frees all loaded banks.
bool audioLoadBank(const char* name);
void audioFreeBanks(void);
// ...all but the one of that name (its sounds kept: a character's, from one stage to the next)
void audioFreeBanksExcept(const char* keep);
bool audioBankLoaded(const char* name);
// ...that one freed, the others kept (a co-op player's character gone from the game: its sounds; what plays of it stops)
void audioFreeBank(const char* name);
// Every sound and its instances back to silent and stopped (a new level).
void audioResetAll(void);
// A player joining a co-op game as it goes: every sound's state as at a stage's start, and the sounds' clock from 0, on
// both 3DSes alike (their sounds' state isn't copied: what plays draws from the game's generator)
void audioJoinReset(void);

// AudioManager.GetSFXIDByName: a sound's or group's index (-1 if none).
int  audioFind(const char* name);
// AudioManager.PlaySound (the index or name): a sound plays (or a group picks one); playerID -1 for none.
void audioPlay(int id, int playerID);
void audioPlayName(const char* name);
// ...a sound played alike on every 3DS of a co-op game (its logic the same on each), heard on this one only if `heard`
// (a player's menu sound: its own 3DS's)
void audioPlayHeard(const char* name, bool heard);
void audioStop(int id, bool immediate);
void audioStopName(const char* name, bool immediate);
bool audioIsPlaying(int id);
bool audioIsLooped(int id); // (a sound's own; a group's is never)
void audioStopAll(void);
void audioPauseAll(bool paused);
// AudioManager.Tick: queued plays, cooldowns, looping sounds kept only while played each frame, channels, music.
// (And the port's own: the voice line when the system wakes up.)
void audioTick(float dt);
// The port's own: whose character select line (VO\<name>\Selected, a characters.bin name) plays when the system wakes
// up (its lid opened); NULL: a random character's (the menus)
void audioSetWakeVoice(const char* character);

// AudioManager.PlayMusic / StopMusic (music/<song>.mus; the intro is in the same file).
void audioPlayMusic(const char* song, const char* intro, bool loop, bool allowResume, float volume);
// The port's: a sound effect of its own file (music/<name>.mus, played once as the music is, at the sounds' volume:
// the logo screen's, SoundEffect content of their own the game plays at FinalSoundVolume). audioStopMusic stops it.
void audioPlaySoundStream(const char* name);
void audioStopMusic(float fadeDuration);
// AudioManager.MasterVolume, MusicVolume, SoundVolume, VoiceOverVolume (0 to 1; the options'), kept across audioInit
void audioSetVolumes(float master, float music, float sound, float voice);
void audioGetVolumes(float* master, float* music, float* sound, float* voice);
// The volumes the port starts with (the settings' mix: master 35%, music 42%, sound and voice 75%): the options'
// Reset to defaults
void audioResetVolumes(void);
// The options' Track selection (SettingsSaveGame.StaticTrackSelection's AudioManager.SetMusicSearchPath("Remix")):
// a song played from now on from music/Remix/<song>.mus when there's one, its original's otherwise
void audioSetRemix(bool on);
// The DSP's output silent or not, nothing of the sounds' own state changed (the recorder build's fast-forward)
void audioMuteOutput(bool mute);
const char* audioCurrentMusic(void);
// A player joining a co-op game as it goes: the song playing (or the one coming, the current one fading out for it; ""
// none), whether it's in its intro yet, its loop and volume, and the place playing in it (the block, the sample in it;
// AUDIO_NO_PLACE: from its start): the joining 3DS plays the same from the same place (audioPlayMusicFrom)
#define AUDIO_NO_PLACE 0xFFFFFFFFu
void audioMusicNow(char* song, size_t size, bool* inIntro, bool* loop, float* volume, uint32_t* block, uint32_t* sample);
// ...a song from a place (audioMusicNow's, as it was at `stamp`, osGetTime's): from where it's got to since, the song
// playing now stopped at once
void audioPlayMusicFrom(const char* song, bool intro, bool loop, float volume, uint32_t block, uint32_t sample,
                        uint64_t stamp);
// The music's own tick alone (its stream fed, its fades), no sound's state changed: a game held while a player joins
void audioMusicTick(float dt);
// A song read whole into memory now (the regular heap): played from there, not streamed from the card. Kept until
// audioFreePreloadedMusic (or audioExit), which stops it first if it's the one playing.
bool audioPreloadMusic(const char* song);
void audioFreePreloadedMusic(void);
// Memory the loaded banks take (bytes).
uint32_t audioBankBytes(void);
// The most DSP voices sound effects have used at once, and the plays that found none free.
void audioVoiceStats(int* peak, int* fails);
