#include "audio.h"
#include "crash.h"

#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "data.h"

#define DSP_RATE      32728.0f
#define MUSIC_CH_L    0
#define MUSIC_CH_R    1
#define FIRST_SFX_CH  2
#define CHANNELS      24
#define MAX_POOL      2
#define MAX_USERS     16
#define MUSIC_BUFS    4
#define MAX_BANKS     8 // (the How To Play's: its own and its six characters')

// ---- Definitions (sound/sounds.bin) ----

typedef struct {
	uint32_t name;
	float    volume;
	int32_t  maxSounds, playOnlyIfFree;
} ChannelDef;

typedef struct {
	uint32_t id;
	float    volume;
	int32_t  poolSize, loopType, cutOff;
	float    pitchMin, pitchMax;
	int32_t  isVO;
	float    cooldown;
	uint32_t samples48k;
	uint8_t  channels[4];
} SoundDef;

typedef struct {
	uint32_t id;
	float    cooldown;
	int32_t  chance;
	uint32_t first, count;
} GroupDef;

enum { LOOP_NONE, LOOP_LOOP, LOOP_NO_INTERRUPT };
enum { CUT_OFF, CUT_NONE, CUT_MUTE_UNTIL_FREE };
enum { INST_STOPPED, INST_PLAYING, INST_PAUSED };
enum { FADE_NONE, FADE_IN, FADE_OUT, FADED_OUT };

// A sound's audio in a bank: per channel the coefs, the loop history and the frames.
typedef struct {
	int            channels;
	uint32_t       samples;
	const int16_t* coefs[2];
	int16_t        loopHist[2][2];
	const uint8_t* frames[2];
} Audio;

// SoundEffectInstance: plays for the sound's length at its pitch (game time), on DSP channels when it has audio.
typedef struct {
	int    state;
	double start, end;   // game time; end < 0: looping
	double pausedLeft;
	float  pitch, volume;
	int    voice[2];     // DSP channels (-1: none)
} Instance;

// SFX (a sound; groups are SFXGroups).
typedef struct {
	const SoundDef* def;
	const Audio*    audio;
	Instance        inst[MAX_POOL];
	Instance*       order[MAX_POOL]; // _soundEffectInstance (the game's rotation can repeat entries)
	int             count;           // instances (a looping sound has one)
	float           cooldownTimer;
	bool            requestPlay, keepPlaying, muted;
	int             playerIdRequest;
	double          lastPlayed;      // (DateTime.Now; never: -1)
	float           playVolume, mutedVolume;
	int             fadeState;
	float           fadeTimer, fadeDuration;
} Sfx;

typedef struct {
	const GroupDef* def;
	float           cooldownTimer;
	double          lastPlayed;
} Group;

// SFXChannel
typedef struct {
	const ChannelDef* def;
	Sfx*              users[MAX_USERS];
	int               userCount;
} Channel;

static struct {
	void*             blob;
	const ChannelDef* channelDefs;
	const SoundDef*   soundDefs;
	const GroupDef*   groupDefs;
	const uint32_t*   members;
	const char*       strings;
	int               soundCount, groupCount, channelCount;
	// The sounds and groups (a group's place: soundCount + its index) in their names' strcasecmp order, ties in theirs:
	// audioFind's binary search. Its linear search went through ~1500 names a call, ~0.2 ms in Azahar, more on the
	// console, several in a frame where a lot on screen played sounds at once. (NULL: the linear search.)
	uint16_t*         byName;
	Sfx*              sfx;
	// A bit per sound: it has something for its tick to do (a cooldown, a play requested or kept, an instance playing).
	// The others' ticks would do nothing, so audioTick goes by them.
	uint32_t*         awake;
	Group*            groups;
	Channel*          channels;
	Audio*            audio;      // per sound (channels 0: none loaded)
	void*             banks[MAX_BANKS];
	uint32_t          bankSizes[MAX_BANKS];
	char              bankNames[MAX_BANKS][32];
	int               bankCount;
	bool              dsp, ok, paused;
	double            time;       // game time (seconds)
	double            playSeq;    // (orders plays within a frame, as DateTime.Now does)
	AudioRandom       random;
	float             soundVolume, voVolume, musicVolume;
	bool              voiceUsed[CHANNELS];
	uint32_t          voiceFreedTick[CHANNELS]; // (the tick a voice was last let go: see allocVoice)
	uint32_t          ticks;
	int               voicePeak, voiceFails; // (diagnostics: the most voices in use, plays that found none free)
} A;

static const char* str(uint32_t off) { return A.strings + off; }

// The name of a sound (k < soundCount) or group (soundCount + its index)
static const char* entryName(int k) { return k < A.soundCount ? str(A.soundDefs[k].id) : str(A.groupDefs[k - A.soundCount].id); }

static int byNameOrder(const void* a, const void* b)
{
	int ka = *(const uint16_t*)a, kb = *(const uint16_t*)b;
	int c = strcasecmp(entryName(ka), entryName(kb));
	return c ? c : ka - kb;
}

static void wake(const Sfx* s)
{
	int i = (int)(s - A.sfx);
	A.awake[i >> 5] |= 1u << (i & 31);
}

// ParisMath.GetRandom(int, int) inclusive, and GetRandom(float, float), from the shared generator.
static int drawInt(const char* site, int lo, int hi)
{
	return A.random.randInt ? A.random.randInt(A.random.ctx, site, lo, hi) : lo + rand() % (hi - lo + 1);
}

static float drawFloat(const char* site, float lo, float hi)
{
	return A.random.randFloat ? A.random.randFloat(A.random.ctx, site, lo, hi) : lo + (float)rand() / (float)RAND_MAX * (hi - lo);
}

// ---- DSP voices ----

// A free DSP voice: one that wasn't let go this tick or the last, if there's one (a voice cut off and started
// again at once can still be playing out its old buffer: the new sound stutters), else any free one.
#define VOICE_REST_TICKS 2

static int allocVoice(void)
{
	int pick = -1;
	for (int c = FIRST_SFX_CH; c < CHANNELS && pick < 0; c++)
		if (!A.voiceUsed[c] && A.ticks - A.voiceFreedTick[c] >= VOICE_REST_TICKS)
			pick = c;
	for (int c = FIRST_SFX_CH; c < CHANNELS && pick < 0; c++)
		if (!A.voiceUsed[c])
			pick = c;
	if (pick < 0) {
		A.voiceFails++;
		return -1;
	}
	A.voiceUsed[pick] = true;
	int used = 0;
	for (int k = FIRST_SFX_CH; k < CHANNELS; k++)
		used += A.voiceUsed[k];
	if (used > A.voicePeak)
		A.voicePeak = used;
	return pick;
}

static void freeVoice(int* v)
{
	if (*v >= 0) {
		if (A.dsp)
			ndspChnWaveBufClear(*v);
		A.voiceUsed[*v] = false;
		A.voiceFreedTick[*v] = A.ticks;
		*v = -1;
	}
}

static ndspWaveBuf gWaveBufs[CHANNELS];
static ndspAdpcmData gAdpcm[CHANNELS];

static void startVoice(int ch, const Audio* a, int c, bool looping, float pitch, float volume, int pan)
{
	ndspChnReset(ch);
	ndspChnSetInterp(ch, NDSP_INTERP_POLYPHASE);
	ndspChnSetRate(ch, DSP_RATE * powf(2.0f, pitch)); // (XNA's pitch: octaves)
	ndspChnSetFormat(ch, NDSP_FORMAT_MONO_ADPCM);
	ndspChnSetAdpcmCoefs(ch, (u16*)a->coefs[c]);
	float mix[12] = { 0 };
	mix[0] = pan <= 0 ? volume : 0;
	mix[1] = pan >= 0 ? volume : 0;
	ndspChnSetMix(ch, mix);
	ndspWaveBuf* wb = &gWaveBufs[ch];
	memset(wb, 0, sizeof(*wb));
	gAdpcm[ch].index = a->frames[c][0];
	gAdpcm[ch].history0 = looping ? a->loopHist[c][0] : 0;
	gAdpcm[ch].history1 = looping ? a->loopHist[c][1] : 0;
	wb->data_adpcm = (u8*)a->frames[c];
	wb->nsamples = a->samples;
	wb->adpcm_data = &gAdpcm[ch];
	wb->looping = looping;
	ndspChnWaveBufAdd(ch, wb);
}

static void setVoiceVolume(int ch, float volume, int pan)
{
	if (ch < 0 || !A.dsp)
		return;
	float mix[12] = { 0 };
	mix[0] = pan <= 0 ? volume : 0;
	mix[1] = pan >= 0 ? volume : 0;
	ndspChnSetMix(ch, mix);
}

// ---- Instances ----

static bool isLooped(const Sfx* s) { return s->def->samples48k > 0 && s->def->loopType != LOOP_NONE; } // (IsLooped)
static bool hasSound(const Sfx* s) { return s->def->samples48k > 0; } // (_soundEffect != null)

static void instUpdate(Instance* in)
{
	if (in->state == INST_PLAYING && in->end >= 0 && A.time >= in->end) {
		in->state = INST_STOPPED;
		freeVoice(&in->voice[0]);
		freeVoice(&in->voice[1]);
	}
}

static int instState(Instance* in)
{
	instUpdate(in);
	return in->state;
}

static void instStop(Instance* in)
{
	in->state = INST_STOPPED;
	freeVoice(&in->voice[0]);
	freeVoice(&in->voice[1]);
}

static void instApplyVolume(Instance* in)
{
	setVoiceVolume(in->voice[0], in->volume, in->voice[1] >= 0 ? -1 : 0);
	setVoiceVolume(in->voice[1], in->volume, 1);
}

// SoundEffectInstance.Play (stopped: from the start)
static void instPlay(Sfx* s, Instance* in)
{
	if (in->state == INST_PLAYING)
		return;
	in->state = INST_PLAYING;
	wake(s);
	in->start = A.time;
	bool loop = s->def->loopType != LOOP_NONE;
	in->end = loop ? -1 : A.time + (double)s->def->samples48k / 48000.0 / pow(2.0, in->pitch);
	const Audio* a = s->audio;
	if (A.dsp && a && a->channels > 0) {
		in->voice[0] = allocVoice();
		in->voice[1] = a->channels > 1 ? allocVoice() : -1;
		if (in->voice[0] >= 0)
			startVoice(in->voice[0], a, 0, loop, in->pitch, in->volume, a->channels > 1 ? -1 : 0);
		if (in->voice[1] >= 0)
			startVoice(in->voice[1], a, 1, loop, in->pitch, in->volume, 1);
	}
}

// ---- SFX ----

static bool sfxIsPlaying(Sfx* s)
{
	if (!hasSound(s))
		return false;
	for (int i = 0; i < s->count; i++)
		if (instState(s->order[i]) == INST_PLAYING)
			return true;
	return false;
}

static float sfxVolume(const Sfx* s) { return hasSound(s) && s->count > 0 ? s->order[0]->volume : s->playVolume; }

static void setVolumeDirect(Sfx* s, float v)
{
	if (!hasSound(s))
		return;
	for (int i = 0; i < s->count; i++) {
		s->order[i]->volume = v;
		instApplyVolume(s->order[i]);
	}
}

static void setVolumeInternal(Sfx* s, float v, bool ignoreMuted)
{
	if (s->muted && !ignoreMuted)
		s->mutedVolume = v * s->playVolume;
	else
		setVolumeDirect(s, v * s->playVolume);
}

static void setMuted(Sfx* s, bool m)
{
	if (m) {
		if (!s->muted) {
			s->mutedVolume = sfxVolume(s);
			setVolumeInternal(s, 0, true);
		}
	} else {
		setVolumeDirect(s, s->mutedVolume);
	}
	s->muted = m;
}

static void sfxSetVolume(Sfx* s, float v)
{
	if (s->fadeState == FADE_NONE)
		setVolumeInternal(s, v, false);
}

static bool wantsToPlay(const Sfx* s) { return s->requestPlay; }

// SFXChannel
static void channelCleanup(Channel* ch)
{
	for (int i = ch->userCount - 1; i >= 0; i--) {
		Sfx* u = ch->users[i];
		if (!sfxIsPlaying(u) && !wantsToPlay(u)) {
			memmove(&ch->users[i], &ch->users[i + 1], (size_t)(ch->userCount - i - 1) * sizeof(Sfx*));
			ch->userCount--;
			for (int k = 0; k < ch->userCount; k++) {
				Sfx* o = ch->users[k];
				if (o->def->cutOff == CUT_MUTE_UNTIL_FREE && o->muted && sfxIsPlaying(o)) {
					setMuted(o, false);
					break;
				}
			}
		}
	}
}

static bool channelAllows(const Channel* ch) { return !ch->def->playOnlyIfFree || ch->userCount < ch->def->maxSounds; }

static void sfxStop(Sfx* s, bool immediate);

static void channelPlay(Channel* ch, Sfx* s)
{
	int n = 0;
	for (int i = ch->userCount - 1; i >= 0; i--) {
		Sfx* u = ch->users[i];
		if (u != s && !u->muted && (sfxIsPlaying(u) || wantsToPlay(u)) && u->def->cutOff != CUT_NONE && ++n >= ch->def->maxSounds) {
			if (u->def->cutOff == CUT_MUTE_UNTIL_FREE)
				setMuted(u, true);
			else if (s->def->cutOff == CUT_MUTE_UNTIL_FREE)
				setMuted(s, true);
			else
				sfxStop(u, true);
		}
	}
	if (ch->userCount < MAX_USERS)
		ch->users[ch->userCount++] = s;
}

static void channelRemove(Channel* ch, Sfx* s)
{
	if (s->muted)
		setMuted(s, false);
	for (int i = 0; i < ch->userCount; i++)
		if (ch->users[i] == s) {
			memmove(&ch->users[i], &ch->users[i + 1], (size_t)(ch->userCount - i - 1) * sizeof(Sfx*));
			ch->userCount--;
			break;
		}
}

static void channelStop(Channel* ch, Sfx* s)
{
	channelRemove(ch, s);
	for (int k = 0; k < ch->userCount; k++) {
		Sfx* o = ch->users[k];
		if (o->def->cutOff == CUT_MUTE_UNTIL_FREE && o->muted) {
			setMuted(o, false);
			break;
		}
	}
}

#define FOR_CHANNELS(s, ch)                                                                                         \
	for (int _k = 0; _k < 4; _k++)                                                                                  \
		for (Channel* ch = (s)->def->channels[_k] < A.channelCount ? &A.channels[(s)->def->channels[_k]] : NULL; ch; \
		     ch = NULL)

static void markAsPlayed(Sfx* s)
{
	s->cooldownTimer = s->def->cooldown;
	s->lastPlayed = A.time + (A.playSeq += 1e-9);
	wake(s);
}

static void playInternal(Sfx* s)
{
	if (s->muted)
		setMuted(s, false);
	FOR_CHANNELS(s, ch)
		channelPlay(ch, s);
	markAsPlayed(s);
}

// SFX.Play
static void sfxPlay(Sfx* s, bool forcePlay, int playerID)
{
	if (!hasSound(s)) {
		markAsPlayed(s);
		return;
	}
	if (s->cooldownTimer > 0)
		return;
	FOR_CHANNELS(s, ch)
		channelCleanup(ch);
	FOR_CHANNELS(s, ch)
		if (!channelAllows(ch))
			return;
	s->keepPlaying = true;
	wake(s);
	for (int num = s->count - 1; num >= 0; num--) {
		Instance* in = s->order[num];
		if (instState(in) == INST_STOPPED) {
			if (s->def->pitchMin != 0 || s->def->pitchMax != 0)
				in->pitch = drawFloat("SFX.Play", s->def->pitchMin, s->def->pitchMax);
			instPlay(s, in);
			if (s->count > 1) {
				// (as the game: the played one first, every other entry the old first)
				Instance* played = s->order[num];
				for (int j = 0; j < s->count - 1; j++)
					s->order[j + 1] = s->order[j];
				s->order[0] = played;
			}
			s->requestPlay = false;
			s->playerIdRequest = -1;
			playInternal(s);
			return;
		}
	}
	if (forcePlay && !s->requestPlay && s->def->loopType == LOOP_NONE) {
		s->playerIdRequest = playerID;
		instStop(s->order[s->count - 1]);
		s->requestPlay = true;
		wake(s);
		playInternal(s);
	}
}

static void sfxStop(Sfx* s, bool immediate)
{
	if (hasSound(s))
		for (int i = 0; i < s->count; i++) {
			Instance* in = s->order[i];
			bool now = (s->def->loopType != LOOP_NONE && s->def->loopType != LOOP_NO_INTERRUPT) || immediate;
			if (now)
				instStop(in);
			else if (in->state == INST_PLAYING && in->end < 0) {
				// (a looping sound let go: it plays out its current pass)
				double len = (double)s->def->samples48k / 48000.0 / pow(2.0, in->pitch);
				double played = fmod(A.time - in->start, len);
				in->end = A.time + (len - played);
			}
		}
	s->requestPlay = false;
	FOR_CHANNELS(s, ch)
		channelStop(ch, s);
}

static void sfxTick(Sfx* s, float dt)
{
	if (s->cooldownTimer > 0)
		s->cooldownTimer -= dt;
	if (s->requestPlay)
		sfxPlay(s, false, s->playerIdRequest);
	// (ContextManager.FrameChanged every frame: a looping sound not played again this frame stops)
	if (!s->keepPlaying && sfxIsPlaying(s) && isLooped(s))
		sfxStop(s, false);
	s->keepPlaying = false;
	if (!sfxIsPlaying(s))
		return;
	switch (s->fadeState) {
	case FADE_IN:
		s->fadeTimer -= dt;
		if (s->fadeTimer < 0) {
			s->fadeTimer = 0;
			s->fadeState = FADE_NONE;
		}
		setVolumeInternal(s, A.soundVolume * (1 - s->fadeTimer / s->fadeDuration), false);
		break;
	case FADE_OUT:
		s->fadeTimer -= dt;
		if (s->fadeTimer < 0) {
			s->fadeTimer = 0;
			s->fadeState = FADED_OUT;
		}
		setVolumeInternal(s, A.soundVolume * (s->fadeTimer / s->fadeDuration), false);
		break;
	case FADED_OUT:
		setVolumeInternal(s, 0, false);
		break;
	}
}

// ---- Groups (SFXGroup) ----

static void groupPlay(Group* g, int playerID)
{
	if (g->cooldownTimer > 0)
		return;
	if (g->def->chance < 100 && g->def->chance < drawInt("SFXGroup.Play", 0, 100))
		return;
	// (SFX.Play with no sound of its own)
	g->cooldownTimer = g->def->cooldown;
	g->lastPlayed = A.time + (A.playSeq += 1e-9);
	int count = (int)g->def->count;
	if (count <= 0)
		return;
	int num = drawInt("SFXGroup.Play", 0, count - 1);
	// GetLastPlayedID: the member played last
	int last = -1;
	double lastTime = -1;
	for (int i = 0; i < count; i++) {
		const Sfx* m = &A.sfx[A.members[g->def->first + (uint32_t)i]];
		if (m->lastPlayed >= 0 && m->lastPlayed > lastTime) {
			lastTime = m->lastPlayed;
			last = i;
		}
	}
	if (num == last)
		num++;
	if (num >= count)
		num = 0;
	audioPlay((int)A.members[g->def->first + (uint32_t)num], playerID);
}

// ---- Public ----

// AudioManager's volumes, as the options set them (the settings' defaults: master 35%, music 42%, sound and voice
// 75%). Kept outside A: they outlast the audio's restarts.
#define DEFAULT_MASTER 0.35f
#define DEFAULT_MUSIC  0.42f
#define DEFAULT_SOUND  0.75f
#define DEFAULT_VOICE  0.75f
static float gMasterVolume = DEFAULT_MASTER, gMusicOption = DEFAULT_MUSIC, gSoundOption = DEFAULT_SOUND,
             gVoiceOption = DEFAULT_VOICE;

static void musicMix(void);

static void applyVolumes(void)
{
	A.soundVolume = gMasterVolume * gSoundOption;
	A.voVolume = gMasterVolume * gVoiceOption;
	A.musicVolume = gMasterVolume * gMusicOption;
}

void audioSetVolumes(float master, float music, float sound, float voice)
{
	gMasterVolume = master;
	gMusicOption = music;
	gSoundOption = sound;
	gVoiceOption = voice;
	applyVolumes();
	if (A.ok)
		musicMix(); // (the song playing at its new volume at once; sounds take theirs as they play)
}

void audioResetVolumes(void)
{
	// (the game's Options.ResetToDefaults sets master 100% and the others to EngineSettings' 80%, its first-run values;
	// the port's first-run values fold the game's SoundSettings mix in, so they're these)
	audioSetVolumes(DEFAULT_MASTER, DEFAULT_MUSIC, DEFAULT_SOUND, DEFAULT_VOICE);
}

void audioGetVolumes(float* master, float* music, float* sound, float* voice)
{
	*master = gMasterVolume;
	*music = gMusicOption;
	*sound = gSoundOption;
	*voice = gVoiceOption;
}

// ---- The port's own: a voice line when the system wakes up (its lid opened) ----

// The playable characters' VO folders (CHARACTERS: characters.bin's names)
static const char* const kWakeCharacters[] = { "Leo", "Michelangelo", "Raphael", "Donatello", "April", "Splinter",
                                               "Casey", "Usagi", "Karai", "Mondo", "Mona" };
#define WAKE_BANK "Wake" // (their character select lines, for when no loaded bank has the one wanted)

static char          gWakeCharacter[16]; // (empty: a random one)
static volatile bool gWoke;
static aptHookCookie gWakeHook;

static void wakeHook(APT_HookType hook, void* param)
{
	(void)param;
	if (hook == APTHOOK_ONWAKEUP && A.ok)
		gWoke = true;
}

void audioSetWakeVoice(const char* character)
{
	snprintf(gWakeCharacter, sizeof(gWakeCharacter), "%s", character ? character : "");
}

// The character's character select line (VO\<name>\Selected), its bank loaded for it if it isn't (and left loaded:
// freed with the others). A random one: one whose line the bank has (a DLC's character the data builder left out has
// none).
static void wakePlay(void)
{
	int count = (int)(sizeof(kWakeCharacters) / sizeof(kWakeCharacters[0])), id = -1;
	for (int tries = 0; tries < count * 2 && (id < 0 || !A.sfx[id].audio); tries++) {
		const char* who = gWakeCharacter[0] ? gWakeCharacter : kWakeCharacters[rand() % count];
		char name[48];
		snprintf(name, sizeof(name), "VO\\%s\\Selected", who);
		id = audioFind(name);
		if (id < 0 || id >= A.soundCount) {
			id = -1;
		} else if (!A.sfx[id].audio) {
			audioLoadBank(WAKE_BANK);
		}
		if (gWakeCharacter[0])
			break;
	}
	if (id >= 0 && A.sfx[id].audio)
		audioPlay(id, -1);
}

bool audioInit(void)
{
	if (A.ok) // (the menus' audio, with what they preloaded for the game, goes on into it)
		return true;
	memset(&A, 0, sizeof(A));
	size_t size;
	uint8_t* b = dataReadFile("sound/sounds.bin", &size);
	if (!b || size < 20 || memcmp(b, "TSND", 4) != 0) {
		free(b);
		return false;
	}
	uint32_t hdr[4];
	memcpy(hdr, b + 4, 16);
	A.soundCount = (int)hdr[0];
	A.groupCount = (int)hdr[1];
	A.channelCount = (int)hdr[2];
	uint8_t* p = b + 20;
	A.channelDefs = (const ChannelDef*)p;
	p += A.channelCount * sizeof(ChannelDef);
	A.soundDefs = (const SoundDef*)p;
	p += A.soundCount * sizeof(SoundDef);
	A.groupDefs = (const GroupDef*)p;
	p += A.groupCount * sizeof(GroupDef);
	uint32_t memberCount = 0;
	for (int i = 0; i < A.groupCount; i++)
		memberCount += A.groupDefs[i].count;
	A.members = (const uint32_t*)p;
	p += memberCount * 4;
	A.strings = (const char*)p;
	A.blob = b;
	A.sfx = calloc((size_t)A.soundCount, sizeof(Sfx));
	A.awake = calloc((size_t)(A.soundCount + 31) / 32 + 1, sizeof(uint32_t));
	A.groups = calloc((size_t)(A.groupCount ? A.groupCount : 1), sizeof(Group));
	A.channels = calloc((size_t)(A.channelCount ? A.channelCount : 1), sizeof(Channel));
	A.audio = calloc((size_t)A.soundCount, sizeof(Audio));
	for (int i = 0; i < A.channelCount; i++)
		A.channels[i].def = &A.channelDefs[i];
	for (int i = 0; i < A.soundCount; i++)
		A.sfx[i].def = &A.soundDefs[i];
	for (int i = 0; i < A.groupCount; i++)
		A.groups[i].def = &A.groupDefs[i];
	int named = A.soundCount + A.groupCount;
	if (named <= 0xFFFF && (A.byName = malloc((size_t)(named ? named : 1) * sizeof(uint16_t)))) {
		for (int k = 0; k < named; k++)
			A.byName[k] = (uint16_t)k;
		qsort(A.byName, (size_t)named, sizeof(uint16_t), byNameOrder);
	}
	// The game's mix: the settings' master and sound volumes (35% and 75%, music 42%), the options at full.
	applyVolumes();
	A.ok = true;
	audioResetAll();
	A.dsp = R_SUCCEEDED(ndspInit());
	if (A.dsp) {
		ndspSetOutputMode(NDSP_OUTPUT_STEREO);
		ndspSetOutputCount(1);
		ndspSetMasterVol(1.0f);
	}
	static bool hooked;
	if (!hooked) { // (for good; a wake-up while the audio's down goes by)
		aptHook(&gWakeHook, wakeHook, NULL);
		hooked = true;
	}
	return true;
}

static void musicFree(void);
static void readerStop(void);

void audioExit(void)
{
	musicFree();
	readerStop();
	audioFreePreloadedMusic();
	audioFreeBanks();
	if (A.dsp)
		ndspExit();
	free(A.sfx);
	free(A.byName);
	free(A.awake);
	free(A.groups);
	free(A.channels);
	free(A.audio);
	free(A.blob);
	memset(&A, 0, sizeof(A));
}

bool audioHasDSP(void) { return A.dsp; }

void audioMuteOutput(bool mute)
{
	if (A.dsp)
		ndspSetMasterVol(mute ? 0.0f : 1.0f);
}

void audioSetRandom(const AudioRandom* random)
{
	if (random)
		A.random = *random;
	else
		memset(&A.random, 0, sizeof(A.random));
}

void audioResetAll(void)
{
	if (!A.ok)
		return;
	for (int c = 0; c < CHANNELS; c++)
		if (A.dsp && c >= FIRST_SFX_CH)
			ndspChnWaveBufClear(c);
	memset(A.voiceUsed, 0, sizeof(A.voiceUsed));
	memset(A.awake, 0, (size_t)(A.soundCount + 31) / 32 * sizeof(uint32_t));
	for (int i = 0; i < A.soundCount; i++) {
		Sfx* s = &A.sfx[i];
		const SoundDef* d = s->def;
		const Audio* a = s->audio;
		memset(s, 0, sizeof(*s));
		s->def = d;
		s->audio = a && a->channels ? a : NULL;
		int pool = d->poolSize < 1 ? 1 : d->poolSize > MAX_POOL ? MAX_POOL : d->poolSize;
		s->count = d->loopType != LOOP_NONE ? 1 : pool;
		for (int k = 0; k < s->count; k++) {
			s->inst[k].voice[0] = s->inst[k].voice[1] = -1;
			s->order[k] = &s->inst[k];
		}
		s->lastPlayed = -1;
		s->playVolume = d->volume;
		s->playerIdRequest = -1;
		setVolumeInternal(s, 1, false); // (the SFX constructor's Volume = 1)
	}
	for (int i = 0; i < A.groupCount; i++) {
		A.groups[i].cooldownTimer = 0;
		A.groups[i].lastPlayed = -1;
	}
	for (int i = 0; i < A.channelCount; i++)
		A.channels[i].userCount = 0;
}

void audioJoinReset(void)
{
	audioResetAll();
	A.time = 0;
	A.playSeq = 0;
}

bool audioBankLoaded(const char* name)
{
	for (int i = 0; A.ok && i < A.bankCount; i++)
		if (!strcmp(A.bankNames[i], name))
			return true;
	return false;
}

bool audioLoadBank(const char* name)
{
	if (audioBankLoaded(name))
		return true;
	if (!A.ok || A.bankCount >= MAX_BANKS)
		return false;
	char rel[96], path[256];
	snprintf(rel, sizeof(rel), "sound/%s.bnk", name);
	dataPath(rel, path, sizeof(path)); // (an Old 3DS's in mono: tools/o3ds_variants.py)
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t* b = linearAlloc((size_t)len); // (the DSP reads it)
	if (!b || fread(b, 1, (size_t)len, f) != (size_t)len || len < 8 || memcmp(b, "TBNK", 4) != 0) {
		if (b)
			linearFree(b);
		fclose(f);
		return false;
	}
	fclose(f);
	uint32_t count;
	memcpy(&count, b + 4, 4);
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t* e = b + 8 + i * 16;
		uint32_t index, off, samples;
		memcpy(&index, e, 4);
		memcpy(&off, e + 4, 4);
		memcpy(&samples, e + 8, 4);
		int channels = e[12];
		if (index >= (uint32_t)A.soundCount || channels < 1 || channels > 2)
			continue;
		Audio* a = &A.audio[index];
		a->channels = channels;
		a->samples = samples;
		uint32_t frameBytes = (samples + 13) / 14 * 8;
		const uint8_t* p = b + off;
		for (int c = 0; c < channels; c++) {
			a->coefs[c] = (const int16_t*)p;
			memcpy(a->loopHist[c], p + 32, 4);
			a->frames[c] = p + 36;
			p += 36 + frameBytes;
		}
		A.sfx[index].audio = a;
	}
	DSP_FlushDataCache(b, (u32)len);
	A.banks[A.bankCount] = b;
	snprintf(A.bankNames[A.bankCount], sizeof(A.bankNames[0]), "%s", name);
	A.bankSizes[A.bankCount++] = (uint32_t)len;
	return true;
}

void audioFreeBanks(void)
{
	if (!A.ok)
		return;
	for (int c = FIRST_SFX_CH; c < CHANNELS && A.dsp; c++)
		ndspChnWaveBufClear(c);
	memset(A.voiceUsed, 0, sizeof(A.voiceUsed));
	for (int i = 0; i < A.soundCount; i++) {
		A.sfx[i].audio = NULL;
		for (int k = 0; k < MAX_POOL; k++)
			A.sfx[i].inst[k].voice[0] = A.sfx[i].inst[k].voice[1] = -1;
	}
	memset(A.audio, 0, (size_t)A.soundCount * sizeof(Audio));
	for (int i = 0; i < A.bankCount; i++)
		linearFree(A.banks[i]);
	A.bankCount = 0;
}

void audioFreeBank(const char* name)
{
	int k = -1;
	for (int i = 0; A.ok && i < A.bankCount; i++)
		if (!strcmp(A.bankNames[i], name))
			k = i;
	if (k < 0)
		return;
	const uint8_t* lo = A.banks[k];
	const uint8_t* hi = lo + A.bankSizes[k];
	for (int i = 0; i < A.soundCount; i++) {
		const uint8_t* p = A.audio[i].frames[0];
		if (!(p >= lo && p < hi))
			continue;
		for (int j = 0; j < MAX_POOL; j++) { // (its voices stopped: the DSP reads from the bank; the plays' logic goes on)
			freeVoice(&A.sfx[i].inst[j].voice[0]);
			freeVoice(&A.sfx[i].inst[j].voice[1]);
		}
		A.sfx[i].audio = NULL;
		memset(&A.audio[i], 0, sizeof(Audio));
	}
	linearFree(A.banks[k]);
	for (int i = k; i + 1 < A.bankCount; i++) {
		A.banks[i] = A.banks[i + 1];
		A.bankSizes[i] = A.bankSizes[i + 1];
		memcpy(A.bankNames[i], A.bankNames[i + 1], sizeof(A.bankNames[0]));
	}
	A.bankCount--;
}

void audioFreeBanksExcept(const char* keep)
{
	int k = -1;
	for (int i = 0; A.ok && keep && i < A.bankCount; i++)
		if (!strcmp(A.bankNames[i], keep))
			k = i;
	if (k < 0) {
		audioFreeBanks();
		return;
	}
	for (int c = FIRST_SFX_CH; c < CHANNELS && A.dsp; c++)
		ndspChnWaveBufClear(c);
	memset(A.voiceUsed, 0, sizeof(A.voiceUsed));
	const uint8_t* lo = A.banks[k];
	const uint8_t* hi = lo + A.bankSizes[k];
	for (int i = 0; i < A.soundCount; i++) {
		for (int j = 0; j < MAX_POOL; j++)
			A.sfx[i].inst[j].voice[0] = A.sfx[i].inst[j].voice[1] = -1;
		const uint8_t* p = A.audio[i].frames[0];
		if (!(p >= lo && p < hi)) { // (a sound of a bank going)
			A.sfx[i].audio = NULL;
			memset(&A.audio[i], 0, sizeof(Audio));
		}
	}
	for (int i = 0; i < A.bankCount; i++)
		if (i != k)
			linearFree(A.banks[i]);
	A.banks[0] = A.banks[k];
	A.bankSizes[0] = A.bankSizes[k];
	memmove(A.bankNames[0], A.bankNames[k], sizeof(A.bankNames[0]));
	A.bankCount = 1;
}

void audioVoiceStats(int* peak, int* fails)
{
	*peak = A.voicePeak;
	*fails = A.voiceFails;
}

uint32_t audioBankBytes(void)
{
	uint32_t t = 0;
	for (int i = 0; i < A.bankCount; i++)
		t += A.bankSizes[i];
	return t;
}

int audioFind(const char* name)
{
	if (!A.ok || !name || !name[0])
		return -1;
	if (A.byName) { // (the first in order of those not before it: the first sound by that name, else the first group)
		int lo = 0, hi = A.soundCount + A.groupCount;
		while (lo < hi) {
			int mid = (lo + hi) / 2;
			if (strcasecmp(entryName(A.byName[mid]), name) < 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < A.soundCount + A.groupCount && !strcasecmp(entryName(A.byName[lo]), name) ? A.byName[lo] : -1;
	}
	for (int i = 0; i < A.soundCount; i++)
		if (!strcasecmp(str(A.soundDefs[i].id), name))
			return i;
	for (int i = 0; i < A.groupCount; i++)
		if (!strcasecmp(str(A.groupDefs[i].id), name))
			return A.soundCount + i;
	return -1;
}

void audioPlay(int id, int playerID)
{
	if (!A.ok || id < 0 || A.paused)
		return;
	if (id >= A.soundCount) {
		if (id - A.soundCount < A.groupCount)
			groupPlay(&A.groups[id - A.soundCount], playerID);
		return;
	}
	Sfx* s = &A.sfx[id];
	sfxPlay(s, true, playerID);
	sfxSetVolume(s, s->def->isVO ? A.voVolume : A.soundVolume);
}

void audioPlayName(const char* name) { audioPlay(audioFind(name), -1); }

void audioPlayHeard(const char* name, bool heard)
{
	int id = audioFind(name);
	audioPlay(id, -1);
	if (!heard && A.ok && !A.paused && id >= 0 && id < A.soundCount)
		sfxSetVolume(&A.sfx[id], 0);
}

void audioStop(int id, bool immediate)
{
	if (A.ok && id >= 0 && id < A.soundCount)
		sfxStop(&A.sfx[id], immediate);
}

void audioStopName(const char* name, bool immediate) { audioStop(audioFind(name), immediate); }

bool audioIsPlaying(int id)
{
	return A.ok && id >= 0 && id < A.soundCount && sfxIsPlaying(&A.sfx[id]);
}

bool audioIsLooped(int id) { return A.ok && id >= 0 && id < A.soundCount && isLooped(&A.sfx[id]); }

void audioStopAll(void)
{
	for (int i = 0; A.ok && i < A.soundCount; i++)
		sfxStop(&A.sfx[i], true);
}

void audioPauseAll(bool paused)
{
	if (!A.ok || A.paused == paused)
		return;
	A.paused = paused;
	for (int i = 0; i < A.soundCount; i++) {
		Sfx* s = &A.sfx[i];
		for (int k = 0; k < s->count; k++) {
			Instance* in = &s->inst[k];
			if (paused && instState(in) == INST_PLAYING) {
				in->state = INST_PAUSED;
				in->pausedLeft = in->end >= 0 ? in->end - A.time : -1;
			} else if (!paused && in->state == INST_PAUSED) {
				in->state = INST_PLAYING;
				wake(s);
				if (in->end >= 0)
					in->end = A.time + in->pausedLeft;
			}
		}
	}
	for (int c = FIRST_SFX_CH; c < CHANNELS && A.dsp; c++)
		ndspChnSetPaused(c, paused);
	if (A.dsp) {
		ndspChnSetPaused(MUSIC_CH_L, paused);
		ndspChnSetPaused(MUSIC_CH_R, paused);
	}
}

// ---- Music (Song) ----

// A song plays from MUSIC_BUFS buffers of a block each (0.44 s), each filled again once the DSP is done with it. A
// block read from the SD card takes 10-15 ms on an Old 3DS (the card's time, not the CPU's), so the reader, a thread of
// its own, reads it while the game goes on: the game asks for a buffer's next block, then queues it to the DSP once
// it's in, in the order asked (the other buffers keep the DSP playing a second or more meanwhile).
enum { BUF_IDLE, BUF_READING, BUF_READY, BUF_QUEUED, BUF_FAILED };

typedef struct {
	FILE*    f;
	const uint8_t* mem;        // (a preloaded song: its file in memory, read from instead of f)
	size_t   memSize;
	char     name[64];
	uint32_t introSamples, loopSamples, blockFrames;
	int16_t  coefs[2][16];
	int16_t  loopHist[2][2];
	uint32_t introBlocks, loopBlocks;
	long     dataStart;
	uint32_t nextBlock;       // in intro + loop block order
	bool     hasIntro, loop, playing, stopping;
	bool     opening;         // (the reader opening its file: set up once it has, in musicTick)
	bool     askedPaused;     // (asked for with the sounds paused)
	bool     asSound;         // (audioPlaySoundStream's: at the sounds' volume, not the music's)
	float    volume, fade, fadeDuration;
	uint8_t* buf[MUSIC_BUFS]; // L then R per buffer (linear memory)
	ndspWaveBuf wb[MUSIC_BUFS][2];
	ndspAdpcmData adpcm[MUSIC_BUFS][2];
	uint8_t  state[MUSIC_BUFS]; // BUF_* (READING to READY or FAILED: the reader's, under gReaderLock)
	uint32_t blk[MUSIC_BUFS];   // the block each holds, or is getting
	long     at[MUSIC_BUFS];    // ...its place in the file
	uint8_t  order[MUSIC_BUFS]; // the buffers asked for, in order, not queued to the DSP yet
	int      orderFirst, orderCount;
	bool     ended;             // no more blocks to ask for (a song that doesn't loop, or a read failed)
	// (audioPlayMusicFrom's: begun at a place, its block and sample as they were at seekStamp, osGetTime's)
	bool     seek;
	uint32_t seekBlock, seekSample;
	uint64_t seekStamp;
	uint32_t skipFrames;        // (the first block queued: its frames before the place left out)
	uint32_t bufStart[MUSIC_BUFS]; // (each buffer's first sample in its block: a block begun partway)
} Song;

static Song gSong;
static struct {
	char name[64], intro[64];
	bool loop, pending, asSound;
	float volume;
} gNextSong;

// The reader: the song file it's asked to open (its header read too: the card's open and first read take 20-30 ms on
// an Old 3DS) and the buffers it's asked to read, in order. Each open and read is the song's of its time (gSongGen):
// one that ends after its song's been let go (musicFree) lands nowhere.
#define MUSIC_HEAD (16 + 64 + 8)
enum { OPEN_NONE, OPEN_WANTED, OPEN_OPENING, OPEN_DONE, OPEN_FAILED };
static Thread        gReader;
static LightEvent    gReaderWake;
static LightLock     gReaderLock;
static char          gOpenPath[256];
static uint8_t       gOpenHead[MUSIC_HEAD];
static volatile int  gOpenState; // OPEN_*
static int           gReads[MUSIC_BUFS], gReadFirst, gReadCount;
static volatile bool gReaderQuit;
static uint32_t      gSongGen;

// Songs read from the card let go of (musicFree): their files closed by the reader, after any read of theirs it's in
// the middle of (the card can take its time over a close or a read: the game doesn't wait for it); their buffers freed
// by the game once the reader's done with them (musicReap: the linear heap isn't the reader's to touch)
#define RETIRED_MAX 4
static struct {
	FILE*    f;
	uint8_t* buf[MUSIC_BUFS];
	bool     done; // (the reader's past any read of it: its buffers can go)
} gRetired[RETIRED_MAX];
static int gRetiredFirst, gRetiredCount;

static void readerMain(void* arg)
{
	(void)arg;
	crashCatch("audio reader");
	while (!gReaderQuit) {
		LightEvent_Wait(&gReaderWake);
		for (;;) {
			LightLock_Lock(&gReaderLock);
			// (a song let go of: its file closed; the reader's done with it, here, so its buffers can go)
			FILE* retire = NULL;
			for (int k = 0; k < gRetiredCount && !retire; k++) {
				int r = (gRetiredFirst + k) % RETIRED_MAX;
				if (!gRetired[r].done) {
					retire = gRetired[r].f;
					gRetired[r].f = NULL;
					gRetired[r].done = true;
				}
			}
			if (retire) {
				LightLock_Unlock(&gReaderLock);
				fclose(retire);
				continue;
			}
			if (!gReaderQuit && gOpenState == OPEN_WANTED) {
				gOpenState = OPEN_OPENING;
				uint32_t gen = gSongGen;
				char path[sizeof(gOpenPath)];
				memcpy(path, gOpenPath, sizeof(path));
				LightLock_Unlock(&gReaderLock);
				uint8_t head[MUSIC_HEAD];
				FILE* f = fopen(path, "rb");
				bool ok = f && fread(head, 1, MUSIC_HEAD, f) == MUSIC_HEAD && !memcmp(head, "TMUS", 4);
				if (!ok && f) {
					fclose(f);
					f = NULL;
				}
				LightLock_Lock(&gReaderLock);
				if (gen == gSongGen) {
					memcpy(gOpenHead, head, sizeof(head));
					gSong.f = f;
					gOpenState = ok ? OPEN_DONE : OPEN_FAILED;
					f = NULL;
				} else if (gOpenState == OPEN_OPENING) { // (let go of meanwhile: not wanted; a newer one asked for is)
					gOpenState = OPEN_NONE;
				}
				LightLock_Unlock(&gReaderLock);
				if (f)
					fclose(f);
				continue;
			}
			if (gReaderQuit || !gReadCount) {
				LightLock_Unlock(&gReaderLock);
				break;
			}
			int i = gReads[gReadFirst];
			gReadFirst = (gReadFirst + 1) % MUSIC_BUFS;
			gReadCount--;
			uint32_t gen = gSongGen;
			FILE* f = gSong.f;
			long at = gSong.at[i];
			uint8_t* buf = gSong.buf[i];
			size_t size = (size_t)gSong.blockFrames * 16;
			LightLock_Unlock(&gReaderLock);
			bool ok = fseek(f, at, SEEK_SET) == 0 && fread(buf, 1, size, f) == size;
			LightLock_Lock(&gReaderLock);
			if (gen == gSongGen)
				gSong.state[i] = ok ? BUF_READY : BUF_FAILED;
			LightLock_Unlock(&gReaderLock);
		}
	}
}

// (started with the first song read from the card; above the game's priority, so a block's read goes on as soon as
// the card's done)
static void readerStart(void)
{
	if (gReader)
		return;
	LightLock_Init(&gReaderLock);
	LightEvent_Init(&gReaderWake, RESET_ONESHOT);
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	gReaderQuit = false;
	gReader = threadCreate(readerMain, NULL, 16 * 1024, prio > 0x18 ? prio - 1 : prio, -2, false);
}

// The let-go songs the reader's done with: their buffers freed (all of them: once the reader's gone)
static void musicReap(bool all)
{
	if (!gReader && !all)
		return;
	for (;;) {
		if (gReader)
			LightLock_Lock(&gReaderLock);
		bool any = gRetiredCount > 0 && (all || gRetired[gRetiredFirst].done);
		FILE* f = NULL;
		uint8_t* buf[MUSIC_BUFS];
		if (any) {
			int r = gRetiredFirst;
			f = gRetired[r].f; // (the reader gone before it was closed: closed here)
			memcpy(buf, gRetired[r].buf, sizeof(buf));
			memset(&gRetired[r], 0, sizeof(gRetired[r]));
			gRetiredFirst = (gRetiredFirst + 1) % RETIRED_MAX;
			gRetiredCount--;
		}
		if (gReader)
			LightLock_Unlock(&gReaderLock);
		if (!any)
			return;
		if (f)
			fclose(f);
		for (int i = 0; i < MUSIC_BUFS; i++)
			if (buf[i])
				linearFree(buf[i]);
	}
}

static void readerStop(void)
{
	if (!gReader)
		return;
	gReaderQuit = true;
	LightEvent_Signal(&gReaderWake);
	threadJoin(gReader, U64_MAX);
	threadFree(gReader);
	gReader = NULL;
	musicReap(true);
}

// The song let go of. One read from the card by the reader goes to it (its reads not begun dropped, one it's opening
// or reading left to land nowhere): its file closed there, its buffers freed once that's done (musicReap), so the game
// never waits for the card here. (The reader with RETIRED_MAX of them still to see to: waited for, as it's quick.)
static void musicFree(void)
{
	if (A.dsp) {
		ndspChnWaveBufClear(MUSIC_CH_L);
		ndspChnWaveBufClear(MUSIC_CH_R);
	}
	bool handed = false;
	if (gReader) {
		musicReap(false);
		while (gRetiredCount >= RETIRED_MAX) { // (the card that slow: the old way, a wait)
			svcSleepThread(1000000);
			musicReap(false);
		}
		LightLock_Lock(&gReaderLock);
		gReadCount = 0;
		if (gOpenState != OPEN_OPENING) // (one being opened: the reader's to drop)
			gOpenState = OPEN_NONE;
		gSongGen++;
		if (gSong.f) {
			int r = (gRetiredFirst + gRetiredCount++) % RETIRED_MAX;
			gRetired[r].f = gSong.f;
			memcpy(gRetired[r].buf, gSong.buf, sizeof(gRetired[r].buf));
			gRetired[r].done = false;
			handed = true;
		}
		LightLock_Unlock(&gReaderLock);
		if (handed)
			LightEvent_Signal(&gReaderWake);
	}
	if (!handed) { // (no reader, or no file: a preloaded song's, or one still being opened)
		if (gSong.f)
			fclose(gSong.f);
		for (int i = 0; i < MUSIC_BUFS; i++)
			if (gSong.buf[i])
				linearFree(gSong.buf[i]);
	}
	memset(&gSong, 0, sizeof(gSong));
}

static void musicMix(void)
{
	if (!A.dsp)
		return;
	float v = gSong.volume * gSong.fade * (gSong.asSound ? A.soundVolume : A.musicVolume);
	float l[12] = { v, 0 }, r[12] = { 0, v };
	ndspChnSetMix(MUSIC_CH_L, l);
	ndspChnSetMix(MUSIC_CH_R, r);
}

// Asks for the next block in buffer i (false: the song has no more): copied now from a preloaded song, read by the
// reader from the card (or here, without a reader)
static bool musicRequest(int i)
{
	uint32_t total = gSong.introBlocks + gSong.loopBlocks;
	if (gSong.nextBlock >= total) {
		if (!gSong.loop || !gSong.loopBlocks)
			return false;
		gSong.nextBlock = gSong.introBlocks;
	}
	uint32_t blk = gSong.nextBlock++;
	size_t size = (size_t)gSong.blockFrames * 16; // (both channels)
	gSong.blk[i] = blk;
	gSong.at[i] = gSong.dataStart + (long)(blk * size);
	gSong.order[(gSong.orderFirst + gSong.orderCount++) % MUSIC_BUFS] = (uint8_t)i;
	if (gSong.mem) {
		bool ok = (size_t)gSong.at[i] + size <= gSong.memSize;
		if (ok)
			memcpy(gSong.buf[i], gSong.mem + gSong.at[i], size);
		gSong.state[i] = ok ? BUF_READY : BUF_FAILED;
	} else if (!gReader) {
		bool ok = fseek(gSong.f, gSong.at[i], SEEK_SET) == 0 && fread(gSong.buf[i], 1, size, gSong.f) == size;
		gSong.state[i] = ok ? BUF_READY : BUF_FAILED;
	} else {
		LightLock_Lock(&gReaderLock);
		gSong.state[i] = BUF_READING;
		gReads[(gReadFirst + gReadCount++) % MUSIC_BUFS] = i;
		LightLock_Unlock(&gReaderLock);
		LightEvent_Signal(&gReaderWake);
	}
	return true;
}

// A block's samples (a part's last one is short)
static uint32_t musicBlockSamples(uint32_t blk)
{
	bool inLoop = blk >= gSong.introBlocks;
	uint32_t partBlk = inLoop ? blk - gSong.introBlocks : blk;
	uint32_t partBlocks = inLoop ? gSong.loopBlocks : gSong.introBlocks;
	uint32_t partSamples = inLoop ? gSong.loopSamples : gSong.introSamples;
	uint32_t samples = gSong.blockFrames * 14;
	if (partBlk == partBlocks - 1)
		samples = partSamples - partBlk * gSong.blockFrames * 14;
	return samples;
}

// Queues buffer i's block, in, to the DSP
static void musicSubmit(int i)
{
	uint32_t blk = gSong.blk[i];
	uint32_t bytes = gSong.blockFrames * 8;
	DSP_FlushDataCache(gSong.buf[i], bytes * 2);
	bool inLoop = blk >= gSong.introBlocks;
	uint32_t partBlk = inLoop ? blk - gSong.introBlocks : blk;
	uint32_t samples = musicBlockSamples(blk);
	// (a song begun at a place: its first block from the frame holding it, the decoder's history unknown there)
	uint32_t skip = gSong.skipFrames;
	if (samples && skip > (samples - 1) / 14)
		skip = (samples - 1) / 14;
	gSong.skipFrames = 0;
	gSong.bufStart[i] = skip * 14;
	for (int c = 0; c < 2; c++) {
		ndspWaveBuf* wb = &gSong.wb[i][c];
		memset(wb, 0, sizeof(*wb));
		wb->data_adpcm = gSong.buf[i] + (uint32_t)c * bytes + skip * 8;
		wb->nsamples = samples - skip * 14;
		if (partBlk == 0 || skip) {
			// (a part's start: the decoder's history as the encoder had it)
			gSong.adpcm[i][c].index = wb->data_adpcm[0];
			gSong.adpcm[i][c].history0 = inLoop && !skip ? gSong.loopHist[c][0] : 0;
			gSong.adpcm[i][c].history1 = inLoop && !skip ? gSong.loopHist[c][1] : 0;
			wb->adpcm_data = &gSong.adpcm[i][c];
		}
		ndspChnWaveBufAdd(c == 0 ? MUSIC_CH_L : MUSIC_CH_R, wb);
	}
	gSong.state[i] = BUF_QUEUED;
}

// The blocks asked for that are in, queued to the DSP in the order asked (one still being read holds up those after
// it; one that couldn't be read ends the song there)
static void musicSubmitReady(void)
{
	while (gSong.orderCount) {
		int i = gSong.order[gSong.orderFirst];
		if (gReader)
			LightLock_Lock(&gReaderLock);
		int st = gSong.state[i];
		if (gReader)
			LightLock_Unlock(&gReaderLock);
		if (st == BUF_READING)
			break;
		gSong.orderFirst = (gSong.orderFirst + 1) % MUSIC_BUFS;
		gSong.orderCount--;
		if (st == BUF_READY) {
			musicSubmit(i);
		} else {
			gSong.state[i] = BUF_IDLE;
			gSong.ended = true;
		}
	}
}

static bool gRemix; // (AudioManager._musicSearchPath "Remix")

void audioSetRemix(bool on) { gRemix = on; }

// AudioManager.PlayMusic's search path: the song's file (relative to the data root, without its extension), in Remix
// when the search path's set and the remix is there (the intro with it: one file here)
static void songFile(const char* song, char* out, size_t size)
{
	if (gRemix) {
		char rel[160], path[256];
		snprintf(rel, sizeof(rel), "music/Remix/%s.mus", song);
		dataPath(rel, path, sizeof(path));
		struct stat st;
		if (stat(path, &st) == 0) {
			snprintf(out, size, "Remix/%s", song);
			return;
		}
	}
	snprintf(out, size, "%s", song);
}

// Songs read whole into memory (audioPreloadMusic), by their file (songFile's)
#define MAX_PRELOADED_SONGS 4
static struct {
	char     name[64];
	uint8_t* data;
	size_t   size;
} gPreloaded[MAX_PRELOADED_SONGS];

bool audioPreloadMusic(const char* songName)
{
	char song[64];
	songFile(songName, song, sizeof(song));
	int slot = -1;
	for (int i = 0; i < MAX_PRELOADED_SONGS; i++) {
		if (gPreloaded[i].data && !strcasecmp(gPreloaded[i].name, song))
			return true;
		if (!gPreloaded[i].data && slot < 0)
			slot = i;
	}
	if (slot < 0)
		return false;
	char rel[80];
	snprintf(rel, sizeof(rel), "music/%s.mus", song);
	size_t size;
	uint8_t* data = dataReadFile(rel, &size);
	if (!data)
		return false;
	snprintf(gPreloaded[slot].name, sizeof(gPreloaded[slot].name), "%s", song);
	gPreloaded[slot].data = data;
	gPreloaded[slot].size = size;
	return true;
}

void audioFreePreloadedMusic(void)
{
	if (gSong.mem) // (the song playing is one of them)
		musicFree();
	for (int i = 0; i < MAX_PRELOADED_SONGS; i++) {
		free(gPreloaded[i].data);
		memset(&gPreloaded[i], 0, sizeof(gPreloaded[i]));
	}
}

// The song's header in: its blocks laid out, the DSP's channels set up, its first blocks asked for
static void musicBegin(const uint8_t* head)
{
	memcpy(&gSong.introSamples, head + 4, 4);
	memcpy(&gSong.loopSamples, head + 8, 4);
	memcpy(&gSong.blockFrames, head + 12, 4);
	memcpy(gSong.coefs, head + 16, 64);
	memcpy(gSong.loopHist, head + 80, 8);
	uint32_t blockSamples = gSong.blockFrames * 14;
	gSong.introBlocks = (gSong.introSamples + blockSamples - 1) / blockSamples;
	gSong.loopBlocks = (gSong.loopSamples + blockSamples - 1) / blockSamples;
	gSong.dataStart = MUSIC_HEAD;
	gSong.nextBlock = gSong.hasIntro ? 0 : gSong.introBlocks;
	if (gSong.seek) { // (begun at a place: where it's got to by now, the song's own way, looping as it does)
		gSong.seek = false;
		uint32_t total = gSong.introBlocks + gSong.loopBlocks, blk = gSong.seekBlock;
		uint64_t now = osGetTime();
		uint64_t s = gSong.seekSample + (now > gSong.seekStamp ? (now - gSong.seekStamp) * (uint64_t)DSP_RATE / 1000 : 0);
		bool on = blk < total;
		while (on && s >= musicBlockSamples(blk) && musicBlockSamples(blk) > 0) {
			s -= musicBlockSamples(blk);
			if (++blk >= total) {
				on = gSong.loop && gSong.loopBlocks;
				blk = gSong.introBlocks;
			}
		}
		gSong.nextBlock = on ? blk : total; // (past a song's end that doesn't loop: nothing left of it)
		gSong.skipFrames = on ? (uint32_t)(s / 14) : 0;
	}
	if (!A.dsp)
		return;
	for (int c = 0; c < 2; c++) {
		int ch = c == 0 ? MUSIC_CH_L : MUSIC_CH_R;
		ndspChnReset(ch);
		ndspChnSetInterp(ch, NDSP_INTERP_POLYPHASE);
		ndspChnSetRate(ch, DSP_RATE);
		ndspChnSetFormat(ch, NDSP_FORMAT_MONO_ADPCM);
		ndspChnSetAdpcmCoefs(ch, (u16*)gSong.coefs[c]);
	}
	musicMix();
	for (int i = 0; i < MUSIC_BUFS; i++) {
		gSong.buf[i] = linearAlloc(gSong.blockFrames * 8 * 2);
		if (!gSong.buf[i])
			break;
		if (!musicRequest(i)) {
			gSong.ended = true;
			break;
		}
	}
	musicSubmitReady();
}

typedef struct {
	uint32_t block, sample;
	uint64_t stamp;
} MusicPlace;

static bool musicStart(const char* name, bool hasIntro, bool loop, float volume, bool asSound, const MusicPlace* at)
{
	musicFree();
	gSong.asSound = asSound;
	if (at) {
		gSong.seek = true;
		gSong.seekBlock = at->block;
		gSong.seekSample = at->sample;
		gSong.seekStamp = at->stamp;
	}
	uint8_t head[MUSIC_HEAD];
	char path[256], file[64];
	if (asSound) // (a sound of its own: never a remix)
		snprintf(file, sizeof(file), "%s", name);
	else
		songFile(name, file, sizeof(file));
	int pre = -1;
	for (int i = 0; i < MAX_PRELOADED_SONGS && pre < 0; i++)
		if (gPreloaded[i].data && !strcasecmp(gPreloaded[i].name, file))
			pre = i;
	if (pre >= 0) {
		if (gPreloaded[pre].size < sizeof(head) || memcmp(gPreloaded[pre].data, "TMUS", 4) != 0)
			return false;
		memcpy(head, gPreloaded[pre].data, sizeof(head));
		gSong.mem = gPreloaded[pre].data;
		gSong.memSize = gPreloaded[pre].size;
	} else {
		snprintf(path, sizeof(path), TMN_DATA_ROOT "music/%s.mus", file);
		readerStart();
		if (!gReader) { // (no reader: opened here)
			FILE* f = fopen(path, "rb");
			if (!f)
				return false;
			if (fread(head, 1, sizeof(head), f) != sizeof(head) || memcmp(head, "TMUS", 4) != 0) {
				fclose(f);
				return false;
			}
			gSong.f = f;
		}
	}
	snprintf(gSong.name, sizeof(gSong.name), "%s", name);
	gSong.hasIntro = hasIntro;
	gSong.loop = loop;
	gSong.volume = volume;
	gSong.fade = 1;
	gSong.playing = true;
	if (pre < 0 && gReader) {
		gSong.opening = true;
		gSong.askedPaused = A.paused;
		LightLock_Lock(&gReaderLock);
		snprintf(gOpenPath, sizeof(gOpenPath), "%s", path);
		gOpenState = OPEN_WANTED;
		LightLock_Unlock(&gReaderLock);
		LightEvent_Signal(&gReaderWake);
		return true;
	}
	musicBegin(head);
	return true;
}

static void playStream(const char* song, const char* intro, bool loop, bool allowResume, float volume, bool asSound)
{
	if (!A.ok || !song)
		return;
	if (strcasecmp(song, gSong.name) != 0 || !allowResume) {
		if (gSong.playing) {
			// (the current one fades out over 0.2 s, then this one starts)
			gSong.stopping = true;
			gSong.fadeDuration = 0.2f;
			snprintf(gNextSong.name, sizeof(gNextSong.name), "%s", song);
			snprintf(gNextSong.intro, sizeof(gNextSong.intro), "%s", intro ? intro : "");
			gNextSong.loop = loop;
			gNextSong.volume = volume;
			gNextSong.asSound = asSound;
			gNextSong.pending = true;
			return;
		}
		if (!song[0])
			return;
		musicStart(song, intro && intro[0], loop, volume, asSound, NULL);
	} else if (gSong.stopping) {
		gSong.stopping = false;
		gSong.fade = 1;
		gSong.volume = volume;
		musicMix();
	}
}

void audioPlayMusic(const char* song, const char* intro, bool loop, bool allowResume, float volume)
{
	playStream(song, intro, loop, allowResume, volume, false);
}

void audioPlaySoundStream(const char* name) { playStream(name, NULL, false, false, 1, true); }

void audioStopMusic(float fadeDuration)
{
	gNextSong.pending = false;
	if (!gSong.playing)
		return;
	if (fadeDuration <= 0) {
		musicFree();
		return;
	}
	gSong.stopping = true;
	gSong.fadeDuration = fadeDuration;
}

const char* audioCurrentMusic(void) { return gSong.playing && !gSong.stopping ? gSong.name : ""; }

void audioMusicNow(char* song, size_t size, bool* inIntro, bool* loop, float* volume, uint32_t* block, uint32_t* sample)
{
	*inIntro = *loop = false;
	*volume = 1;
	*block = AUDIO_NO_PLACE;
	*sample = 0;
	// (the place playing: the buffer the DSP's in, how far in)
	for (int i = 0; gSong.playing && !gSong.stopping && !gSong.opening && A.dsp && i < MUSIC_BUFS; i++)
		if (gSong.buf[i] && gSong.state[i] == BUF_QUEUED && gSong.wb[i][0].status == NDSP_WBUF_PLAYING) {
			*block = gSong.blk[i];
			*sample = gSong.bufStart[i] + ndspChnGetSamplePos(MUSIC_CH_L);
		}
	if (gNextSong.pending && !gNextSong.asSound) {
		*block = AUDIO_NO_PLACE; // (the next one: from its start)
		snprintf(song, size, "%s", gNextSong.name);
		*inIntro = gNextSong.intro[0] != 0;
		*loop = gNextSong.loop;
		*volume = gNextSong.volume;
	} else if (gSong.playing && !gSong.stopping && !gSong.asSound) {
		snprintf(song, size, "%s", gSong.name);
		*inIntro = gSong.hasIntro && (gSong.opening || gSong.nextBlock <= gSong.introBlocks);
		*loop = gSong.loop;
		*volume = gSong.volume;
	} else {
		snprintf(song, size, "%s", "");
	}
}

static void musicTick(float dt);

void audioPlayMusicFrom(const char* song, bool intro, bool loop, float volume, uint32_t block, uint32_t sample,
                        uint64_t stamp)
{
	if (!A.ok || !song || !song[0])
		return;
	if (block == AUDIO_NO_PLACE) {
		playStream(song, intro ? song : "", loop, true, volume, false);
		return;
	}
	gNextSong.pending = false;
	MusicPlace at = { block, sample, stamp };
	musicStart(song, intro, loop, volume, false, &at);
}

void audioMusicTick(float dt)
{
	if (A.ok)
		musicTick(dt);
}

static void musicTick(float dt)
{
	musicReap(false); // (let-go songs' buffers the reader's done with)
	// (a song the reader's been opening: set up once it's in, gone if it couldn't be)
	if (gSong.opening) {
		LightLock_Lock(&gReaderLock);
		int st = gOpenState;
		LightLock_Unlock(&gReaderLock);
		if (st == OPEN_DONE) {
			gOpenState = OPEN_NONE;
			gSong.opening = false;
			musicBegin(gOpenHead);
			// (as it'd have been, set up when asked for: the sounds paused since, it's paused with them)
			if (A.dsp && A.paused && !gSong.askedPaused) {
				ndspChnSetPaused(MUSIC_CH_L, true);
				ndspChnSetPaused(MUSIC_CH_R, true);
			}
		} else if (st == OPEN_FAILED) {
			musicFree();
		}
	}
	if (gSong.playing && gSong.stopping) {
		gSong.fade -= dt / (gSong.fadeDuration > 0 ? gSong.fadeDuration : 0.001f);
		if (gSong.fade <= 0) {
			musicFree();
		} else {
			musicMix();
		}
	}
	if (gSong.playing && A.dsp && !A.paused) {
		musicSubmitReady();
		// (a buffer the DSP's done with: its next block asked for)
		for (int i = 0; i < MUSIC_BUFS; i++) {
			if (!gSong.buf[i] || gSong.state[i] != BUF_QUEUED)
				continue;
			int st = gSong.wb[i][0].status, st2 = gSong.wb[i][1].status;
			if ((st == NDSP_WBUF_DONE || st == NDSP_WBUF_FREE) && (st2 == NDSP_WBUF_DONE || st2 == NDSP_WBUF_FREE)) {
				gSong.state[i] = BUF_IDLE;
				if (!gSong.ended && !musicRequest(i))
					gSong.ended = true;
			}
		}
		musicSubmitReady();
		if (gSong.ended && !gSong.orderCount && !ndspChnIsPlaying(MUSIC_CH_L))
			musicFree(); // (a song that doesn't loop: over)
	}
	if (!gSong.playing && gNextSong.pending) {
		gNextSong.pending = false;
		musicStart(gNextSong.name, gNextSong.intro[0] != 0, gNextSong.loop, gNextSong.volume, gNextSong.asSound, NULL);
	}
}

void audioTick(float dt)
{
	if (!A.ok)
		return;
	A.ticks++;
	if (gWoke) { // (the lid opened: played here, the DSP back up by now)
		gWoke = false;
		wakePlay();
	}
	if (!A.paused) {
		// (the game's frame for its sounds is the update's, the stage's tick and this one alike: the clock moves on after
		// the sounds' ticks, so a play these replay starts in the same frame as a play from the stage's tick before it)
		// (in order, as every sound's tick; a bit set meanwhile, one ahead still has its tick)
		for (int i = 0; i < A.soundCount;) {
			uint32_t bits = A.awake[i >> 5] >> (i & 31);
			if (!bits) {
				i = (i | 31) + 1;
				continue;
			}
			i += __builtin_ctz(bits);
			Sfx* s = &A.sfx[i];
			sfxTick(s, dt);
			if (!(s->cooldownTimer > 0) && !s->requestPlay && !s->keepPlaying && !sfxIsPlaying(s))
				A.awake[i >> 5] &= ~(1u << (i & 31));
			i++;
		}
		for (int i = 0; i < A.groupCount; i++)
			if (A.groups[i].cooldownTimer > 0)
				A.groups[i].cooldownTimer -= dt;
		for (int i = 0; i < A.channelCount; i++)
			channelCleanup(&A.channels[i]);
		A.time += dt;
	}
	musicTick(dt);
}
