#include "completion.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "animdata.h"
#include "data.h"
#include "settings.h"

// A control of the packed menu (tools/pack_menu.py).
struct MenuControl {
	char    name[32], type[24], font[24], text[64], overrideString[32];
	float   x, y, scale;
	int32_t alignment; // 0 left, 1 centered, 2 right
	uint8_t textColor[4], outlineColor[4], innerOutlineColor[4], outerOutlineColor[4], textColor2[4], boxColor[4];
	int32_t box[4];
	int32_t visible;
	float   dropShadowOffset[2];
	uint8_t dropShadowColor[4];
	int32_t parent;
};
_Static_assert(sizeof(MenuControl) == 252, "MenuControl must match tools/pack_menu.py");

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

static int findControl(const CompletionHUD* h, const char* name)
{
	for (int i = 0; i < h->count; i++)
		if (!strcmp(h->controls[i].name, name))
			return i;
	return -1;
}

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

// $"{TimeSpan.FromSeconds(seconds):mm\:ss\.ff}"
static void formatTime(char* out, size_t size, double seconds)
{
	long long ticks = (long long)(seconds * 10000000.0);
	int minutes = (int)((ticks / 600000000LL) % 60), secs = (int)((ticks / 10000000LL) % 60);
	int hundredths = (int)((ticks / 100000LL) % 100);
	snprintf(out, size, "%02d:%02d.%02d", minutes, secs, hundredths);
}

bool completionLoad(CompletionHUD* h)
{
	memset(h, 0, sizeof(*h));
	size_t size;
	uint8_t* b = dataReadFile("menu/CompletionHUD.mnu", &size);
	if (!b || size < 8 || memcmp(b, "TMNU", 4) != 0) {
		free(b);
		return false;
	}
	uint32_t count;
	memcpy(&count, b + 4, 4);
	if (count > 64 || size < 8 + count * sizeof(MenuControl)) {
		free(b);
		return false;
	}
	h->blob = b;
	h->controls = (const MenuControl*)(b + 8);
	h->count = (int)count;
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
	h->ok = true;
	completionReset(h);
	return true;
}

void completionFree(CompletionHUD* h)
{
	free(h->blob);
	memset(h, 0, sizeof(*h));
}

static void changeState(CompletionHUD* h, int state);

void completionReset(CompletionHUD* h)
{
	if (!h->ok)
		return;
	// GameMenu.Reset: every control as the menu has it.
	for (int i = 0; i < h->count; i++)
		h->visible[i] = h->controls[i].visible != 0;
	if (h->darkBG >= 0)
		h->darkAlpha = h->controls[h->darkBG].boxColor[3];
	if (h->title >= 0) {
		const MenuControl* t = &h->controls[h->title];
		h->titleColor = colorOf(t->textColor);
		h->titleInner = colorOf(t->innerOutlineColor);
		h->titleOuter = colorOf(t->outerOutlineColor);
	}
	if (h->timeValue >= 0)
		snprintf(h->timeText, sizeof(h->timeText), "%s", h->controls[h->timeValue].overrideString);
	h->hitsShown = h->streakShown = h->kosShown = 0;
	h->soloRewardScale = h->soloRewardText >= 0 ? h->controls[h->soloRewardText].scale : 1;
	// (and the multiplayer controls: the portraits, the KO values, the reward banner)
	for (int i = 0; i < h->count; i++) {
		const char* type = h->controls[i].type;
		if (!strcmp(type, "AnimatedObjectControl") || !strcmp(type, "GroupControl"))
			h->visible[i] = false;
	}
	setVisible(h, h->title, false);
	setVisible(h, h->totalHits, false);
	setVisible(h, h->longestStreak, false);
	setVisible(h, h->time, false);
	setVisible(h, h->soloKOsValue, false);
	setVisible(h, h->totalKOs, false);
	setVisible(h, h->soloRewardText, false);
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
		int full = h->darkBG >= 0 ? h->controls[h->darkBG].boxColor[3] : 128;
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
		u32 color = h->title >= 0 ? colorOf(h->controls[h->title].textColor) : kWhite;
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
			if (*t > 0.18f)
				changeState(h, CS_SHOW_KOS); // (one player: no streak winner portraits)
		} else if (step == STEP_DESTRUCTOR) {
			h->streakShown = (float)info->longestHitStreak;
		}
		break;
	case CS_SHOW_KOS:
		if (step == STEP_CONSTRUCTOR) {
			setVisible(h, h->totalKOs, true);
			h->kosShown = 0;
			setVisible(h, h->soloKOsValue, true); // (one player: the solo value, no portraits)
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
			h->kosShown = (float)(int)((float)info->totalKOs * (*t / 0.18f));
			*t += dt;
			if (*t > 0.18f)
				changeState(h, CS_SHOW_SOLO_REWARD_TEXT);
		} else if (step == STEP_DESTRUCTOR) {
			h->kosShown = (float)info->totalKOs;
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
	case CS_SCREEN_SHAKE:
		if (step == STEP_CONSTRUCTOR) {
			if (gShake)
				gShake(gShakeCtx, 0, 4, 0.39f);
			*t = 0;
		} else if (step == STEP_TICK) {
			*t += dt;
			if (*t > 0.39f)
				changeState(h, CS_ACTIVE_IDLE);
		} else if (step == STEP_DESTRUCTOR) {
			h->soloRewardScale = 1;
		}
		break;
	case CS_DISAPPEAR: {
		int full = h->darkBG >= 0 ? h->controls[h->darkBG].boxColor[3] : 128;
		if (step == STEP_CONSTRUCTOR) {
			*t = 0;
		} else if (step == STEP_TICK) {
			// Every 0.3 s one part goes (the title, the hits, the streak, the reward text), then the dimming fades.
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
				} else if (isVisible(h, h->soloRewardText)) {
					setVisible(h, h->soloRewardText, false);
					*t = 0;
				} else {
					h->darkAlpha = 0;
					changeState(h, CS_INACTIVE_IDLE);
				}
			} else if (!isVisible(h, h->soloRewardText)) {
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

// Shown: the control and the controls it's in.
static bool shown(const CompletionHUD* h, int i)
{
	for (int k = i, guard = 0; k >= 0 && guard < 8; k = h->controls[k].parent, guard++)
		if (!h->visible[k])
			return false;
	return true;
}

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
static void drawText(const MenuControl* c, const GameFont* f, const char* text, float ox, float oy, float scale)
{
	if (!f || !text[0])
		return;
	float x = ox + c->x, y = oy + c->y;
	u32 outline = colorOf(c->outlineColor);
	if (c->dropShadowOffset[0] != 0 || c->dropShadowOffset[1] != 0) {
		u32 shadow = colorOf(c->dropShadowColor);
		drawTextAligned(f, text, x + c->dropShadowOffset[0], y + c->dropShadowOffset[1], c->alignment, scale, shadow,
		                c->outlineColor[3] > 0 ? shadow : 0);
	}
	drawTextAligned(f, text, x, y, c->alignment, scale, colorOf(c->textColor), outline);
}

// MenuTitleHeader.Render: the outer outline color around the text 3 px out, the inner outline color within 2 px,
// then the text in its gradient.
static void drawTitle(const CompletionHUD* h, const GameFont* f, const char* text, float ox, float oy)
{
	const MenuControl* c = &h->controls[h->title];
	float scale = c->scale > 0 ? c->scale : 1;
	float x = ox + floorf(c->x), y = oy + floorf(c->y);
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

void completionDraw(const CompletionHUD* h, float ox, float oy, const GameFont* (*font)(const char* name))
{
	if (!completionOnScreen(h))
		return;
	// GameMenu.Render: the controls in order (the flash box last).
	for (int i = 0; i < h->count; i++) {
		if (!shown(h, i))
			continue;
		const MenuControl* c = &h->controls[i];
		const GameFont* f = c->font[0] ? font(c->font) : NULL;
		char buf[64];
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
		} else if (i == h->timeValue) {
			drawText(c, f, h->timeText, ox, oy, c->scale);
		} else if (i == h->totalHitsValue || i == h->longestStreakValue || i == h->soloKOsValue) {
			float v = i == h->totalHitsValue ? h->hitsShown : i == h->longestStreakValue ? h->streakShown : h->kosShown;
			snprintf(buf, sizeof(buf), "%d", (int)v);
			drawText(c, f, buf, ox, oy, c->scale);
		} else if (i == h->soloRewardText) {
			drawText(c, f, c->overrideString[0] ? c->overrideString : c->text, ox, oy, h->soloRewardScale);
		} else if (!strcmp(c->type, "MenuTextControl")) {
			drawText(c, f, c->overrideString[0] ? c->overrideString : c->text, ox, oy, c->scale);
		}
	}
}
