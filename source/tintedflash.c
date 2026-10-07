#include "tintedflash.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "settings.h"

static uint8_t kHurtColors[3][4] = { { 193, 33, 0, 255 }, { 0, 0, 0, 0 }, { 193, 33, 0, 255 } };
const FlashAnim gFlashHurt = { 0.03f, FLASH_MODE_FLASH, 3, kHurtColors };

FlashAnim gEnemyDeathFlash, gEnemyDeathDimStart, gEnemyDeathDimLoop, gEnemyDeathDimStop;

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// FNA's Color.Lerp: each channel a + (b - a) * t, truncated.
static void colorLerp(uint8_t out[4], const uint8_t a[4], const uint8_t b[4], float t)
{
	t = clamp01(t);
	for (int k = 0; k < 4; k++) {
		int v = (int)((float)a[k] + ((float)b[k] - (float)a[k]) * t);
		out[k] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
	}
}

// ParisMath.SnapToFraction (rounding half away from zero)
static float snapToFraction(float value, int stepCount)
{
	if (stepCount < 1)
		stepCount = 1;
	return (float)round((double)(value * (float)stepCount)) / (float)stepCount;
}

static void setColors(FlashAnim* a, uint8_t mode, int count)
{
	free(a->colors);
	a->delay = 0.01f;
	a->mode = mode;
	a->count = count;
	a->colors = calloc(count > 0 ? (size_t)count : 1, 4);
}

// TintedFlashAnimation.CreateLerp
static void createLerp(FlashAnim* a, uint8_t mode, const uint8_t start[4], const uint8_t end[4], float delayDuration,
                       float blendDuration, float holdDuration)
{
	const float num = 0.01f;
	delayDuration = fmaxf(delayDuration, 0);
	blendDuration = fmaxf(blendDuration, 0);
	holdDuration = fmaxf(holdDuration, 0);
	int n = (int)ceil((double)((delayDuration + blendDuration + holdDuration) / num));
	setColors(a, mode, n);
	for (int i = 0; i < n; i++) {
		float t = (float)i * num;
		colorLerp(a->colors[i], start, end, blendDuration != 0 ? clamp01((t - delayDuration) / blendDuration) : 0);
	}
}

// TintedFlashAnimation.CreateSmoothFlash
static void createSmoothFlash(FlashAnim* a, uint8_t mode, const uint8_t pre[4], const uint8_t flashStart[4],
                              const uint8_t flashEnd[4], const uint8_t post[4], float startDuration, int startSteps,
                              float blendDuration, int blendSteps, float holdDuration, float endDuration, int endSteps,
                              int endRepeats)
{
	const float num = 0.01f;
	startDuration = fmaxf(startDuration, 0);
	blendDuration = fmaxf(blendDuration, 0);
	holdDuration = fmaxf(holdDuration, 0);
	endDuration = fmaxf(endDuration, 0);
	if (endRepeats < 1)
		endRepeats = 1;
	int n = (int)ceil((double)((startDuration + blendDuration + holdDuration + endDuration * (float)endRepeats) / num));
	setColors(a, mode, n);
	for (int i = 0; i < n; i++) {
		float t = (float)i * num;
		if (t < startDuration) {
			colorLerp(a->colors[i], pre, flashStart,
			          startDuration != 0 ? snapToFraction(clamp01(t / startDuration), startSteps) : 1);
		} else if (t < startDuration + blendDuration + holdDuration) {
			colorLerp(a->colors[i], flashStart, flashEnd,
			          blendDuration != 0 ? snapToFraction(clamp01((t - startDuration) / blendDuration), blendSteps) : 1);
		} else {
			float k = 1;
			if (endDuration != 0 && i < n - 1)
				k = snapToFraction(fmodf(t - startDuration - blendDuration - holdDuration, endDuration) / endDuration,
				                   endSteps);
			colorLerp(a->colors[i], flashEnd, post, k);
		}
	}
}

void flashBuildSettingsAnims(void)
{
	static const uint8_t kTransparent[4] = { 0, 0, 0, 0 };
	const GameSettings* g = &gSettings;
	createSmoothFlash(&gEnemyDeathFlash, FLASH_MODE_ALPHA_BLEND, g->enemyDeathFlashPreFlashColor,
	                  g->enemyDeathFlashFlashStartColor, g->enemyDeathFlashFlashEndColor, g->enemyDeathDimStartColor,
	                  g->enemyDeathFlashStartDuration, g->enemyDeathFlashStartStepCount, g->enemyDeathFlashBlendDuration,
	                  g->enemyDeathFlashBlendStepCount, g->enemyDeathFlashHoldDuration, g->enemyDeathFlashEndDuration,
	                  g->enemyDeathFlashEndStepCount, 1);
	createLerp(&gEnemyDeathDimStart, FLASH_MODE_ALPHA_BLEND, g->enemyDeathDimStartColor, g->enemyDeathDimEndColor, 0,
	           g->enemyDeathDimFadeInDuration, 0);
	createLerp(&gEnemyDeathDimLoop, FLASH_MODE_ALPHA_BLEND, g->enemyDeathDimEndColor, g->enemyDeathDimEndColor, 0, 30, 0);
	createLerp(&gEnemyDeathDimStop, FLASH_MODE_ALPHA_BLEND, g->enemyDeathDimEndColor, kTransparent, 0,
	           g->enemyDeathDimFadeOutDuration, 0);
}

void flashStop(TintedFlash* f)
{
	f->interruptible = true;
	f->active = false;
	f->anim = NULL;
	f->hasColor = false;
	f->timer = 0;
}

void flashStart(TintedFlash* f, const FlashAnim* anim, uint8_t loop)
{
	if (!f->interruptible)
		return;
	f->active = true;
	f->anim = anim;
	f->hasColor = false;
	f->timer = 0;
	f->loop = loop;
	f->duration = loop == FLASH_LOOP ? 0 : anim->delay * (float)anim->count;
}

void flashStartColor(TintedFlash* f, uint8_t mode, const uint8_t color[4], float duration, float interval,
                     float intervalTimeVisible)
{
	if (!f->interruptible)
		return;
	f->active = true;
	f->anim = NULL;
	f->hasColor = true;
	memcpy(f->color, color, 4);
	f->colorMode = mode;
	f->timer = 0;
	f->loop = duration <= 0 ? FLASH_LOOP : FLASH_PLAY_ONCE;
	f->duration = duration > 0 ? duration : 0;
	f->interval = interval;
	f->intervalTimeVisible = intervalTimeVisible >= 0 ? intervalTimeVisible : interval / 2.0f;
}

void flashTick(TintedFlash* f, float dt)
{
	if (!f->active)
		return;
	if (f->loop == FLASH_PLAY_ONCE && flashHasElapsed(f))
		flashStop(f);
	else
		f->timer += dt;
}

bool flashCurrent(const TintedFlash* f, uint8_t color[4], uint8_t* mode)
{
	if (f->active && !f->anim && f->hasColor) {
		if (!(f->interval == 0 || fmodf(f->timer, f->interval) < f->intervalTimeVisible))
			return false;
		memcpy(color, f->color, 4);
		*mode = f->colorMode;
		return true;
	}
	if (!f->active || !f->anim || f->anim->count <= 0)
		return false;
	const FlashAnim* a = f->anim;
	int i = (int)(f->timer / a->delay);
	if (f->duration > 0)
		i = i < 0 ? 0 : i > a->count - 1 ? a->count - 1 : i;
	else
		i %= a->count;
	memcpy(color, a->colors[i], 4);
	*mode = a->mode;
	return true;
}
