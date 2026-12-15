#include "completion.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "data.h"
#include "settings.h"

typedef MenuControlData MenuControl;

// CompletionHUD.States
enum {
	CS_INACTIVE_IDLE, CS_ACTIVE_IDLE, CS_WAIT_FOR_COMPLETION_MESSAGE, CS_WAIT_FOR_FADE_OUT, CS_FADE_TO_BLACK,
	CS_WAIT_FOR_FLASH, CS_FLASH, CS_TEXT_FLASH, CS_WAIT_FOR_TALLY_START, CS_SHOW_TIME, CS_SHOW_TOTAL_HITS,
	CS_SHOW_TOTAL_HITS_VALUE, CS_SHOW_LONGEST_STREAK, CS_SHOW_LONGEST_STREAK_VALUE, CS_SHOW_LONGEST_STREAK_WINNER,
	CS_SHOW_KOS, CS_SHOW_KOS_VALUES, CS_SHOW_KOS_WINNER, CS_SHOW_SOLO_REWARD_TEXT, CS_SHOW_REWARD_WINNER,
	CS_SHOW_REWARD_BANNER, CS_SCREEN_SHAKE, CS_SHOW_REWARD_TEXT, CS_DISAPPEAR,
};

enum { STEP_CONSTRUCTOR, STEP_TICK, STEP_DESTRUCTOR };

static const float kFadeToBlackTime = 0.24f;

// Game.AwardType's names (the award's LocIDs: mnuCompletionScreen{name}Title / Desc)
static const char* const kAwardNames[COMPLETION_AWARD_NONE] = {
	"MostEnemiesDefeated", "FinalHitOnBoss", "MostTimeInAir", "MostTimeSprinting", "MostTimeDodging",
	"MostEnemiesThrown", "MostDamageTaken", "MostPickupsCollected", "MostTimeSpentMeditating", "MostPacifistTeammate",
	"MostObjectsBroken",
};

static const MenuControl* ctl(const CompletionHUD* h, int i) { return &h->menu.controls[i]; }
static const MenuControlExt* ext(const CompletionHUD* h, int i) { return h->menu.ext ? &h->menu.ext[i] : NULL; }

static int findControl(const CompletionHUD* h, const char* name) { return menuFind(&h->menu, name, -1); }

static void setVisible(CompletionHUD* h, int i, bool v)
{
	if (i >= 0)
		h->visible[i] = v;
}

static bool isVisible(const CompletionHUD* h, int i) { return i >= 0 && h->visible[i]; }

static u32 colorOf(const uint8_t c[4]) { return C2D_Color32(c[0], c[1], c[2], c[3]); }

static u32 lerpRGBA(u32 a, u32 b, float t)
{
	// Color.Lerp: each byte, truncated
	u32 out = 0;
	for (int k = 0; k < 32; k += 8) {
		int ca = (int)((a >> k) & 0xFF), cb = (int)((b >> k) & 0xFF);
		out |= (u32)(uint8_t)(int)((float)ca + (float)(cb - ca) * t) << k;
	}
	return out;
}

static const u32 kWhite = 0xFFFFFFFF, kBlack = 0xFF000000;
static const uint8_t kYellow[4] = { 255, 251, 63, 255 }; // (GameColors.Yellow)

// $"{TimeSpan.FromSeconds(seconds):mm\:ss\.ff}"
static void formatTime(char* out, size_t size, double seconds)
{
	long long ticks = (long long)(seconds * 10000000.0);
	int minutes = (int)((ticks / 600000000LL) % 60), secs = (int)((ticks / 10000000LL) % 60);
	int hundredths = (int)((ticks / 100000LL) % 100);
	snprintf(out, size, "%02d:%02d.%02d", minutes, secs, hundredths);
}

// Renderer.MeasureString's width, in the control's font (0 without it)
static float measure(const CompletionHUD* h, int i, const char* text)
{
	const GameFont* f = i >= 0 && ctl(h, i)->font[0] && h->env.font ? h->env.font(ctl(h, i)->font) : NULL;
	return f ? fontMeasureWidth(f, text) : 0;
}

bool completionLoad(CompletionHUD* h, const CompletionEnv* env)
{
	memset(h, 0, sizeof(*h));
	if (!menuLoad(&h->menu, "CompletionHUD") || h->menu.count > 64) {
		menuFree(&h->menu);
		return false;
	}
	if (env)
		h->env = *env;
	h->darkBG = findControl(h, "DarkBG");
	h->flashBox = findControl(h, "FlashBox");
	h->title = findControl(h, "LevelCompleteTitle");
	h->time = findControl(h, "Time");
	h->timeValue = findControl(h, "TimeValue");
	h->totalHits = findControl(h, "TotalHits");
	h->totalHitsValue = findControl(h, "TotalHitsValue");
	h->longestStreak = findControl(h, "LongestHitStreak");
	h->longestStreakValue = findControl(h, "LongestHitStreakValue");
	h->totalKOs = findControl(h, "TotalKOs");
	h->soloKOsValue = findControl(h, "SoloKOsValue");
	h->soloRewardText = findControl(h, "SoloRewardText");
	for (int i = 0; i < COMPLETION_STREAK_WINNERS; i++) {
		char name[32];
		snprintf(name, sizeof(name), "LongestStreakWinner%d", i + 1);
		h->streakWinner[i] = findControl(h, name);
	}
	for (int j = 0; j < COMPLETION_PLAYERS; j++) {
		char name[32];
		snprintf(name, sizeof(name), "TotalKO%d", j);
		h->koPortrait[j] = findControl(h, name);
		h->koValue[j] = h->koPortrait[j] >= 0 ? menuFind(&h->menu, "KOsValue", h->koPortrait[j]) : -1;
	}
	h->koWinnerStar = findControl(h, "KOWinnerStar");
	h->multiplayerReward = findControl(h, "MultiplayerReward");
	h->winnerName = findControl(h, "WinnerName");
	h->wonTheText = findControl(h, "WonTheText");
	h->rewardBanner = findControl(h, "RewardBanner");
	h->rewardWinnerTitle = findControl(h, "RewardWinnerTitle");
	h->rewardWinnerText = findControl(h, "RewardWinnerText");
	// (what the states change and Reset leaves: the winner's name and its color, the award's texts and title's scale)
	if (h->winnerName >= 0) {
		const MenuControl* c = ctl(h, h->winnerName);
		snprintf(h->winnerNameText, sizeof(h->winnerNameText), "%s", c->overrideString[0] ? c->overrideString : c->text);
		h->winnerNameColor = colorOf(c->textColor);
	}
	if (h->rewardWinnerTitle >= 0) {
		snprintf(h->rewardTitle, sizeof(h->rewardTitle), "%s", ctl(h, h->rewardWinnerTitle)->text);
		h->rewardTitleScale = ctl(h, h->rewardWinnerTitle)->scale;
	}
	if (h->rewardWinnerText >= 0)
		snprintf(h->rewardText, sizeof(h->rewardText), "%s", ctl(h, h->rewardWinnerText)->text);
	h->ok = true;
	completionReset(h);
	return true;
}

void completionFree(CompletionHUD* h)
{
	menuFree(&h->menu);
	memset(h, 0, sizeof(*h));
}

void completionCoopStart(CompletionHUD* h, const LevelCompleteInfo* players)
{
	if (!h->ok || !h->env.dataSet)
		return;
	for (int id = 0; id < COMPLETION_PLAYERS; id++) {
		h->portraitSet[id] = NULL;
		const char* name = players->character[id]; // (by PlayerID: "" for none)
		if (!name[0])
			continue;
		char path[96]; // (2d\Animations\Menu\LevelComplete\{InternalName}\{InternalName})
		snprintf(path, sizeof(path), "anim/Menu/LevelComplete/%s/%s.anm", name, name);
		h->portraitSet[id] = h->env.dataSet(path);
		if (h->portraitSet[id] && h->env.preload)
			h->env.preload(h->portraitSet[id], players->palette[id]);
	}
	h->levelCompleteSet = NULL;
	if (h->koWinnerStar >= 0 && ext(h, h->koWinnerStar) && ext(h, h->koWinnerStar)->animPath[0]) {
		h->levelCompleteSet = h->env.dataSet(ext(h, h->koWinnerStar)->animPath);
		if (h->levelCompleteSet && h->env.preload)
			h->env.preload(h->levelCompleteSet, ext(h, h->koWinnerStar)->palette);
	}
	if (h->koWinnerStar >= 0)
		h->set[h->koWinnerStar] = h->levelCompleteSet;
	if (h->rewardBanner >= 0)
		h->set[h->rewardBanner] = h->levelCompleteSet;
}

static void changeState(CompletionHUD* h, int state);

void completionReset(CompletionHUD* h)
{
	if (!h->ok)
		return;
	// GameMenu.Reset: every control as the menu has it, where it was (GameObject2d.Reset: its InitialPosition); an
	// animated control's palette and tint as it was set (Animator.Reset)
	for (int i = 0; i < h->menu.count; i++) {
		h->visible[i] = ctl(h, i)->visible != 0;
		h->pos[i][0] = ctl(h, i)->x;
		h->pos[i][1] = ctl(h, i)->y;
		const MenuControlExt* e = ext(h, i);
		h->palette[i] = e ? e->palette : 0;
		// (StartAnimColor: the menu's; the game's screen is made anew with each stage, so the banner's last winner's
		// color doesn't stay)
		h->animColor[i] = e ? colorOf(e->startAnimColor) : kWhite;
		h->set[i] = NULL;
	}
	// (the star's and the banner's set: the menu's, loaded with a co-op stage)
	if (h->koWinnerStar >= 0)
		h->set[h->koWinnerStar] = h->levelCompleteSet;
	if (h->rewardBanner >= 0)
		h->set[h->rewardBanner] = h->levelCompleteSet;
	if (h->darkBG >= 0)
		h->darkAlpha = ctl(h, h->darkBG)->boxColor[3];
	if (h->title >= 0) {
		const MenuControl* t = ctl(h, h->title);
		h->titleColor = colorOf(t->textColor);
		h->titleInner = colorOf(t->innerOutlineColor);
		h->titleOuter = colorOf(t->outerOutlineColor);
	}
	if (h->timeValue >= 0)
		snprintf(h->timeText, sizeof(h->timeText), "%s", ctl(h, h->timeValue)->overrideString);
	h->hitsShown = h->streakShown = h->kosShown = 0;
	h->soloRewardScale = h->soloRewardText >= 0 ? ctl(h, h->soloRewardText)->scale : 1;
	// CompletionHUD.Reset: the title, the tally's lines, the portraits, the star, both rewards and the flash hidden;
	// the KO values white
	setVisible(h, h->title, false);
	setVisible(h, h->totalHits, false);
	setVisible(h, h->longestStreak, false);
	for (int i = 0; i < COMPLETION_STREAK_WINNERS; i++)
		setVisible(h, h->streakWinner[i], false);
	for (int j = 0; j < COMPLETION_PLAYERS; j++) {
		setVisible(h, h->koPortrait[j], false);
		h->koColor[j] = kWhite;
		h->koShown[j] = 0;
	}
	setVisible(h, h->time, false);
	setVisible(h, h->soloKOsValue, false);
	setVisible(h, h->koWinnerStar, false);
	setVisible(h, h->totalKOs, false);
	setVisible(h, h->soloRewardText, false);
	setVisible(h, h->multiplayerReward, false);
	setVisible(h, h->rewardBanner, false);
	setVisible(h, h->rewardWinnerTitle, false);
	setVisible(h, h->rewardWinnerText, false);
	setVisible(h, h->flashBox, false);
	h->hasInfo = false;
	h->state = CS_INACTIVE_IDLE;
	h->stateTimer = 0;
}

void completionSetInfo(CompletionHUD* h, const LevelCompleteInfo* info, int stageIndex)
{
	h->info = *info;
	h->hasInfo = true;
	h->stageIndex = stageIndex;
}

void completionShow(CompletionHUD* h)
{
	if (!h->ok)
		return;
	changeState(h, h->hasInfo ? CS_WAIT_FOR_FADE_OUT : CS_WAIT_FOR_COMPLETION_MESSAGE);
}

bool completionOnScreen(const CompletionHUD* h) { return h->ok && h->state != CS_INACTIVE_IDLE && h->state != CS_WAIT_FOR_FADE_OUT; }
bool completionIsDisappearing(const CompletionHUD* h) { return h->state == CS_DISAPPEAR; }
bool completionIsIdle(const CompletionHUD* h) { return h->state == CS_ACTIVE_IDLE; }

void completionConfirm(CompletionHUD* h)
{
	if (completionOnScreen(h) && !completionIsDisappearing(h))
		changeState(h, CS_DISAPPEAR);
}

static void (*gShake)(void* ctx, float x, float y, float duration);
static void* gShakeCtx;

// An animated control's AnimationPath (and palette) as a player's portrait: that PlayerID's
static void setPortrait(CompletionHUD* h, int i, int id)
{
	h->set[i] = id >= 0 && id < COMPLETION_PLAYERS ? h->portraitSet[id] : NULL;
	h->palette[i] = id >= 0 && id < COMPLETION_PLAYERS ? h->info.palette[id] : 1;
}

// The animation an animated control shows: its StartAnim's (its index in the set it started with: a portrait set's
// only one, whichever character's)
static int controlAnim(const CompletionHUD* h, int i)
{
	const MenuControlExt* e = ext(h, i);
	int a = e && e->startAnim[0] && h->set[i] ? animFind(h->set[i], e->startAnim) : -1;
	return a >= 0 ? a : 0;
}

static void runState(CompletionHUD* h, int state, int step, float dt)
{
	float* t = &h->stateTimer;
	const LevelCompleteInfo* info = &h->info;
	switch (state) {
	case CS_WAIT_FOR_COMPLETION_MESSAGE:
		// (the message always came first here)
		if (step == STEP_CONSTRUCTOR)
			*t = 15;
		else if (step == STEP_TICK) {
			*t -= dt;
			changeState(h, h->hasInfo ? CS_WAIT_FOR_FADE_OUT : CS_ACTIVE_IDLE);
		}
		break;
	case CS_WAIT_FOR_FADE_OUT:
		if (step == STEP_CONSTRUCTOR)
			*t = 0;
		else if (step == STEP_TICK) {
			*t += dt;
			if (*t >= gSettings.completionPreAnimDelay) {
				if (gAudioHooks && strcmp(gAudioHooks->currentMusic(), gSettings.completionMusic) != 0)
					gAudioHooks->playMusic(gSettings.completionMusic, "", true, false, 1);
				changeState(h, CS_FADE_TO_BLACK);
			}
		}
		break;
	case CS_FADE_TO_BLACK: {
		int full = h->darkBG >= 0 ? ctl(h, h->darkBG)->boxColor[3] : 128;
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->darkBG, true);
			*t = 0;
			h->darkAlpha = 0;
		} else if (step == STEP_TICK) {
			h->darkAlpha = (int)((float)full * (*t / kFadeToBlackTime));
			*t += dt;
			if (*t > kFadeToBlackTime)
				changeState(h, CS_WAIT_FOR_FLASH);
		} else if (step == STEP_DESTRUCTOR) {
			h->darkAlpha = full;
		}
		break;
	}
	case CS_WAIT_FOR_FLASH:
		if (step == STEP_CONSTRUCTOR)
			*t = 0;
		else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 1)
				changeState(h, CS_FLASH);
		}
		break;
	case CS_FLASH:
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->flashBox, true);
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.03f)
				changeState(h, CS_TEXT_FLASH);
		} else if (step == STEP_DESTRUCTOR) {
			setVisible(h, h->flashBox, false);
		}
		break;
	case CS_TEXT_FLASH: {
		u32 color = h->title >= 0 ? colorOf(ctl(h, h->title)->textColor) : kWhite;
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->title, true);
			h->titleColor = h->titleInner = h->titleOuter = kWhite;
			*t = 0;
		} else if (step == STEP_TICK) {
			h->titleColor = lerpRGBA(kWhite, color, *t / 0.06f);
			h->titleInner = lerpRGBA(kWhite, kBlack, *t / 0.06f);
			*t += dt;
			if (*t > 0.06f)
				changeState(h, CS_WAIT_FOR_TALLY_START);
		} else if (step == STEP_DESTRUCTOR) {
			h->titleColor = color;
			h->titleInner = kBlack;
		}
		break;
	}
	case CS_WAIT_FOR_TALLY_START:
		if (step == STEP_CONSTRUCTOR)
			*t = 0;
		else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.5f)
				changeState(h, CS_SHOW_TIME);
		}
		break;
	case CS_SHOW_TIME:
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->time, true);
			formatTime(h->timeText, sizeof(h->timeText), 0);
			*t = 0;
		} else if (step == STEP_TICK) {
			// (the count goes on past the time until the state ends: whole seconds)
			float counter = (float)(int)(info->timeInStage * (*t / 0.18f));
			formatTime(h->timeText, sizeof(h->timeText), counter);
			*t += dt;
			if (*t > 0.5f)
				changeState(h, CS_SHOW_TOTAL_HITS);
		} else if (step == STEP_DESTRUCTOR) {
			formatTime(h->timeText, sizeof(h->timeText), info->timeInStage);
		}
		break;
	case CS_SHOW_TOTAL_HITS:
		if (step == STEP_CONSTRUCTOR) {
			h->hitsShown = 0;
			setVisible(h, h->totalHits, true);
			setVisible(h, h->totalHitsValue, false);
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.5f)
				changeState(h, CS_SHOW_TOTAL_HITS_VALUE);
		}
		break;
	case CS_SHOW_TOTAL_HITS_VALUE:
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->totalHitsValue, true);
			*t = 0;
		} else if (step == STEP_TICK) {
			h->hitsShown = (float)(int)((float)info->totalHitCount * (*t / 0.18f));
			*t += dt;
			if (*t > 0.18f)
				changeState(h, CS_SHOW_LONGEST_STREAK);
		} else if (step == STEP_DESTRUCTOR) {
			h->hitsShown = (float)info->totalHitCount;
		}
		break;
	case CS_SHOW_LONGEST_STREAK:
		if (step == STEP_CONSTRUCTOR) {
			h->streakShown = 0;
			setVisible(h, h->longestStreak, true);
			setVisible(h, h->longestStreakValue, false);
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.5f)
				changeState(h, CS_SHOW_LONGEST_STREAK_VALUE);
		}
		break;
	case CS_SHOW_LONGEST_STREAK_VALUE:
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->longestStreakValue, true);
			*t = 0;
		} else if (step == STEP_TICK) {
			h->streakShown = (float)(int)((float)info->longestHitStreak * (*t / 0.18f));
			*t += dt;
			if (*t > 0.18f) // (alone: no streak winner portraits)
				changeState(h, info->players == 1 ? CS_SHOW_KOS : CS_SHOW_LONGEST_STREAK_WINNER);
		} else if (step == STEP_DESTRUCTOR) {
			h->streakShown = (float)info->longestHitStreak;
		}
		break;
	case CS_SHOW_LONGEST_STREAK_WINNER:
		if (step == STEP_CONSTRUCTOR) {
			// Each player with the longest streak (PlayerManager's order, up to 4): its portrait left of the value,
			// the next further left; all shown now (the tick shows them again one at a time)
			h->streakPlayerCount = 0;
			for (int i = 0; i < COMPLETION_STREAK_WINNERS; i++)
				setVisible(h, h->streakWinner[i], false);
			if (h->hasInfo && info->longestHitStreakWinners) {
				int num = 0;
				char value[16];
				snprintf(value, sizeof(value), "%d", (int)h->streakShown);
				float valueWidth = measure(h, h->longestStreakValue, value);
				for (int id = 0; id < COMPLETION_PLAYERS; id++) { // (by PlayerID: one that's left the game has none)
					if (!(info->longestHitStreakWinners & (1u << id)) || h->streakPlayerCount >= COMPLETION_STREAK_WINNERS ||
					    !info->character[id][0])
						continue;
					int c = h->streakWinner[h->streakPlayerCount++];
					if (c < 0)
						continue;
					setPortrait(h, c, id);
					h->visible[c] = true;
					const AnimSet* set = h->set[c];
					int width = set && set->hdr->frameCount ? set->frames[set->anims[controlAnim(h, c)].firstFrame].rectW : 0;
					h->pos[c][0] = h->pos[h->longestStreakValue][0] - valueWidth - (float)((width - 8) * (num + 1));
					num++;
				}
			}
			h->streakPlayerIndex = 0;
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.1f) {
				if (h->streakPlayerIndex >= h->streakPlayerCount) {
					changeState(h, CS_SHOW_KOS);
					break;
				}
				setVisible(h, h->streakWinner[h->streakPlayerIndex++], true);
				*t -= 0.1f;
			}
		}
		break;
	case CS_SHOW_KOS:
		if (step == STEP_CONSTRUCTOR) {
			// The players with KOs: one, the solo value; more, each one's portrait and value
			h->koPlayerCount = 0;
			for (int i = 0; i < COMPLETION_PLAYERS; i++)
				if (info->totalKOs[i] != -1 && info->character[i][0])
					h->koPlayerIDs[h->koPlayerCount++] = i;
			setVisible(h, h->totalKOs, true);
			h->kosShown = 0;
			bool solo = h->koPlayerCount <= 1;
			setVisible(h, h->soloKOsValue, solo);
			for (int j = 0; j < COMPLETION_PLAYERS; j++) {
				if (solo || j >= h->koPlayerCount) {
					setVisible(h, h->koPortrait[j], false);
				} else {
					setVisible(h, h->koPortrait[j], true);
					if (h->koPortrait[j] >= 0)
						setPortrait(h, h->koPortrait[j], h->koPlayerIDs[j]);
					h->koShown[j] = 0;
				}
			}
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.5f)
				changeState(h, CS_SHOW_KOS_VALUES);
		}
		break;
	case CS_SHOW_KOS_VALUES:
		if (step == STEP_CONSTRUCTOR) {
			*t = 0;
		} else if (step == STEP_TICK) {
			if (h->koPlayerCount == 1)
				h->kosShown = (float)(int)((float)info->totalKOs[h->koPlayerIDs[0]] * (*t / 0.18f));
			else
				for (int j = 0; j < h->koPlayerCount; j++)
					h->koShown[j] = (float)(int)((float)info->totalKOs[h->koPlayerIDs[j]] * (*t / 0.18f));
			*t += dt;
			if (*t > 0.18f)
				changeState(h, h->koPlayerCount <= 1 ? CS_SHOW_SOLO_REWARD_TEXT : CS_SHOW_KOS_WINNER);
		} else if (step == STEP_DESTRUCTOR) {
			if (h->koPlayerCount == 1)
				h->kosShown = (float)info->totalKOs[h->koPlayerIDs[0]];
			else
				for (int j = 0; j < h->koPlayerCount; j++)
					h->koShown[j] = (float)info->totalKOs[h->koPlayerIDs[j]];
		}
		break;
	case CS_SHOW_KOS_WINNER:
		if (step == STEP_CONSTRUCTOR) {
			// The most KOs (the first of a tie): the star by its portrait (where the menu has it by the first), its
			// value yellow
			int index = 0;
			for (int i = 1; i < h->koPlayerCount; i++)
				if (info->totalKOs[h->koPlayerIDs[i]] > info->totalKOs[h->koPlayerIDs[index]])
					index = i;
			setVisible(h, h->koWinnerStar, true);
			if (h->koWinnerStar >= 0 && h->koPortrait[index] >= 0 && h->koPortrait[0] >= 0)
				for (int k = 0; k < 2; k++)
					h->pos[h->koWinnerStar][k] = h->pos[h->koPortrait[index]][k] +
					                             ((k ? ctl(h, h->koWinnerStar)->y : ctl(h, h->koWinnerStar)->x) -
					                              (k ? ctl(h, h->koPortrait[0])->y : ctl(h, h->koPortrait[0])->x));
			h->koColor[index] = colorOf(kYellow);
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.1f)
				changeState(h, CS_SHOW_REWARD_WINNER);
		}
		break;
	case CS_SHOW_SOLO_REWARD_TEXT:
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->soloRewardText, true);
			h->soloRewardScale = 2;
			*t = 0;
		} else if (step == STEP_TICK) {
			h->soloRewardScale = 2 + (1 - 2) * (*t / 0.2f);
			*t += dt;
			if (*t > 0.2f)
				changeState(h, CS_SCREEN_SHAKE);
		} else if (step == STEP_DESTRUCTOR) {
			h->soloRewardScale = 1;
		}
		break;
	case CS_SHOW_REWARD_WINNER:
		if (step == STEP_CONSTRUCTOR) {
			// "<winner> won the": the winner's name in its star color, the banner in its menu color, the award's texts
			if (h->hasInfo && info->award != COMPLETION_AWARD_NONE && info->awardWinner >= 0) {
				int w = info->awardWinner;
				if (w < COMPLETION_PLAYERS && info->character[w][0]) {
					snprintf(h->winnerNameText, sizeof(h->winnerNameText), "%s", info->character[w]);
					h->winnerNameColor = colorOf(info->menuStarAColor[w]);
					if (h->rewardBanner >= 0)
						h->animColor[h->rewardBanner] = colorOf(info->menuColor[w]);
				}
				if (h->wonTheText >= 0 && h->winnerName >= 0)
					h->pos[h->wonTheText][0] = h->pos[h->winnerName][0] + measure(h, h->winnerName, h->winnerNameText) + 4;
				if (info->award >= 0 && info->award < COMPLETION_AWARD_NONE) {
					char id[64];
					snprintf(id, sizeof(id), "mnuCompletionScreen%sTitle", kAwardNames[info->award]);
					snprintf(h->rewardTitle, sizeof(h->rewardTitle), "%s", h->env.string ? h->env.string(id) : id);
					snprintf(id, sizeof(id), "mnuCompletionScreen%sDesc", kAwardNames[info->award]);
					snprintf(h->rewardText, sizeof(h->rewardText), "%s", h->env.string ? h->env.string(id) : id);
				}
				setVisible(h, h->multiplayerReward, true);
				setVisible(h, h->winnerName, true);
				setVisible(h, h->wonTheText, true);
				// (the winner's controller's rumble: none here)
			}
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.5f)
				changeState(h, CS_SHOW_REWARD_BANNER);
		}
		break;
	case CS_SHOW_REWARD_BANNER:
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->rewardWinnerTitle, true);
			setVisible(h, h->rewardBanner, true);
			h->rewardTextScale = h->soloRewardScale; // (_rewardTextScale = the solo reward text's scale: the menu's)
			*t = 0;
		} else if (step == STEP_TICK) {
			h->rewardTitleScale = h->rewardTextScale + (1 - h->rewardTextScale) * (*t / 0.1f);
			*t += dt;
			if (*t > 0.1f)
				changeState(h, CS_SCREEN_SHAKE);
		} else if (step == STEP_DESTRUCTOR) {
			h->rewardTitleScale = 1;
		}
		break;
	case CS_SCREEN_SHAKE:
		if (step == STEP_CONSTRUCTOR) {
			if (gShake)
				gShake(gShakeCtx, 0, 4, 0.39f);
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.39f)
				changeState(h, info->players == 1 ? CS_ACTIVE_IDLE : CS_SHOW_REWARD_TEXT);
		} else if (step == STEP_DESTRUCTOR) {
			h->soloRewardScale = 1;
		}
		break;
	case CS_SHOW_REWARD_TEXT:
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->rewardWinnerText, true);
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.1f)
				changeState(h, CS_ACTIVE_IDLE);
		}
		break;
	case CS_DISAPPEAR: {
		int full = h->darkBG >= 0 ? ctl(h, h->darkBG)->boxColor[3] : 128;
		// (the reward: alone, its text; with more players, the multiplayer reward)
		int reward = info->players == 1 ? h->soloRewardText : info->players > 1 ? h->multiplayerReward : -1;
		if (step == STEP_CONSTRUCTOR) {
			*t = 0;
		} else if (step == STEP_TICK) {
			// Every 0.3 s one part goes (the title, the hits, the streak, the reward), then the dimming fades.
			*t += dt;
			if (*t > 0.3f) {
				if (isVisible(h, h->title)) {
					setVisible(h, h->title, false);
					*t = 0;
				} else if (isVisible(h, h->totalHits)) {
					setVisible(h, h->totalHits, false);
					*t = 0;
				} else if (isVisible(h, h->longestStreak)) {
					setVisible(h, h->longestStreak, false);
					*t = 0;
				} else if (isVisible(h, reward)) {
					setVisible(h, reward, false);
					*t = 0;
				} else {
					h->darkAlpha = 0;
					changeState(h, CS_INACTIVE_IDLE);
				}
			} else if (!isVisible(h, reward)) {
				int a = (int)((float)full * (1 - *t / kFadeToBlackTime));
				h->darkAlpha = a < 0 ? 0 : a > 255 ? 255 : a; // (Color clamps)
			}
		}
		break;
	}
	case CS_ACTIVE_IDLE:
		if (step == STEP_CONSTRUCTOR) {
			*t = 0;
			if (gPlaySoundHook)
				gPlaySoundHook("VO\\LevelComplete");
		}
		break;
	default:
		if (step == STEP_CONSTRUCTOR)
			*t = 0;
		break;
	}
}

static void changeState(CompletionHUD* h, int state)
{
	runState(h, h->state, STEP_DESTRUCTOR, 0);
	h->state = state;
	runState(h, state, STEP_CONSTRUCTOR, 0);
}

void completionTick(CompletionHUD* h, float dt, void (*shake)(void* ctx, float x, float y, float duration), void* ctx)
{
	if (!h->ok)
		return;
	gShake = shake;
	gShakeCtx = ctx;
	runState(h, h->state, STEP_TICK, dt);
}

// ---- Drawing ----

// Renderer.DrawTextAligned (the position rounded, as DrawText does).
static void drawTextAligned(const GameFont* f, const char* text, float x, float y, int alignment, float scale,
                            u32 color, u32 outline)
{
	if (alignment == 1)
		x -= ceilf(fontMeasureWidth(f, text) * 0.5f) * scale;
	else if (alignment == 2)
		x -= fontMeasureWidth(f, text) * scale;
	fontDraw(f, text, roundf(x), roundf(y), scale, color, outline, 0.9f);
}

// MenuTextControl / FloatTextControl.Render: the drop shadow (in its color, outlined in it when outlined), then the text.
static void drawText(const MenuControl* c, const GameFont* f, const char* text, float x, float y, float scale, u32 color)
{
	if (!f || !text[0])
		return;
	u32 outline = colorOf(c->outlineColor);
	if (c->dropShadowOffset[0] != 0 || c->dropShadowOffset[1] != 0) {
		u32 shadow = colorOf(c->dropShadowColor);
		drawTextAligned(f, text, x + c->dropShadowOffset[0], y + c->dropShadowOffset[1], c->alignment, scale, shadow,
		                c->outlineColor[3] > 0 ? shadow : 0);
	}
	drawTextAligned(f, text, x, y, c->alignment, scale, color, outline);
}

// MenuTitleHeader.Render: the outer outline color around the text 3 px out, the inner outline color within 2 px,
// then the text in its gradient.
static void drawTitle(const CompletionHUD* h, const GameFont* f, const char* text, float ox, float oy)
{
	const MenuControl* c = ctl(h, h->title);
	float scale = c->scale > 0 ? c->scale : 1;
	float x = ox + floorf(h->pos[h->title][0]), y = oy + floorf(h->pos[h->title][1]);
	float w = fontMeasureWidth(f, text);
	float left = c->alignment == 1 ? x - ceilf(w * 0.5f) * scale : c->alignment == 2 ? x - w * scale : x;
	// (the outline's 49 stamps as the rectangles they come to, when they can be)
	if (scale == 1 && fontDrawTitleOutline(f, text, left, y, h->titleInner, h->titleOuter, 0.9f)) {
		fontDrawGradient(f, text, roundf(left), roundf(y), scale, h->titleColor, colorOf(c->textColor2), 0.9f);
		return;
	}
	for (int pass = 0; pass < 3; pass++)
		for (int j = -3; j <= 3; j++)
			for (int k = -3; k <= 3; k++) {
				int aj = abs(j), ak = abs(k);
				float px = roundf(left + (float)j), py = roundf(y + (float)k);
				if (pass == 0 && (aj >= 3 || ak >= 3))
					fontDraw(f, text, px, py, scale, h->titleOuter, 0, 0.9f);
				else if (pass == 1 && aj < 3 && ak < 3)
					fontDraw(f, text, px, py, scale, h->titleInner, 0, 0.9f);
				else if (pass == 2 && j == 0 && k == 0)
					fontDrawGradient(f, text, px, py, scale, h->titleColor, colorOf(c->textColor2), 0.9f);
			}
}

static void drawBox(const MenuControl* c, float ox, float oy, u32 color)
{
	C2D_DrawRectSolid(ox + (float)c->box[0], oy + (float)c->box[1], 0.9f, (float)c->box[2], (float)c->box[3], color);
}

// AnimatedObjectControl.Render: its animation's frame where it is (the menu isn't ticked: its first), tinted
static void drawAnimated(const CompletionHUD* h, int i, float ox, float oy)
{
	const AnimSet* set = h->set[i];
	if (!set || !h->env.sheetSet || !set->hdr->animCount)
		return;
	const AnimSet* sheet = h->env.sheetSet(set, h->palette[i]);
	const MenuControlExt* e = ext(h, i);
	if (sheet)
		animDrawFrameColored(sheet, 0, set->anims[controlAnim(h, i)].firstFrame, floorf(ox + h->pos[i][0]),
		                     floorf(oy + h->pos[i][1]), 0.9f, e && (e->flags & MENU_FLIPPED), -1, h->animColor[i]);
}

// A control's own part: its box, text or frame
static void drawSelf(const CompletionHUD* h, int i, float ox, float oy, const GameFont* (*font)(const char* name))
{
	const MenuControl* c = ctl(h, i);
	const GameFont* f = c->font[0] ? font(c->font) : NULL;
	float x = ox + h->pos[i][0], y = oy + h->pos[i][1];
	char buf[96];
	if (i == h->darkBG) {
		drawBox(c, ox, oy, C2D_Color32(c->boxColor[0], c->boxColor[1], c->boxColor[2], (u8)h->darkAlpha));
	} else if (i == h->flashBox) {
		drawBox(c, ox, oy, colorOf(c->boxColor));
	} else if (i == h->title) {
		if (f) {
			char title[96];
			// string.Format(title, stage index)
			const char* p = strstr(c->text, "{0}");
			if (p)
				snprintf(title, sizeof(title), "%.*s%d%s", (int)(p - c->text), c->text, h->stageIndex, p + 3);
			else
				snprintf(title, sizeof(title), "%s", c->text);
			drawTitle(h, f, title, ox, oy);
		}
	} else if (!strcmp(c->type, "AnimatedObjectControl")) {
		drawAnimated(h, i, ox, oy);
	} else if (i == h->timeValue) {
		drawText(c, f, h->timeText, x, y, c->scale, colorOf(c->textColor));
	} else if (i == h->totalHitsValue || i == h->longestStreakValue || i == h->soloKOsValue) {
		float v = i == h->totalHitsValue ? h->hitsShown : i == h->longestStreakValue ? h->streakShown : h->kosShown;
		snprintf(buf, sizeof(buf), "%d", (int)v);
		drawText(c, f, buf, x, y, c->scale, colorOf(c->textColor));
	} else if (i == h->soloRewardText) {
		drawText(c, f, c->overrideString[0] ? c->overrideString : c->text, x, y, h->soloRewardScale, colorOf(c->textColor));
	} else if (i == h->winnerName) {
		drawText(c, f, h->winnerNameText, x, y, c->scale, h->winnerNameColor);
	} else if (i == h->rewardWinnerTitle || i == h->rewardWinnerText) {
		const MenuControlExt* e = ext(h, i);
		snprintf(buf, sizeof(buf), "%s", i == h->rewardWinnerTitle ? h->rewardTitle : h->rewardText);
		if (e && e->textCase) // (MenuTextControl.Case: the title's upper case)
			for (char* q = buf; *q; q++)
				*q = (char)(e->textCase == 2 ? toupper((unsigned char)*q) : tolower((unsigned char)*q));
		drawText(c, f, buf, x, y, i == h->rewardWinnerTitle ? h->rewardTitleScale : c->scale, colorOf(c->textColor));
	} else {
		for (int j = 0; j < COMPLETION_PLAYERS; j++)
			if (i == h->koValue[j]) {
				snprintf(buf, sizeof(buf), "%d", (int)h->koShown[j]);
				drawText(c, f, buf, x, y, c->scale, h->koColor[j]);
				return;
			}
		if (!strcmp(c->type, "MenuTextControl"))
			drawText(c, f, c->overrideString[0] ? c->overrideString : c->text, x, y, c->scale, colorOf(c->textColor));
	}
}

// MenuObject.Render: a visible control and what's in it, in the menu's order: a text control's children first, then
// its text (MenuTextControl / FloatTextControl.Render: base.Render first); anything else itself first
static void drawControl(const CompletionHUD* h, int i, float ox, float oy, const GameFont* (*font)(const char* name))
{
	if (!h->visible[i])
		return;
	const char* type = ctl(h, i)->type;
	bool childrenFirst = !strcmp(type, "MenuTextControl") || !strcmp(type, "FloatTextControl");
	if (!childrenFirst)
		drawSelf(h, i, ox, oy, font);
	for (int j = i + 1; j < h->menu.count; j++)
		if (ctl(h, j)->parent == i)
			drawControl(h, j, ox, oy, font);
	if (childrenFirst)
		drawSelf(h, i, ox, oy, font);
}

void completionDraw(const CompletionHUD* h, float ox, float oy, const GameFont* (*font)(const char* name))
{
	if (!completionOnScreen(h))
		return;
	// GameMenu.Render: the top controls in order (the flash box last)
	for (int i = 0; i < h->menu.count; i++)
		if (ctl(h, i)->parent < 0)
			drawControl(h, i, ox, oy, font);
}
