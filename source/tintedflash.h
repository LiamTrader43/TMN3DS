// The game's TintedFlashFX: a timed sequence of colors laid over a character's sprite (the red hurt flash,
// the enemies' death flash and dim). Pure C with no 3DS dependencies; drawing only, so it never changes
// gameplay (though an enemy's death-flash steps follow its timing, as in the game).
#pragma once
#include <stdbool.h>
#include <stdint.h>

// TintedFlashMode: how the shader lays the color over the sprite (IndexedTintedFlashEffect, with c the
// sprite's color and f the flash color's alpha):
//   Flash:      lerp(c, min(lightness(c) + flash, 1), f)   lightness = (min + max) / 2 of c's channels
//   AlphaBlend: lerp(c, flash, f)
enum { FLASH_MODE_FLASH, FLASH_MODE_TRAIL, FLASH_MODE_ALPHA_BLEND };

// TintedFlashFX.LoopType
enum { FLASH_PLAY_ONCE, FLASH_HOLD_ON_LAST_FRAME, FLASH_LOOP };

// TintedFlashAnimation: one color per `delay` seconds.
typedef struct {
	float    delay;
	uint8_t  mode;
	int      count;
	uint8_t (*colors)[4]; // RGBA, 0-255 (XNA Color)
} FlashAnim;

// (active last: a character's tick reads only it, in the cache line its overlay animator's flags start)
typedef struct {
	const FlashAnim* anim;
	float            timer, duration;
	// A single color instead of an animation, shown `intervalTimeVisible` out of every `interval` seconds
	float            interval, intervalTimeVisible;
	uint8_t          color[4], colorMode;
	bool             hasColor;
	uint8_t          loop;
	bool             interruptible;
	bool             active;
} TintedFlash;

// TintedFlashAnimation.HURT
extern const FlashAnim gFlashHurt;
// GameSettings' enemy death flash animations, built from the settings by flashBuildSettingsAnims.
extern FlashAnim gEnemyDeathFlash, gEnemyDeathDimStart, gEnemyDeathDimLoop, gEnemyDeathDimStop;
// Survival: a player's mutation morph starting and ending (GameSettings')
extern FlashAnim gFlashMutationMorphStart, gFlashMutationMorphStop;
// HealthBlinkPlayer's pulse (the player's red blink at low health), built with them.
extern FlashAnim gPlayerHealthBlink;
// HealthBlinkBoss's pulses: standard, faster, fastest.
extern FlashAnim gBossHealthBlink[3];
// GameSettings.GameLoaded: (re)builds the animations above from gSettings.
void flashBuildSettingsAnims(void);

void flashStop(TintedFlash* f);                       // Stop (and Reset)
void flashStart(TintedFlash* f, const FlashAnim* anim, uint8_t loop);
// Start(mode, color, duration, interval, intervalTimeVisible): duration <= 0 loops; timeVisible < 0 means half.
void flashStartColor(TintedFlash* f, uint8_t mode, const uint8_t color[4], float duration, float interval,
                     float intervalTimeVisible);
void flashTick(TintedFlash* f, float dt);
static inline bool flashHasElapsed(const TintedFlash* f) { return f->timer >= f->duration; }
// GetCurrentShaderParameters: the color to lay over the sprite now; false if none.
bool flashCurrent(const TintedFlash* f, uint8_t color[4], uint8_t* mode);
