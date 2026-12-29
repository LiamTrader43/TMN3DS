#include "hud.h"

#include <3ds.h>
#include <citro2d.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "data.h"
#include "enemy.h"
#include "minigame.h"
#include "player.h"
#include "settings.h"
#include "survival.h"

#define HUD_W     480 // (the game's screen)
#define HUD_H     270
#define SCREEN_W  400
#define SCREEN_H  240
#define MAX_CTL   128 // (the HUD menu: survival's groups too)
#define MAX_GAUGE 16
#define DEPTH     0.9f
#define PLAYER_PALETTE 1 // (GamePlayerInfo.SelectedPalette's first, classic one: without HudEnv.palette)

// ---- Colors (u32 as C2D_Color32 packs them: r, g, b, a from the low byte) ----

static int cr(u32 c) { return (int)(c & 0xFF); }
static int cg(u32 c) { return (int)((c >> 8) & 0xFF); }
static int cb(u32 c) { return (int)((c >> 16) & 0xFF); }
static int ca(u32 c) { return (int)(c >> 24); }
static int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static u32 rgba(int r, int g, int b, int a)
{
	return (u32)clamp255(r) | (u32)clamp255(g) << 8 | (u32)clamp255(b) << 16 | (u32)clamp255(a) << 24;
}
static const u32 kWhite = 0xFFFFFFFF, kBlack = 0xFF000000, kTransparent = 0;

// new Color(float...): each channel rounded to its byte
static int byteOf(float v) { return clamp255((int)roundf(v * 255.0f)); }

// Color.Lerp (ParisMath: each channel's int value lerped)
static u32 colorLerp(u32 a, u32 b, float t)
{
	return (u32)byteOf(((float)cr(b) - (float)cr(a)) * t / 255.0f + (float)cr(a) / 255.0f) |
	       (u32)byteOf(((float)cg(b) - (float)cg(a)) * t / 255.0f + (float)cg(a) / 255.0f) << 8 |
	       (u32)byteOf(((float)cb(b) - (float)cb(a)) * t / 255.0f + (float)cb(a) / 255.0f) << 16 |
	       (u32)byteOf(((float)ca(b) - (float)ca(a)) * t / 255.0f + (float)ca(a) / 255.0f) << 24;
}

// Color.WithAlpha(float): the alpha as a 0-1 float (so any value from 1 up is opaque)
static u32 withAlpha(u32 c, float v) { return (c & 0x00FFFFFF) | (u32)byteOf(v < 0 ? 0 : v > 1 ? 1 : v) << 24; }

// ColorHelper.AddRGB
static u32 addRGB(u32 d, u32 s) { return rgba(cr(d) + cr(s), cg(d) + cg(s), cb(d) + cb(s), ca(d)); }

// ColorHelper.AlphaBlendPreserve
static u32 alphaBlendPreserve(u32 d, u32 s, int opacity)
{
	opacity = ca(s) * (opacity < 255 ? opacity : 255) / 255;
	if (opacity > 255)
		opacity = 255;
	return rgba(opacity * (cr(s) - cr(d)) / 255 + cr(d), opacity * (cg(s) - cg(d)) / 255 + cg(d),
	            opacity * (cb(s) - cb(d)) / 255 + cb(d), ca(d));
}

// ColorHelper.FromHSV / ToHSV (integers, as the game's)
static u32 fromHSV(int h, int s, int v, int a)
{
	h = (h + 360) % 360;
	s = clamp255(s);
	v = clamp255(v);
	a = clamp255(a);
	int n = h / 60;
	int f = (h << 8) / 60 - (n << 8);
	int p = v * (255 - s) >> 8;
	int q = v * (255 - (s * f >> 8)) >> 8;
	int t = v * (255 - (s * (255 - f) >> 8)) >> 8;
	switch (n) {
	case 0: return rgba(v, t, p, a);
	case 1: return rgba(q, v, p, a);
	case 2: return rgba(p, v, t, a);
	case 3: return rgba(p, q, v, a);
	case 4: return rgba(t, p, v, a);
	case 5: return rgba(v, p, q, a);
	default: return kBlack;
	}
}

static void toHSV(u32 c, int* h, int* s, int* v)
{
	int r = cr(c), g = cg(c), b = cb(c);
	int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
	int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
	int d = mx - mn;
	*h = 0;
	if (d > 0) {
		if (r == mx)
			*h = (360 + 60 * (g - b) / d) % 360;
		else if (g == mx)
			*h = (120 + 60 * (b - r) / d) % 360;
		else
			*h = (240 + 60 * (r - g) / d) % 360;
	}
	*s = mx > 0 ? d * 255 / mx : 0;
	*v = mx;
}

static u32 settingColor(const uint8_t c[4]) { return rgba(c[0], c[1], c[2], c[3]); }

// ---- Controls ----

typedef struct {
	bool           visible;
	float          x, y;          // Position2D
	float          renderOffsetX; // RenderOffset (MenuObjectShake)
	char           text[128];     // what a text control shows ("" for none; a challenge's is up to 82 characters)
	u32            color, outline;
	u32            shadow;        // DropShadowColor
	float          scale;
	const AnimSet* set;           // an animated control's (data)
	Animator       anim;
	int            palette;
	u32            animColor;     // Animator.AnimColor
	bool           flipped;
	float          repeatX;       // a tiled control's
	int            gauge;         // its gauge (-1: none)
} HudCtl;

// AnimatedGaugeBar
typedef struct {
	int            ctl;
	const AnimSet* set;
	Animator       part[7];
	bool           hasAnim[7];     // its animation is named (and found)
	bool           partVisible[7]; // Animator.Visible (UpdateBar hides the bar's unnamed ends)
	int            width;
	bool           bgVisible, barVisible;
	int            overrideLeft, overrideRight; // OverrideBarLeftEnabled / Right (-1: none)
	float          current, previous, target, timer, duration;
	bool           cubic;
	u32            tint;           // ForcedTintColor (white: none)
	int            barPalette;     // AnimatorBar.CurrentAnimationTextureID (the bar's parts' palette row)
} Gauge;

typedef struct {
	Menu    menu;
	HudCtl* c;
	int     count;
} CtlSet;

// MenuTextSpecialEffect
typedef struct {
	float timer, duration;
	u32   startColor, startOutline, endColor, endOutline;
	float startScale, endScale;
	int   ctl[2], ctlCount;
} TextEffect;

// ShakableMenuObject / MenuObjectShake
typedef struct {
	float timer, amplitude, halfCycle, halfCycleTimer, dir;
	float ownerX, ownerY; // OwnerInitialPosition2D
} Shake;

struct Hud {
	HudEnv env;
	CtlSet hud, reminder, grab;
	HudCtl ctls[MAX_CTL + 16];
	Gauge  gauges[MAX_GAUGE];
	int    gaugeCount;
	const GameFont* fonts[3]; // NutshellNewsOutline (popups), AverageJoe (buttons), BigAppleOutline
	// A, A pressed, X, X pressed, START; (the co-op overlays) L, the reviver's button, the reviver's gauge's background
	// and bar; (the radical mode popup's taunt) R, R pressed
	struct { C3D_Tex tex; int w, h; bool ok; } glyphs[10];
	float  flashA, flashX, flashTaunt;
	// (the How To Play's) a downed player's revive bubble (HUD/Revive's Revivebubble), from its start each time it shows
	const AnimSet* reviveSet;
	Animator       revive;
	bool           reviveShown;
	// The panel's controls
	int panel, group, characterPanel, score, lives, livesIcon, livesLost, characterName, hp, hpLow, mutationHP,
	    mutationHPLow, special[3], specialCount, specialInfinite, comboPoints, comboValue, comboText, radicalPrompt,
	    gameOver, pressToJoin, continuePanel, livesInfinite, livesInfiniteOutline, arrowLeft, arrowsPalette,
	    paletteSquare, continueValue, continueYesArrow, continueNoArrow;
	int   panelState; // 0 waiting for the player, 1 its hero being picked, 3 picked (waiting for it to spawn), 4 ready,
	                  // 5 game over, 6 continue (a co-op arcade game's: hudPanelContinue)
	bool  panelGone;  // (its player's left the game: hudPanelLeave)
	bool  skipStatAnimations; // (RequestSkipStatUpdateAnimations: done at the panel's next tick)
	// CharacterLifeBar (the player's; the mutation's isn't shown)
	bool  lifeBarVisible, lifeBarWasVisible, lifeBarWasPrimary, transitionActive, transitionOpening;
	float transitionTimer, lowHPPulseTimer, currentMaxHP, trueMaxHP;
	// The panel's animations and shakes
	TextEffect comboGain, comboLoss, ninjaPowerGain;
	int   comboLastCount, ninjaPowerLastCount;
	float blinkAccumulatedTime;
	Shake panelShake, comboLossShake, ninjaPowerWarningShake;
	int   lastNotEnoughNinjaPower;
	// Lives lost
	bool  livesLostActive;
	float livesLostOldValueTimer, livesLostNewValueTimer, livesLostSpeed, livesLostColorChangeDuration;
	u32   livesLostInitialText, livesLostInitialOutline, livesLostTargetText, livesLostTargetOutline;
	int   lastLives;
	// The boss bars
	struct {
		int          name, background, tip, back, gauge;
		bool         hasText;
		char         text[32];
		float        shakeTimer, flashTimer;
		bool         shakeDirection;
		const Enemy* boss;
		float        sentRatio;
		int          rank2, rank3, rank, rankWidth; // (survival's: the rank stars, Enemy.Rank, their width)
	} boss[2];
	// The balloon minigame's title and count down (BalloonMiniGameTitle: only loaded on a stage with the minigame)
	int   balloonTitle, balloonCountDown;
	bool  balloonLevel;
	// Story mode's popups: a challenge's update (ChallengeUpdateGroup) and a power level up (PowerLevelUpStripe),
	// each with its queue
	int   chGroup, chTitle, chBadge, chText;
	float chTimer, chAnimTimer;
	bool  inPausedState; // (MainHUD's Paused state entered: hudPausedTick's, cleared as the game goes on)
	bool  reminderShown; // (_challengeLevelStartReminderShown)
	struct { bool completed; char text[96]; } chQueue[6];
	int   chQueued;
	int   plStripe, plTitle, plDetails, plDesc, plPlayer;
	float plTimer, plAnimTimer;
	struct { char character[24]; int palette; char desc[64], details[96]; } plQueue[12];
	int   plQueued;
	// Over the player
	const AnimSet* spawnIDSet;
	const AnimSet* oneUpSet;
	Animator       oneUp;
	const AnimSet* buttonMashSet; // (Player._buttonMashAnim: HUD\ButtonMash, replayed on each of its Plays)
	Animator       buttonMash;
	uint8_t        buttonMashSerial;
	// Survival (HudEnv.survival: MainHUD's survival part); its groups (left out of the HUD elsewhere)
	int   svGroup, svPerkStripe, svCollapse;
	int   svShards, svShardsLeft, svShardsIcon, svShardsGauge, svShardsCount, svPerkGroup, svPerkGauge, svPerkIcon;
	int   svGo, svAwesome, svDimension, svCrystal, svLevel, svVoteTimer;
	int   svModGroup, svModName, svModBG, svModBGLeft, svModBGRight, svModWarnLeft, svModWarnRight;
	int   svReturnHome, svReturnHomeText, svTravelDeeper, svTravelDeeperText;
	int   svPerkTitle, svPerkDesc, svPerkDetails, svCollapseHole, svCollapseOverlay;
	float svShardsLeftX0;          // (SurvivalShardsLeftSide's InitialPosition.X)
	struct { float timer, duration; int dir; bool fadeWas, shownWas; } svTitle[3]; // the dimension's, crystal's, level's
	float svDimensionTimer, svDimensionY0, svPerkTitleY0, svPerkDescY0, svPerkDetailsY0, svPerkStripeY0;
	int   svModShown, svPerkIconPerk;
	bool  svPerkWasVisible, svCrystalWasAcquired, svCollapseWas, svPerkPopupWas;
	// (the vote timer: a co-op vote's seconds left, a pulse of its scale at each new one (MenuTextSpecialEffect: a
	// MenuTitleHeader's scale only))
	bool  svVoteWas;
	int   svVoteLast;
	float svVoteFxTimer, svVoteFxStartScale;
	float svPerkRatio;
	char  svPerkDetailsText[192];
	const AnimSet* svCrystalSet;    // the reward shards' (HUD/SurvivalRewards/Crystal)
	Animator       svShard[SURVIVAL_REWARD_SHARDS];
	struct { C3D_Tex tex; int w, h; bool ok; } svWindow; // Menu/Window/WindowNinePatch (the portals' labels)
	char* svStrings;               // menu/SurvivalStrings.txt (id, text lines)
	bool           ok;
};

static int gSvStrCount; // (survival's strings: hudSurvivalStart's)

static int find(const Hud* h, const char* name, int parent)
{
	int i = menuFind(&h->hud.menu, name, parent);
	return i;
}

static const MenuControlData* data(const CtlSet* s, int i) { return &s->menu.controls[i]; }
static const MenuControlExt* ext(const CtlSet* s, int i) { return s->menu.ext ? &s->menu.ext[i] : NULL; }

static const GameFont* fontOf(const Hud* h, const CtlSet* s, int i) { return h->env.font(data(s, i)->font); }

static void setAnim(HudCtl* c, const char* name)
{
	if (!c->set)
		return;
	int a = animFind(c->set, name);
	if (a >= 0)
		animatorSetAnim(&c->anim, a);
}

// The control's animation set, as its path names it.
static void loadAnim(Hud* h, HudCtl* c, const char* path, const char* startAnim, int palette)
{
	c->set = path[0] ? h->env.dataSet(path) : NULL;
	c->palette = palette;
	if (c->set) {
		animatorInit(&c->anim, c->set);
		if (startAnim && startAnim[0])
			setAnim(c, startAnim);
		h->env.preload(c->set, palette); // (preloaded with the level)
	}
}

static void gaugeUpdateBar(Gauge* g);

static void gaugeInit(Hud* h, CtlSet* s, int i)
{
	if (h->gaugeCount >= MAX_GAUGE)
		return;
	const MenuControlExt* e = ext(s, i);
	Gauge* g = &h->gauges[h->gaugeCount];
	memset(g, 0, sizeof(*g));
	g->ctl = i;
	g->set = e && e->animPath[0] ? h->env.dataSet(e->animPath) : NULL;
	g->width = e ? e->width : 100;
	g->overrideLeft = g->overrideRight = -1;
	g->current = g->previous = g->target = 1;
	g->cubic = true;
	g->tint = kWhite;
	if (g->set) {
		h->env.preload(g->set, e->palette);
		for (int k = 0; k < 7; k++) {
			animatorInit(&g->part[k], g->set);
			int a = e->gaugeAnims[k][0] ? animFind(g->set, e->gaugeAnims[k]) : -1;
			g->hasAnim[k] = a >= 0;
			if (a >= 0)
				animatorSetAnim(&g->part[k], a);
			g->partVisible[k] = true;
		}
	}
	s->c[i].gauge = h->gaugeCount++;
}

static void initControls(Hud* h, CtlSet* s, HudCtl* c)
{
	s->c = c;
	s->count = s->menu.count;
	for (int i = 0; i < s->count; i++) {
		const MenuControlData* d = data(s, i);
		const MenuControlExt* e = ext(s, i);
		HudCtl* t = &c[i];
		memset(t, 0, sizeof(*t));
		t->gauge = -1;
		t->scale = d->scale > 0 ? d->scale : 1;
		if (s == &h->hud && !h->balloonLevel && h->balloonTitle >= 0 &&
		    (i == h->balloonTitle || menuIsInside(&s->menu, i, h->balloonTitle)))
			continue; // (no minigame: its sheets not loaded)
		if (s == &h->hud && !h->env.survival) { // (not survival: its HUD's sheets not loaded)
			const int groups[3] = { h->svGroup, h->svPerkStripe, h->svCollapse };
			bool in = false;
			for (int k = 0; k < 3 && !in; k++)
				in = groups[k] >= 0 && (i == groups[k] || menuIsInside(&s->menu, i, groups[k]));
			if (in)
				continue;
		}
		if (!strcmp(d->type, "AnimatedGaugeBar"))
			gaugeInit(h, s, i);
		else if (e && e->animPath[0])
			loadAnim(h, t, e->animPath, e->startAnim, e->palette);
	}
}

// GameMenu.Reset: every control where and as the menu has it.
static void resetControls(Hud* h, CtlSet* s)
{
	for (int i = 0; i < s->count; i++) {
		const MenuControlData* d = data(s, i);
		const MenuControlExt* e = ext(s, i);
		HudCtl* t = &s->c[i];
		t->visible = d->visible != 0;
		t->x = d->x;
		t->y = d->y;
		t->renderOffsetX = 0;
		t->scale = d->scale > 0 ? d->scale : 1;
		t->color = menuColor(d->textColor);
		t->outline = menuColor(d->outlineColor);
		t->shadow = menuColor(d->dropShadowColor);
		snprintf(t->text, sizeof(t->text), "%s", d->overrideString[0] ? d->overrideString : d->text);
		t->animColor = e ? menuColor(e->startAnimColor) : kWhite;
		t->flipped = e && (e->flags & MENU_FLIPPED);
		t->repeatX = e ? e->repeat[0] : 1;
		if (t->set && e) {
			animatorReset(&t->anim);
			if (e->startAnim[0])
				setAnim(t, e->startAnim);
		}
		if (t->gauge >= 0 && e) {
			// AnimatedGaugeBar.Reset
			Gauge* g = &h->gauges[t->gauge];
			for (int k = 0; k < 7; k++)
				animatorReset(&g->part[k]);
			g->bgVisible = (e->flags & MENU_BG_START_VISIBLE) != 0;
			g->barVisible = (e->flags & MENU_BAR_START_VISIBLE) != 0;
			g->overrideLeft = g->overrideRight = -1;
			g->timer = g->duration = 0;
			gaugeUpdateBar(g);
		}
	}
}

// MenuObject.Position's setter: the control and everything in it move.
static void moveControl(CtlSet* s, int i, float dx, float dy)
{
	if (i < 0)
		return;
	s->c[i].x += dx;
	s->c[i].y += dy;
	for (int k = i + 1; k < s->count; k++)
		if (menuIsInside(&s->menu, k, i)) {
			s->c[k].x += dx;
			s->c[k].y += dy;
		}
}

static void placeControl(CtlSet* s, int i, float x, float y)
{
	if (i >= 0)
		moveControl(s, i, x - s->c[i].x, y - s->c[i].y);
}

// GamePlayerInfo.SelectedPalette: the player's character panel's row (UpdateCharacterSelection)
static int panelPalette(const Hud* h, const Player* pl)
{
	int row = h->env.palette && pl ? h->env.palette(pl) : PLAYER_PALETTE;
	return row > 0 ? row : PLAYER_PALETTE;
}

static void setVisible(Hud* h, int i, bool v)
{
	if (i >= 0)
		h->hud.c[i].visible = v;
}

// ---- Gauges (AnimatedGaugeBar) ----

static void gaugeUpdateBar(Gauge* g)
{
	g->partVisible[GAUGE_BAR_LEFT] = g->hasAnim[GAUGE_BAR_LEFT];
	g->partVisible[GAUGE_BAR] = g->hasAnim[GAUGE_BAR];
	g->partVisible[GAUGE_BAR_RIGHT] = g->hasAnim[GAUGE_BAR_RIGHT];
	g->partVisible[GAUGE_BAR_TIP] = g->hasAnim[GAUGE_BAR_TIP];
	if (!g->hasAnim[GAUGE_BAR])
		g->partVisible[GAUGE_BAR_LEFT] = g->partVisible[GAUGE_BAR_RIGHT] = false;
}

static void gaugeSetRatio(Gauge* g, float ratio, float animate)
{
	if (animate == 0) {
		g->target = g->current = g->previous = ratio;
	} else if (g->target != ratio) {
		g->cubic = true;
		g->timer = 0;
		g->duration = animate;
		g->previous = g->current;
		g->target = ratio;
	}
}

static void gaugeTick(Gauge* g, float dt)
{
	static const int ticked[] = { GAUGE_BG_LEFT, GAUGE_BG_MIDDLE, GAUGE_BG_RIGHT, GAUGE_BAR, GAUGE_BAR_TIP };
	for (unsigned k = 0; k < sizeof(ticked) / sizeof(ticked[0]); k++)
		if (g->set)
			animatorTick(&g->part[ticked[k]], dt);
	if (!(g->duration > 0))
		return;
	g->timer += dt;
	float p = g->timer / g->duration;
	p = p < 0 ? 0 : p > 1 ? 1 : p;
	if (p >= 1) {
		g->previous = g->current = g->target;
		return;
	}
	if (g->cubic)
		p = p * p * p;
	g->current = (g->target - g->previous) * p + g->previous;
}

static int frameW(const Gauge* g, int k) { return g->set->frames[animatorFrame(&g->part[k])].rectW; }

static void gaugeDrawPart(const Hud* h, const Gauge* g, int k, float x, float y, float clip)
{
	const AnimSet* sheet = h->env.sheetSet(g->set, k >= GAUGE_BAR_LEFT ? g->barPalette : 0);
	if (sheet)
		animDrawFrameColored(sheet, 0, animatorFrame(&g->part[k]), floorf(x), floorf(y), DEPTH, false, clip, g->tint);
}

// A part's unclipped copies along a row, drawn together (animDrawFrameRow: the draws gaugeDrawPart makes for each)
// when it's full or done
typedef struct {
	float xs[32];
	int   n;
} GaugeRow;

static void gaugeRowFlush(const Hud* h, const Gauge* g, int k, GaugeRow* r, float y)
{
	if (!r->n)
		return;
	const AnimSet* sheet = h->env.sheetSet(g->set, k >= GAUGE_BAR_LEFT ? g->barPalette : 0);
	if (sheet)
		animDrawFrameRow(sheet, 0, animatorFrame(&g->part[k]), r->xs, r->n, floorf(y), DEPTH, g->tint);
	r->n = 0;
}

static void gaugeRowAdd(const Hud* h, const Gauge* g, int k, GaugeRow* r, float x, float y)
{
	r->xs[r->n++] = floorf(x);
	if (r->n == 32)
		gaugeRowFlush(h, g, k, r, y);
}

// AnimatedGaugeBar.RenderInner at (x, y): its background (the middle repeated over the width), then the bar up to
// its ratio (its middle repeated, the last one cut), then its tip.
static void gaugeDraw(const Hud* h, const Gauge* g, const CtlSet* s, float x, float y)
{
	const MenuControlExt* e = ext(s, g->ctl);
	if (!g->set || !e)
		return;
	bool bgLeft = (e->flags & MENU_BG_LEFT) != 0, bgRight = (e->flags & MENU_BG_RIGHT) != 0;
	bool barLeft = g->overrideLeft >= 0 ? g->overrideLeft != 0 : (e->flags & MENU_BAR_LEFT) != 0;
	bool barRight = g->overrideRight >= 0 ? g->overrideRight != 0 : (e->flags & MENU_BAR_RIGHT) != 0;
	// UpdatePositions
	int num = bgLeft ? frameW(g, GAUGE_BG_LEFT) : 0, num2 = bgRight ? frameW(g, GAUGE_BG_RIGHT) : 0;
	int widthBgMiddle = (g->width <= 0 ? frameW(g, GAUGE_BG_MIDDLE) : g->width) - (num + num2);
	int num4 = barLeft ? frameW(g, GAUGE_BAR_LEFT) : 0, num5w = barRight ? frameW(g, GAUGE_BAR_RIGHT) : 0;
	int widthBarMiddle = (g->width <= 0 ? frameW(g, GAUGE_BAR) : g->width) - (num4 + num5w);
	int barMaxWidth = (g->width <= 0 ? frameW(g, GAUGE_BAR) : g->width) - e->barOffsetWidth * 2;
	float bgMiddleX = x + (float)num, bgRightX = x + (float)(num + widthBgMiddle);
	float barX = x + (float)num4, barRightX = x + (float)(num4 + widthBarMiddle);
	if (g->bgVisible) {
		if (bgLeft && g->hasAnim[GAUGE_BG_LEFT])
			gaugeDrawPart(h, g, GAUGE_BG_LEFT, x, y, -1);
		if (g->hasAnim[GAUGE_BG_MIDDLE]) {
			if (g->width > 0) {
				int w = frameW(g, GAUGE_BG_MIDDLE);
				if (w > 0) {
					int n = widthBgMiddle;
					GaugeRow row = { .n = 0 };
					for (; n > w; n -= w)
						gaugeRowAdd(h, g, GAUGE_BG_MIDDLE, &row, bgMiddleX + (float)(widthBgMiddle - n), y);
					gaugeRowFlush(h, g, GAUGE_BG_MIDDLE, &row, y);
					gaugeDrawPart(h, g, GAUGE_BG_MIDDLE, bgMiddleX + (float)(widthBgMiddle - n), y, (float)n);
				}
			} else {
				gaugeDrawPart(h, g, GAUGE_BG_MIDDLE, bgMiddleX, y, -1);
			}
		}
		if (bgRight && g->hasAnim[GAUGE_BG_RIGHT])
			gaugeDrawPart(h, g, GAUGE_BG_RIGHT, bgRightX, y, -1);
	}
	if (!g->barVisible)
		return;
	float full = (float)barMaxWidth * g->current, drawn = 0;
	bool hasLeft = barLeft && g->hasAnim[GAUGE_BAR_LEFT], hasRight = barRight && g->hasAnim[GAUGE_BAR_RIGHT];
	float startX = hasLeft ? x : barX;
	float rightW = hasRight ? (float)frameW(g, GAUGE_BAR_RIGHT) : 0;
	if (hasLeft) {
		gaugeDrawPart(h, g, GAUGE_BAR_LEFT, x, y, -1);
		drawn += (float)frameW(g, GAUGE_BAR_LEFT);
	}
	if (drawn > full)
		return;
	if (g->partVisible[GAUGE_BAR]) {
		int w = frameW(g, GAUGE_BAR);
		if (w > 0) {
			GaugeRow row = { .n = 0 };
			while (drawn + (float)w < full) {
				gaugeRowAdd(h, g, GAUGE_BAR, &row, startX + drawn, y);
				drawn += (float)w;
				if (drawn >= (float)barMaxWidth - rightW)
					break;
			}
			gaugeRowFlush(h, g, GAUGE_BAR, &row, y);
			if (drawn < (float)barMaxWidth - rightW) {
				gaugeDrawPart(h, g, GAUGE_BAR, startX + drawn, y, (float)(int)(full - drawn));
				return;
			}
			if (g->current > 0 && g->hasAnim[GAUGE_BAR_TIP])
				gaugeDrawPart(h, g, GAUGE_BAR_TIP, barX + (float)(widthBarMiddle - 1), y, -1);
		}
	}
	if (hasRight) {
		float rest = full - drawn;
		if (rest > 0)
			gaugeDrawPart(h, g, GAUGE_BAR_RIGHT, barRightX, y, (float)(int)rest);
	}
}

// ---- Text effects and shakes ----

static void effectApply(Hud* h, TextEffect* fx)
{
	float progress = fx->duration > 0 ? fx->timer / fx->duration : 1;
	progress = progress < 0 ? 0 : progress > 1 ? 1 : progress;
	u32 color = colorLerp(fx->startColor, fx->endColor, progress);
	u32 outline = colorLerp(fx->startOutline, fx->endOutline, progress);
	float sp = progress / 0.8f; // (ScaleProgress: its bias)
	sp = sp < 0 ? 0 : sp > 1 ? 1 : sp;
	float scale = fx->startScale + (fx->endScale - fx->startScale) * (sinf(sp * 1.5707964f - 1.5707964f) + 1); // (Sine.EaseIn)
	for (int k = 0; k < fx->ctlCount; k++) {
		if (fx->ctl[k] < 0)
			continue;
		HudCtl* c = &h->hud.c[fx->ctl[k]];
		c->color = color;
		c->outline = outline;
		c->scale = scale;
	}
}

static void effectStart(Hud* h, TextEffect* fx, float duration, u32 startColor, u32 startOutline, float startScale,
                        u32 endColor, u32 endOutline, float endScale)
{
	(void)h;
	fx->timer = 0;
	fx->duration = duration;
	fx->startColor = startColor;
	fx->startOutline = startOutline;
	fx->endColor = endColor;
	fx->endOutline = endOutline;
	fx->startScale = startScale;
	fx->endScale = endScale;
}

static bool effectFinished(const TextEffect* fx) { return fx->timer >= fx->duration; }

static void effectStop(Hud* h, TextEffect* fx)
{
	fx->timer = fx->duration = 0;
	effectApply(h, fx);
}

static void effectTick(Hud* h, TextEffect* fx, float dt)
{
	if (!effectFinished(fx)) {
		fx->timer += dt;
		effectApply(h, fx);
	}
}

static void shakeStart(Shake* k, float duration, float frequency, float amplitude)
{
	k->timer = duration;
	k->amplitude = amplitude;
	k->halfCycle = frequency > 0 ? 1.0f / frequency * 0.5f : 0;
	k->halfCycleTimer = 0;
	k->dir = 1;
}

// ShakableMenuObject.Offset
static float shakeOffsetX(const Shake* k) { return rintf(k->ownerX + k->amplitude * k->dir); }
static float shakeOffsetY(const Shake* k) { return rintf(k->ownerY); }

// ShakableMenuObject.Tick: the control at its offset while shaking, back home when done.
static void shakeTickMove(Shake* k, CtlSet* s, int ctl, float dt)
{
	if (!(k->timer > 0))
		return;
	k->timer -= dt;
	if (k->timer > 0) {
		placeControl(s, ctl, shakeOffsetX(k), shakeOffsetY(k));
		k->halfCycleTimer += dt;
		if (k->halfCycleTimer >= k->halfCycle) {
			k->dir = -k->dir;
			k->halfCycleTimer -= k->halfCycle;
		}
	} else {
		k->timer = 0;
		placeControl(s, ctl, k->ownerX, k->ownerY);
	}
}

// MenuObjectShake.Tick: the control's render offset.
static void shakeTickOffset(Shake* k, HudCtl* c, float dt)
{
	if (!(k->timer > 0))
		return;
	k->timer -= dt;
	if (k->timer > 0) {
		c->renderOffsetX = k->amplitude * k->dir;
		k->halfCycleTimer += dt;
		if (k->halfCycleTimer >= k->halfCycle) {
			k->dir = -k->dir;
			k->halfCycleTimer -= k->halfCycle;
		}
	} else {
		k->timer = 0;
		c->renderOffsetX = 0;
	}
}

// ---- Creating ----

static void loadGlyph(Hud* h, int i, const char* name)
{
	char path[64];
	snprintf(path, sizeof(path), "menu/%s.btn", name);
	size_t size;
	uint16_t* wh = dataReadFile(path, &size);
	snprintf(path, sizeof(path), "menu/%s.t3x", name);
	if (wh && size >= 4 && dataLoadTexture(path, &h->glyphs[i].tex)) {
		h->glyphs[i].w = wh[0];
		h->glyphs[i].h = wh[1];
		h->glyphs[i].ok = true;
	}
	free(wh);
}

Hud* hudCreate(const HudEnv* env)
{
	Hud* h = calloc(1, sizeof(Hud));
	if (!h)
		return NULL;
	h->env = *env;
	if (!menuLoad(&h->hud.menu, "HUD") || h->hud.menu.count > MAX_CTL || !h->hud.menu.ext) {
		hudDestroy(h);
		return NULL;
	}
	menuLoad(&h->reminder.menu, "SpecialAttackReminder");
	menuLoad(&h->grab.menu, "GrabReaction");
	loadGlyph(h, 0, "ButtonA");
	loadGlyph(h, 1, "ButtonA_Selected");
	loadGlyph(h, 2, "ButtonX");
	loadGlyph(h, 3, "ButtonX_Selected");
	loadGlyph(h, 4, "ButtonStart3DS");
	if (env->story) {
		loadGlyph(h, 8, "ButtonRB");
		loadGlyph(h, 9, "ButtonRB_Selected");
	}
	return h;
}

void hudDestroy(Hud* h)
{
	if (!h)
		return;
	menuFree(&h->hud.menu);
	menuFree(&h->reminder.menu);
	menuFree(&h->grab.menu);
	for (int i = 0; i < (int)(sizeof(h->glyphs) / sizeof(h->glyphs[0])); i++)
		if (h->glyphs[i].ok)
			C3D_TexDelete(&h->glyphs[i].tex);
	if (h->svWindow.ok)
		C3D_TexDelete(&h->svWindow.tex);
	if (h->svStrings) {
		free(h->svStrings);
		gSvStrCount = 0;
	}
	free(h);
}

static Gauge* gaugeOf(Hud* h, int ctl) { return ctl >= 0 && h->hud.c[ctl].gauge >= 0 ? &h->gauges[h->hud.c[ctl].gauge] : NULL; }

// CharacterLifeBar.UpdateLifeBar (the player's bar)
static void updateLifeBar(Hud* h, Player* pl, bool updateVisibility, bool updateSize)
{
	Gauge* bar = gaugeOf(h, h->hp);
	Gauge* low = gaugeOf(h, h->hpLow);
	if (!bar || !low)
		return;
	if (updateVisibility)
		h->lifeBarVisible = true; // (the primary bar: no mutations)
	if (!h->lifeBarVisible) {
		setVisible(h, h->hp, false);
		setVisible(h, h->hpLow, false);
	} else {
		int hp = pl->c.hp, maxHP = pl->c.maxHP;
		if (updateSize || h->currentMaxHP != (float)maxHP) {
			h->currentMaxHP = (float)maxHP;
			bar->width = (int)(62.0f * (h->currentMaxHP / h->trueMaxHP));
			bar->width -= (bar->width - 8) % 3;
			low->width = bar->width;
		}
		float ratio = (float)hp / (float)(maxHP > 1 ? maxHP : 1);
		if (ratio <= gSettings.playerHealthBlinkHPRatio) {
			setVisible(h, h->hpLow, true);
			low->overrideLeft = low->overrideRight = ratio == 0 ? 0 : -1;
			setVisible(h, h->hp, false);
		} else {
			setVisible(h, h->hp, true);
			setVisible(h, h->hpLow, false);
		}
		gaugeSetRatio(bar, ratio, 0);
		gaugeSetRatio(low, ratio, 0);
	}
	bool primary = true;
	if ((!h->lifeBarWasVisible && h->lifeBarVisible) || (h->lifeBarWasVisible && h->lifeBarWasPrimary != primary)) {
		h->transitionActive = true;
		h->transitionOpening = h->lifeBarVisible && primary;
		h->transitionTimer = 0;
	}
	h->lifeBarWasVisible = h->lifeBarVisible;
	h->lifeBarWasPrimary = primary;
}

// CharacterSelectionPanel.GetComboColor
static u32 comboColor(int count)
{
	int hh, s, v;
	toHSV(settingColor(gSettings.comboColorBase), &hh, &s, &v);
	return fromHSV(hh + count * gSettings.comboColorHueStep, (int)((float)v * 0.8f), v, 255);
}

static u32 ninjaPowerCountColor(int value)
{
	switch (value) {
	case 0: return settingColor(gSettings.ninjaPowerColorStack0);
	case 1: return settingColor(gSettings.ninjaPowerColorStack1);
	case 2: return settingColor(gSettings.ninjaPowerColorStack2);
	case 3: return settingColor(gSettings.ninjaPowerColorStack3);
	default: return kWhite;
	}
}

static void lowerCopy(char* out, size_t size, const char* s)
{
	size_t i = 0;
	for (; s[i] && i + 1 < size; i++)
		out[i] = (char)(s[i] >= 'A' && s[i] <= 'Z' ? s[i] - 'A' + 'a' : s[i]);
	out[i] = 0;
}

// The boss bars hidden and freed (MainHUD.Init/Reset)
static void hideBossBars(Hud* h)
{
	for (int b = 0; b < 2; b++) {
		h->boss[b].hasText = false;
		h->boss[b].text[0] = 0;
		setVisible(h, h->boss[b].name, false);
		h->boss[b].shakeTimer = h->boss[b].flashTimer = 0;
		h->boss[b].shakeDirection = false;
		h->boss[b].boss = NULL;
	}
}

void hudStart(Hud* h, Scene* s, Player* pl)
{
	if (!h)
		return;
	// (the sets were freed with the last level's: loaded again)
	memset(h->ctls, 0, sizeof(h->ctls));
	h->gaugeCount = 0;
	h->balloonTitle = menuFind(&h->hud.menu, "BalloonMiniGameTitle", -1);
	h->balloonCountDown = menuFind(&h->hud.menu, "BalloonMiniGameCountdown", h->balloonTitle);
	h->balloonLevel = false;
	h->chGroup = menuFind(&h->hud.menu, "ChallengeUpdateGroup", -1);
	h->chTitle = menuFind(&h->hud.menu, "ChallengeUpdateTitle", h->chGroup);
	h->chBadge = menuFind(&h->hud.menu, "ChallengeUpdateBadge", h->chGroup);
	h->chText = menuFind(&h->hud.menu, "ChallengeUpdateText", h->chGroup);
		h->chTimer = h->chAnimTimer = 0;
	h->chQueued = 0;
	h->reminderShown = false;
	h->plStripe = menuFind(&h->hud.menu, "PowerLevelUpStripe", -1);
	h->plTitle = menuFind(&h->hud.menu, "PowerLevelUpTitle", h->plStripe);
	h->plDetails = menuFind(&h->hud.menu, "PowerLevelUpDetails", h->plStripe);
	h->plDesc = menuFind(&h->hud.menu, "PowerLevelUpDesc", h->plStripe);
	h->plPlayer = menuFind(&h->hud.menu, "PowerLevelPlayer", h->plStripe);
	h->plTimer = h->plAnimTimer = 0;
	h->plQueued = 0;
	for (int i = 0; s && i < s->objectCount; i++)
		h->balloonLevel |= balloonCoordinatorIs(s->objects[i]);
	h->svGroup = menuFind(&h->hud.menu, "SurvivalGroup", -1);
	h->svPerkStripe = menuFind(&h->hud.menu, "SurvivalPerkStripe", -1);
	h->svCollapse = menuFind(&h->hud.menu, "SurvivalPortalCollapseGroup", -1);
	initControls(h, &h->hud, h->ctls);
	initControls(h, &h->reminder, h->ctls + MAX_CTL);
	initControls(h, &h->grab, h->ctls + MAX_CTL + 8);
	resetControls(h, &h->hud);
	resetControls(h, &h->reminder);
	resetControls(h, &h->grab);
	h->fonts[0] = h->env.font("NutshellNewsOutline");
	h->fonts[1] = h->env.font("AverageJoe");
	h->fonts[2] = h->env.font("BigAppleOutline");
	h->spawnIDSet = h->env.dataSet("anim/HUD/PlayerSpawnID/PlayerSpawnID.anm");
	h->oneUpSet = h->env.dataSet("anim/HUD/OneUp/OneUp.anm");
	if (h->spawnIDSet)
		h->env.preload(h->spawnIDSet, 0);
	if (h->oneUpSet) {
		h->env.preload(h->oneUpSet, 0);
		animatorInit(&h->oneUp, h->oneUpSet);
	}
	h->buttonMashSet = h->env.dataSet("anim/HUD/ButtonMash/ButtonMash.anm");
	if (h->buttonMashSet) {
		h->env.preload(h->buttonMashSet, 0);
		animatorInit(&h->buttonMash, h->buttonMashSet);
	}
	// The panel's controls
	h->panel = find(h, "Panel0", -1);
	h->group = find(h, "CharacterSelectGroup", h->panel);
	h->pressToJoin = find(h, "PressToJoin", h->panel);
	h->gameOver = find(h, "GameOver", h->panel);
	h->continuePanel = find(h, "Continue", h->panel);
	h->continueValue = find(h, "RemainingTextValue", h->continuePanel);
	h->continueYesArrow = find(h, "ContinueYesArrow", h->continuePanel);
	h->continueNoArrow = find(h, "ContinueNoArrow", h->continuePanel);
	h->characterPanel = find(h, "CharacterPanel", h->panel);
	h->score = find(h, "Score", h->panel);
	h->lives = find(h, "Lives", h->panel);
	h->livesIcon = find(h, "LivesIcon", h->panel);
	h->livesLost = find(h, "LivesLost", h->panel);
	h->livesInfinite = find(h, "LivesInfinite", h->panel);
	h->livesInfiniteOutline = find(h, "LivesInfiniteOutline", h->panel);
	h->characterName = find(h, "CharacterName", h->panel);
	h->arrowLeft = find(h, "ArrowLeft", h->panel);
	h->arrowsPalette = find(h, "ArrowsPalette", h->panel);
	h->paletteSquare = find(h, "PaletteSquare", h->panel);
	h->hp = find(h, "HP", h->panel);
	h->hpLow = find(h, "HPLow", h->panel);
	h->mutationHP = find(h, "MutationHP", h->panel);
	h->mutationHPLow = find(h, "MutationHPLow", h->panel);
	h->special[0] = find(h, "SpecialBar1", h->panel);
	h->special[1] = find(h, "SpecialBar2", h->panel);
	h->special[2] = find(h, "SpecialBar3", h->panel);
	h->specialCount = find(h, "SpecialBarCount", h->panel);
	h->specialInfinite = find(h, "SpecialInfinite", h->panel);
	h->comboPoints = find(h, "ComboPoints", h->panel);
	h->comboValue = find(h, "ComboPointsValue", h->panel);
	h->comboText = find(h, "ComboPointsText", h->panel);
	h->radicalPrompt = find(h, "RadicalPrompt", h->panel);
	// CharacterSelectionPanel's constructor and Reset (the game's mode)
	setVisible(h, h->group, false);
	if (h->specialCount >= 0)
		h->hud.c[h->specialCount].color = ninjaPowerCountColor(0);
	setVisible(h, h->livesInfiniteOutline, false); // (no free play)
	setVisible(h, h->livesInfinite, false);
	setVisible(h, h->panel, false);
	setVisible(h, h->gameOver, false);
	setVisible(h, h->continuePanel, false);
	for (int k = 0; k < 3; k++)
		setVisible(h, h->special[k], false);
	setVisible(h, h->specialCount, false);
	setVisible(h, h->specialInfinite, false);
	setVisible(h, h->hp, false);
	setVisible(h, h->hpLow, false);
	setVisible(h, h->mutationHP, false);
	setVisible(h, h->mutationHPLow, false);
	setVisible(h, h->score, false);
	setVisible(h, h->comboPoints, false);
	setVisible(h, h->radicalPrompt, false);
	h->lifeBarVisible = h->lifeBarWasVisible = h->lifeBarWasPrimary = false;
	h->transitionActive = h->transitionOpening = false;
	h->transitionTimer = h->lowHPPulseTimer = 0;
	h->trueMaxHP = (float)(gSettings.lifeBarTrueMaxHP > 0 ? gSettings.lifeBarTrueMaxHP : 16);
	h->currentMaxHP = 16;
	memset(&h->panelShake, 0, sizeof(h->panelShake));
	memset(&h->comboLossShake, 0, sizeof(h->comboLossShake));
	memset(&h->ninjaPowerWarningShake, 0, sizeof(h->ninjaPowerWarningShake));
	memset(&h->comboGain, 0, sizeof(h->comboGain));
	memset(&h->comboLoss, 0, sizeof(h->comboLoss));
	memset(&h->ninjaPowerGain, 0, sizeof(h->ninjaPowerGain));
	h->comboGain.ctl[0] = h->comboLoss.ctl[0] = h->comboValue;
	h->comboGain.ctl[1] = h->comboLoss.ctl[1] = h->comboText;
	h->comboGain.ctlCount = h->comboLoss.ctlCount = 2;
	h->ninjaPowerGain.ctl[0] = h->specialCount;
	h->ninjaPowerGain.ctlCount = 1;
	if (h->panel >= 0) {
		h->panelShake.ownerX = rintf(h->hud.c[h->panel].x);
		h->panelShake.ownerY = rintf(h->hud.c[h->panel].y);
	}
	if (h->comboPoints >= 0) {
		h->comboLossShake.ownerX = rintf(h->hud.c[h->comboPoints].x);
		h->comboLossShake.ownerY = rintf(h->hud.c[h->comboPoints].y);
	}
	h->comboLastCount = h->ninjaPowerLastCount = 0;
	h->blinkAccumulatedTime = 0;
	h->livesLostActive = false;
	h->lastNotEnoughNinjaPower = pl ? pl->notEnoughNinjaPowerCount : 0;
	h->panelState = 0;
	h->skipStatAnimations = false;
	// The boss bars (MainHUD.Init/Reset: hidden)
	// (MainHUD.CurrentBossGauges: survival's own, with their rank stars)
	const char* pre = h->env.survival ? "Survival" : "";
	for (int b = 0; b < 2; b++) {
		char name[48];
		snprintf(name, sizeof(name), "%sBossName%d", pre, b + 1);
		h->boss[b].name = find(h, name, -1);
		snprintf(name, sizeof(name), "%sBossNameBackground", pre);
		h->boss[b].background = find(h, name, h->boss[b].name);
		snprintf(name, sizeof(name), "%sBossNameBackgroundTip", pre);
		h->boss[b].tip = find(h, name, h->boss[b].name);
		snprintf(name, sizeof(name), "%sBossBackGaugeBar", pre);
		h->boss[b].back = find(h, name, h->boss[b].name);
		snprintf(name, sizeof(name), "%sBossGaugeBar", pre);
		h->boss[b].gauge = find(h, name, h->boss[b].name);
		h->boss[b].rank2 = h->env.survival ? find(h, "SurvivalBossNameRank2Star", h->boss[b].name) : -1;
		h->boss[b].rank3 = h->env.survival ? find(h, "SurvivalBossNameRank3Star", h->boss[b].name) : -1;
		h->boss[b].rank = h->boss[b].rankWidth = 0;
	}
	hideBossBars(h);
	setVisible(h, h->balloonTitle, false); // (MainHUD.Init/Reset)
	setVisible(h, h->chGroup, false);
	setVisible(h, h->plStripe, false);
	// (the character's panel, set up once the player is in: preloaded now)
	if (pl && pl->pf) {
		char path[96];
		snprintf(path, sizeof(path), "anim/HUD/PlayerHUD/%s/%s.anm", pl->pf->internalName, pl->pf->internalName);
		const AnimSet* panelSet = h->env.dataSet(path);
		if (panelSet)
			h->env.preload(panelSet, panelPalette(h, pl));
	}
	(void)s;
	h->ok = true;
}

// CharacterSelectionPanel.ApplyNinjaPowerHUDVisibility: with Infinite Ninja Power, its sign instead of the bars and
// the count (no old school supers: no custom games)
static void applyNinjaPowerHUDVisibility(Hud* h, const Player* pl)
{
	bool infinite = playerHasStatusEffect(pl, PLAYER_STATUS_INFINITE_NINJA_POWER);
	setVisible(h, h->specialInfinite, infinite);
	for (int k = 0; k < 3; k++)
		setVisible(h, h->special[k], !infinite);
	setVisible(h, h->specialCount, !infinite);
}

// CharacterSelectionPanel.UpdateCharacterSelection and StateReady's constructor: the panel for the character.
static void panelReady(Hud* h, Player* pl)
{
	char lower[32];
	lowerCopy(lower, sizeof(lower), pl->pf->internalName);
	if (h->characterPanel >= 0) {
		char path[96], anim[48];
		snprintf(path, sizeof(path), "anim/HUD/PlayerHUD/%s/%s.anm", pl->pf->internalName, pl->pf->internalName);
		snprintf(anim, sizeof(anim), "Panel%s", lower);
		loadAnim(h, &h->hud.c[h->characterPanel], path, anim, panelPalette(h, pl));
	}
	if (h->characterName >= 0) {
		snprintf(h->hud.c[h->characterName].text, sizeof(h->hud.c[0].text), "%s", pl->pf->infoShortName);
	}
	if (h->livesIcon >= 0) {
		char anim[48];
		snprintf(anim, sizeof(anim), "IconLife%s", lower);
		setAnim(&h->hud.c[h->livesIcon], anim);
	}
	u32 starA = settingColor(pl->pf->infoMenuStarAColor);
	if (h->lives >= 0)
		h->hud.c[h->lives].color = starA;
	if (h->livesLost >= 0)
		h->hud.c[h->livesLost].color = starA;
	// StateReady
	setVisible(h, h->pressToJoin, false);
	setVisible(h, h->group, true);
	setVisible(h, h->arrowLeft, false);
	setVisible(h, h->arrowsPalette, false);
	setVisible(h, h->paletteSquare, false);
	// SetupLifeBarSize
	h->currentMaxHP = 16;
	Gauge* bar = gaugeOf(h, h->hp);
	Gauge* low = gaugeOf(h, h->hpLow);
	if (bar && low) {
		bar->width = (int)(62.0f * (h->currentMaxHP / h->trueMaxHP));
		bar->width -= (bar->width - 8) % 3;
		low->width = bar->width;
	}
	applyNinjaPowerHUDVisibility(h, pl);
	setVisible(h, h->score, true);
	setVisible(h, h->lives, true);
	setVisible(h, h->livesLost, false);
	h->livesLostActive = false;
	setVisible(h, h->livesIcon, true);
	updateLifeBar(h, pl, true, true);
	if (h->comboPoints >= 0 && h->panel >= 0) {
		const MenuControlData* cd = data(&h->hud, h->comboPoints);
		const MenuControlData* pd = data(&h->hud, h->panel);
		placeControl(&h->hud, h->comboPoints, h->hud.c[h->panel].x + (cd->x - pd->x), h->hud.c[h->panel].y + (cd->y - pd->y));
		h->comboLossShake.ownerX = rintf(h->hud.c[h->comboPoints].x);
		h->comboLossShake.ownerY = rintf(h->hud.c[h->comboPoints].y);
	}
	h->lastLives = pl->lifeCount;
	h->panelState = 4;
}

// ---- Ticking ----

// CharacterSelectionPanel.StateReady's tick (the game's mode)
static void panelTickReady(Hud* h, Player* pl, float dt)
{
	CtlSet* s = &h->hud;
	effectTick(h, &h->comboGain, dt);
	effectTick(h, &h->comboLoss, dt);
	if (h->comboPoints >= 0 && h->panel >= 0) {
		const MenuControlData* cd = data(s, h->comboPoints);
		const MenuControlData* pd = data(s, h->panel);
		h->comboLossShake.ownerX = s->c[h->panel].x + (cd->x - pd->x);
		h->comboLossShake.ownerY = s->c[h->panel].y + (cd->y - pd->y);
	}
	shakeTickMove(&h->comboLossShake, s, h->comboPoints, dt);
	effectTick(h, &h->ninjaPowerGain, dt);
	applyNinjaPowerHUDVisibility(h, pl);
	// The ninja power bars: a stack's worth each
	int stacks = pl->ninjaPowerStacks;
	float npRatio = gSettings.maxNP > 0 ? (float)pl->np / (float)gSettings.maxNP : 0;
	Gauge* bars[3] = { gaugeOf(h, h->special[0]), gaugeOf(h, h->special[1]), gaugeOf(h, h->special[2]) };
	// In radical mode (or its cut-in: MainHUD's RadicalModeHUD.Instigator, not How To Play's HUD), the time left
	// instead, in the second or third bar by turns (every 0.075 s), and no count
	if (pl->radicalModeTimer > 0 || (!pl->htp.active && pl->radicalHud.state != 0)) {
		for (int k = 0; k < 3; k++)
			if (bars[k])
				gaugeSetRatio(bars[k], 0, 0);
		const float num = 0.15f;
		Gauge* g = !(fmodf(pl->radicalModeTimer, num) < num / 2.0f) ? bars[2] : bars[1];
		if (g) {
			float r = pl->radicalModeTimer / gSettings.radicalModeTime;
			gaugeSetRatio(g, r < 0 ? 0 : r > 1 ? 1 : r, 0);
		}
		setVisible(h, h->specialCount, false);
	} else {
		if (bars[0])
			gaugeSetRatio(bars[0], stacks == 0 ? npRatio : 1, 0);
		if (bars[1])
			gaugeSetRatio(bars[1], stacks < 1 ? 0 : stacks > 1 ? 1 : npRatio, 0);
		if (bars[2])
			gaugeSetRatio(bars[2], stacks < 2 ? 0 : stacks > 2 ? 1 : npRatio, 0);
	}
	if (h->specialCount >= 0)
		snprintf(s->c[h->specialCount].text, sizeof(s->c[0].text), "%d", stacks);
	if (stacks != h->ninjaPowerLastCount) {
		u32 c = ninjaPowerCountColor(stacks);
		effectStart(h, &h->ninjaPowerGain, 0.24f, addRGB(c, rgba(32, 32, 32, 0)), kBlack, 2, c, kBlack, 1);
	}
	h->ninjaPowerLastCount = stacks;
	updateLifeBar(h, pl, false, false);
	// The lives (and out of them: game over, one player in arcade)
	if (h->lives >= 0)
		snprintf(s->c[h->lives].text, sizeof(s->c[0].text), "%d", pl->lifeCount);
	if (pl->lifeCount <= 0 && pl->c.hp == 0) {
		// StateGameOver
		h->panelState = 5;
		setVisible(h, h->pressToJoin, false);
		setVisible(h, h->characterPanel, false);
		setVisible(h, h->gameOver, true);
		return;
	}
	if (h->score >= 0)
		snprintf(s->c[h->score].text, sizeof(s->c[0].text), "%d", pl->score);
	// The hits
	int combo = pl->comboPoints;
	if (combo > 0) {
		if (h->comboText >= 0) {
			s->c[h->comboText].color = comboColor(combo);
			s->c[h->comboText].outline = kBlack;
		}
		if (combo != h->comboLastCount) {
			effectStop(h, &h->comboLoss);
			effectStart(h, &h->comboGain, 0.24f, addRGB(comboColor(combo - 1), rgba(32, 32, 32, 0)), kBlack, 2,
			            comboColor(combo), kBlack, 1);
			const MenuControlData* cd = data(s, h->comboPoints);
			const MenuControlData* pd = data(s, h->panel);
			h->comboLossShake.ownerX = s->c[h->panel].x + (cd->x - pd->x);
			h->comboLossShake.ownerY = s->c[h->panel].y + (cd->y - pd->y);
			h->comboLossShake.timer = 0; // StopShake
			placeControl(s, h->comboPoints, h->comboLossShake.ownerX, h->comboLossShake.ownerY);
			h->comboLastCount = combo;
		}
		if (gSettings.comboExpirationTime - pl->comboPointsExpirationTimer > gSettings.comboExpirationWarningTime) {
			h->blinkAccumulatedTime += dt;
			if (h->blinkAccumulatedTime > gSettings.comboExpirationWarningBlinkFrequency) {
				h->blinkAccumulatedTime -= gSettings.comboExpirationWarningBlinkFrequency;
				setVisible(h, h->comboPoints, !s->c[h->comboPoints].visible);
			}
		} else {
			setVisible(h, h->comboPoints, true);
		}
		if (h->comboValue >= 0)
			snprintf(s->c[h->comboValue].text, sizeof(s->c[0].text), "%d", combo);
		if (h->comboText >= 0)
			snprintf(s->c[h->comboText].text, sizeof(s->c[0].text), "%s",
			         combo > 1 ? gSettings.hudHitsText : gSettings.hudHitText);
	} else if (h->comboLastCount > 0) {
		setVisible(h, h->comboPoints, true);
		int hh, ss, vv;
		toHSV(comboColor(combo), &hh, &ss, &vv);
		effectStop(h, &h->comboGain);
		effectStart(h, &h->comboLoss, 1.5f,
		            fromHSV(hh, (int)((float)ss * gSettings.comboLossSaturationScaleStart),
		                    (int)((float)vv * gSettings.comboLossSaturationScaleStart), 255),
		            kBlack, 1.2f,
		            fromHSV(hh, (int)((float)ss * gSettings.comboLossSaturationScaleEnd),
		                    (int)((float)vv * gSettings.comboLossSaturationScaleEnd), 0),
		            kTransparent, 1);
		shakeStart(&h->comboLossShake, gSettings.comboLossShakeDuration, gSettings.comboLossShakeFrequency,
		           gSettings.comboLossShakeAmplitude);
		h->comboLastCount = combo;
	} else if (effectFinished(&h->comboLoss)) {
		setVisible(h, h->comboPoints, false);
	}
	// The radical mode prompt: in radical mode, its text's hue swinging (WithHue), shown steadily, then for its last 5 s
	// blinking (faster for its last 0.35 s)
	if (h->radicalPrompt >= 0 && pl->radicalModeTimer > 0) {
		float t = pl->radicalModeTimer;
		u32 orig = menuColor(data(s, h->radicalPrompt)->textColor);
		int hh, ss, vv;
		toHSV(orig, &hh, &ss, &vv);
		s->c[h->radicalPrompt].color = fromHSV((int)((sin((double)(t * 10.0f)) * 0.3 + 0.699999988079071) * (double)hh), ss, vv,
		                                       ca(orig));
		setVisible(h, h->radicalPrompt,
		           t >= 5.0f || (t >= 0.35f && fmodf(t, 0.6f) < 0.3f) || (t < 0.35f && fmodf(t, 0.048f) < 0.024f));
	} else {
		setVisible(h, h->radicalPrompt, false);
	}
	if (h->special[0] >= 0)
		shakeTickOffset(&h->ninjaPowerWarningShake, &s->c[h->special[0]], dt);
}

// CharacterLifeBar.Tick: the panel pulses red at low health; the bar comes in from grey.
static void lifeBarTick(Hud* h, float dt)
{
	CtlSet* s = &h->hud;
	float num = 1;
	if (h->transitionActive) {
		h->transitionTimer += dt;
		float t = h->transitionTimer / 0.3f;
		t = t < 0 ? 0 : t > 1 ? 1 : t;
		if (h->transitionOpening && h->transitionTimer < 0.3f)
			num = t;
		else if (!h->transitionOpening && h->transitionTimer < 0.3f)
			num = 1 - t;
		else
			h->transitionActive = false;
	}
	u32 start = settingColor(gSettings.playerHUDLowHPPulseFrameColorStart);
	u32 end = settingColor(gSettings.playerHUDLowHPPulseFrameColorEnd);
	if (h->lifeBarVisible && h->hpLow >= 0 && s->c[h->hpLow].visible) {
		h->lowHPPulseTimer += dt;
		int steps = gSettings.playerHUDLowHPPulseOpacityStepCount;
		float v = (float)round(sin((double)(h->lowHPPulseTimer * (float)gSettings.playerHUDLowHPPulseSpeed)) *
		                       (double)steps / 2.0) /
		              (float)(steps / 2 > 0 ? steps / 2 : 1) * gSettings.playerHUDLowHPPulseFrameAlphaIntensity +
		          gSettings.playerHUDLowHPPulseFrameBaseAlpha;
		v = v < 0 ? 0 : v > 1 ? 1 : v;
		u32 c = alphaBlendPreserve(end, start, (int)roundf(v * 255.0f));
		if (h->characterPanel >= 0)
			s->c[h->characterPanel].animColor = c;
		if (h->characterName >= 0)
			s->c[h->characterName].color = c;
	} else {
		h->lowHPPulseTimer = 0;
		if (h->characterPanel >= 0)
			s->c[h->characterPanel].animColor = kWhite;
		if (h->characterName >= 0)
			s->c[h->characterName].color = kWhite;
	}
	Gauge* bar = gaugeOf(h, h->hp);
	Gauge* low = gaugeOf(h, h->hpLow);
	if (bar && low) {
		u32 tint = kWhite;
		if (h->lifeBarVisible)
			tint = colorLerp(rgba(112, 112, 112, 255), kWhite, num < 1 ? num : 1);
		bar->tint = low->tint = tint;
	}
}

// The lives lost: the old count falls away while the new one comes in, and the panel shakes.
static void livesLostTick(Hud* h, float dt)
{
	CtlSet* s = &h->hud;
	if (h->lives < 0 || h->livesLost < 0)
		return;
	HudCtl* lives = &s->c[h->lives];
	HudCtl* lost = &s->c[h->livesLost];
	if (!h->livesLostActive) {
		lives->color = withAlpha(lives->color, 1);
		lives->outline = withAlpha(lives->outline, 1);
		return;
	}
	shakeTickMove(&h->panelShake, s, h->panel, dt);
	if (h->livesLostOldValueTimer > 0) {
		h->livesLostOldValueTimer -= dt;
		float t = h->livesLostOldValueTimer > 0 ? h->livesLostOldValueTimer : 0;
		float v = (1 - t / gSettings.playerLifeLostFadeInTime) * 255.0f;
		lives->color = withAlpha(lives->color, v);
		lives->outline = withAlpha(lives->outline, v);
		if (h->livesLostOldValueTimer <= 0) {
			h->livesLostOldValueTimer = gSettings.playerLifeLostFadeInTime;
			lives->color = withAlpha(lives->color, 1);
			lives->outline = withAlpha(lives->outline, 1);
		}
	}
	h->livesLostSpeed += gSettings.playerLifeLostGravity * dt;
	lost->y += h->livesLostSpeed * dt;
	h->livesLostNewValueTimer -= dt;
	float t = h->livesLostNewValueTimer > 0 ? h->livesLostNewValueTimer : 0;
	float amount = 1 - t / h->livesLostColorChangeDuration;
	lost->color = colorLerp(h->livesLostInitialText, h->livesLostTargetText, amount);
	lost->outline = colorLerp(h->livesLostInitialOutline, h->livesLostTargetOutline, amount);
	if (h->livesLostNewValueTimer <= 0) {
		if (ca(h->livesLostTargetText) == 0) {
			h->livesLostActive = false;
		} else {
			h->livesLostInitialText = h->livesLostTargetText;
			h->livesLostInitialOutline = h->livesLostTargetOutline;
			h->livesLostTargetText = withAlpha(h->livesLostInitialText, 0);
			h->livesLostTargetOutline = withAlpha(h->livesLostInitialOutline, 0);
			h->livesLostNewValueTimer = gSettings.playerLifeLostFadeOutTime;
			h->livesLostColorChangeDuration = gSettings.playerLifeLostFadeOutTime;
		}
	}
}

// Message 106 (the player's lives went down): the old count falls from where the count is.
static void livesLost(Hud* h, int oldLives)
{
	CtlSet* s = &h->hud;
	if (h->lives < 0 || h->livesLost < 0)
		return;
	HudCtl* lives = &s->c[h->lives];
	HudCtl* lost = &s->c[h->livesLost];
	lost->x = lives->x;
	lost->y = lives->y;
	lives->color = withAlpha(lives->color, 0);
	lives->outline = withAlpha(lives->outline, 0);
	h->livesLostOldValueTimer = gSettings.playerLifeLostFadeInDelay;
	snprintf(lost->text, sizeof(lost->text), "%d", oldLives);
	lost->visible = true;
	h->livesLostSpeed = gSettings.playerLifeLostInitialSpeed;
	h->livesLostNewValueTimer = gSettings.playerLifeLostFlashTime;
	h->livesLostInitialText = lost->color;
	h->livesLostInitialOutline = lost->outline;
	h->livesLostTargetText = h->livesLostTargetOutline = settingColor(gSettings.playerLifeLostFlashColor);
	h->livesLostColorChangeDuration = gSettings.playerLifeLostFlashTime;
	h->livesLostActive = true;
	shakeStart(&h->panelShake, gSettings.playerLifeLostShakeDuration, gSettings.playerLifeLostShakeFrequency,
	           gSettings.playerLifeLostShakeAmplitude);
}

// BossGauge.ShakeOffset
static float bossShakeOffset(const Hud* h, int b)
{
	float t = h->boss[b].shakeTimer;
	if (!(t > 0))
		return 0;
	float k = t / 0.35f;
	k = k < 0 ? 0 : k > 1 ? 1 : k;
	return sinf((0.35f - t) * 30.0f * (h->boss[b].shakeDirection ? 1.0f : -1.0f)) * k;
}

static int tipWidth(const Hud* h, int ctl)
{
	const HudCtl* c = &h->hud.c[ctl];
	return c->set ? c->set->frames[animatorFrame(&c->anim)].rectW : 0;
}

// MainHUD.UpdateBossBarPosition: a lone boss's bar centered on the screen; the name's background as wide as the name.
static void updateBossBarPosition(Hud* h)
{
	CtlSet* s = &h->hud;
	for (int i = 0; i < 2; i++) {
		int name = h->boss[i].name;
		if (name < 0 || !s->c[name].visible)
			continue;
		const GameFont* f = fontOf(h, s, name);
		char upper[32];
		snprintf(upper, sizeof(upper), "%s", h->boss[i].text);
		for (char* p = upper; *p; p++)
			*p = (char)(*p >= 'a' && *p <= 'z' ? *p - 'a' + 'A' : *p);
		int num = f ? (int)fontMeasureWidth(f, upper) : 0;
		int width = h->boss[i].tip >= 0 ? tipWidth(h, h->boss[i].tip) : 0;
		bool flash = h->boss[i].flashTimer > 0;
		Gauge* gauge = gaugeOf(h, h->boss[i].gauge);
		Gauge* back = gaugeOf(h, h->boss[i].back);
		if (gauge) {
			gauge->barVisible = !flash;
			gauge->bgVisible = flash;
		}
		HudCtl* bg = h->boss[i].background >= 0 ? &s->c[h->boss[i].background] : NULL;
		float repeat = bg ? bg->repeatX : 0;
		int gaugeW = gauge ? gauge->width : 0;
		float shake = bossShakeOffset(h, i);
		const MenuControlData* nd = data(s, name);
		bool otherShown = h->boss[1].name >= 0 && s->c[h->boss[1].name].visible;
		// (survival: the rank's stars before the name, the name's text that much left of its place)
		int rankWidth = 0;
		if (h->env.survival) {
			setVisible(h, h->boss[i].rank2, h->boss[i].rank >= 2);
			if (h->boss[i].rank >= 2 && h->boss[i].rank2 >= 0)
				rankWidth += tipWidth(h, h->boss[i].rank2) + 1;
			setVisible(h, h->boss[i].rank3, h->boss[i].rank >= 3);
			if (h->boss[i].rank >= 3 && h->boss[i].rank3 >= 0)
				rankWidth += tipWidth(h, h->boss[i].rank3) + 1;
		}
		h->boss[i].rankWidth = rankWidth;
		if (!otherShown) {
			int total = width + (int)repeat + gaugeW;
			float x = (float)width + repeat + (float)(int)((float)(HUD_W - total) / 2.0f) - 2;
			placeControl(s, name, x + shake, nd->y);
		} else {
			placeControl(s, name, nd->x + shake, nd->y);
		}
		s->c[name].renderOffsetX = -(float)rankWidth; // (NonRecursivePosition)
		if (bg)
			bg->repeatX = (float)(num + rankWidth + 6);
		float nx = s->c[name].x;
		if (i % 2 == 0 || h->env.survival) {
			if (gauge)
				placeControl(s, h->boss[i].gauge, nx - 4, s->c[h->boss[i].gauge].y);
			if (back)
				placeControl(s, h->boss[i].back, nx - 4, s->c[h->boss[i].gauge].y);
			if (bg) {
				placeControl(s, h->boss[i].background, nx - (float)(num + rankWidth) - 1, bg->y);
				if (h->boss[i].tip >= 0)
					placeControl(s, h->boss[i].tip, bg->x - (float)width, bg->y);
			}
			if (h->env.survival && h->boss[i].rank2 >= 0) { // (their InitialPosition's height, the name's shake)
				float dy = s->c[name].y - nd->y;
				placeControl(s, h->boss[i].rank2, nx - ((float)tipWidth(h, h->boss[i].rank2) * 0.5f + 1),
				             data(s, h->boss[i].rank2)->y + dy);
				if (h->boss[i].rank3 >= 0)
					placeControl(s, h->boss[i].rank3, s->c[h->boss[i].rank2].x - (float)(tipWidth(h, h->boss[i].rank3) + 1),
					             data(s, h->boss[i].rank3)->y + dy);
			}
		} else {
			if (gauge)
				placeControl(s, h->boss[i].gauge, nx - (float)gaugeW - 6, s->c[h->boss[i].gauge].y);
			if (back)
				placeControl(s, h->boss[i].back, nx - (float)gaugeW - 6, s->c[h->boss[i].gauge].y);
			if (bg) {
				placeControl(s, h->boss[i].background, nx - 4, bg->y);
				if (h->boss[i].tip >= 0)
					placeControl(s, h->boss[i].tip, bg->x + (bg->repeatX - 2), bg->y);
			}
		}
	}
}

// Message 80 (the bosses' HUD messages), from what the bosses are doing: Started once a boss's intro is over,
// Update whenever its health changed.
static void bossMessages(Hud* h, Scene* s)
{
	if (!gSettings.bossHUDEnabled)
		return;
	for (int i = 0; i < s->objectCount; i++) {
		if (sceneKindAt(s, i) != OBJ_ENEMY)
			continue;
		SceneObject* o = s->objects[i];
		if (!enemyIsBoss((Enemy*)o))
			continue;
		const Enemy* e = (const Enemy*)o;
		float ratio = e->c.maxHP > 0 ? (float)e->c.hp / (float)e->c.maxHP : 0;
		int b = h->boss[0].boss == e ? 0 : h->boss[1].boss == e ? 1 : -1;
		const char* name = enemyBossHUDName(e);
		if (enemyBossHUDGaugeHidden(e)) { // GaugeHide: its bar freed and hidden
			if (b >= 0) {
				setVisible(h, h->boss[b].name, false);
				h->boss[b].hasText = false;
				h->boss[b].text[0] = 0;
				h->boss[b].boss = NULL;
			}
			continue;
		}
		if (b < 0) {
			if (!enemyBossHUDStarted(e))
				continue;
			// Started: bars of bosses gone are freed, and a free one shows this boss
			for (int k = 0; k < 2; k++) {
				Gauge* g = gaugeOf(h, h->boss[k].gauge);
				if (h->boss[k].hasText && g && g->current <= 0) {
					h->boss[k].hasText = false;
					setVisible(h, h->boss[k].name, false);
					h->boss[k].boss = NULL;
				}
			}
			bool shown = false;
			for (int k = 0; k < 2; k++)
				if (h->boss[k].hasText && !strcmp(h->boss[k].text, name))
					shown = true;
			if (shown)
				continue;
			int k = !h->boss[0].hasText ? 0 : !h->boss[1].hasText ? 1 : -1;
			if (k < 0 || h->boss[k].name < 0)
				continue;
			h->boss[k].hasText = true;
			snprintf(h->boss[k].text, sizeof(h->boss[k].text), "%s", name);
			snprintf(h->hud.c[h->boss[k].name].text, sizeof(h->hud.c[0].text), "%s", name);
			h->boss[k].boss = e;
			h->boss[k].rank = h->env.survival ? e->rank : 0; // (BossHUDMessageExtraInfo.Rank)
			setVisible(h, h->boss[k].name, true);
			updateBossBarPosition(h);
			Gauge* back = gaugeOf(h, h->boss[k].back);
			Gauge* gauge = gaugeOf(h, h->boss[k].gauge);
			if (back)
				gaugeSetRatio(back, ratio, 0);
			if (gauge)
				gaugeSetRatio(gauge, ratio, 0);
			h->boss[k].sentRatio = ratio;
		} else if (ratio != h->boss[b].sentRatio) {
			// Update
			h->boss[b].sentRatio = ratio;
			Gauge* back = gaugeOf(h, h->boss[b].back);
			Gauge* gauge = gaugeOf(h, h->boss[b].gauge);
			if (!gauge || !back)
				continue;
			float before = gauge->target;
			setVisible(h, h->boss[b].name, true);
			gaugeSetRatio(back, ratio, 0.5f);
			gaugeSetRatio(gauge, ratio, 0.1f);
			if (before > ratio) {
				h->boss[b].shakeTimer = 0.35f;
				h->boss[b].shakeDirection = !h->boss[b].shakeDirection;
				h->boss[b].flashTimer = 0.04f;
			}
		}
	}
}

static void tickChallengeUpdate(Hud* h, float dt);
static void tickPowerLevelUp(Hud* h, float dt);
static void showChallengeUpdate(Hud* h, int kind, const char* text);
// MainHUD.ShowChallengeUpdate's: the level's start reminder (no info), a challenge completed or failed
enum { CHALLENGE_REMINDER, CHALLENGE_COMPLETED, CHALLENGE_FAILED };

// Gauge.StopAnimation: at its target now
static void gaugeStop(Gauge* g)
{
	if (!g)
		return;
	g->current = g->previous = g->target;
	g->timer = g->duration = 0;
}

static void panelOwnTick(Hud* h, Player* pl, float x, float y, float dt);
static void menuControlsTick(Hud* h, float dt);

// The player's panel (CharacterSelectionPanel.Tick, and the container's placing of it at (x, y) plus its shake), then
// the menu's controls (GameMenu.Tick)
static void panelTick(Hud* h, Player* pl, float x, float y, float dt)
{
	if (h->panelGone) { // (its player's left the game: no panel, whatever's set up in its place)
		h->panelState = 0;
		setVisible(h, h->panel, false);
	} else {
		panelOwnTick(h, pl, x, y, dt);
	}
	// The menu's controls (GameMenu.Tick) tick on whoever's panel it was: the main HUD's boss bars, popups and the rest
	// are the whole game's, not its first player's
	menuControlsTick(h, dt);
}

// The panel's own part of panelTick (its player in the game)
static void panelOwnTick(Hud* h, Player* pl, float x, float y, float dt)
{
	if (h->panelState == 0 && pl->c.obj.active)
		panelReady(h, pl);
	// (StateSelectCharacter, StateWaitForPlayerSpawn: what's shown is set as the hero's picked, hudPanelPick)
	if (h->panelState == 4) {
		// (message 26: not enough ninja power)
		if (pl->notEnoughNinjaPowerCount != h->lastNotEnoughNinjaPower)
			shakeStart(&h->ninjaPowerWarningShake, 0.25f, 12, 2);
		h->lastNotEnoughNinjaPower = pl->notEnoughNinjaPowerCount;
		// (message 106: lives lost)
		if (pl->lifeCount < h->lastLives)
			livesLost(h, h->lastLives);
		h->lastLives = pl->lifeCount;
		panelTickReady(h, pl, dt);
	}
	if (h->panelState != 0) {
		lifeBarTick(h, dt);
		livesLostTick(h, dt);
		// CharacterSelectionContainer: the panel in its place (plus its shake)
		setVisible(h, h->panel, true);
		if (h->panel >= 0)
			placeControl(&h->hud, h->panel, x + shakeOffsetX(&h->panelShake), y + shakeOffsetY(&h->panelShake));
	}
	// (RequestSkipStatUpdateAnimations: the counts as they are, the bars at their values)
	if (h->skipStatAnimations && h->panelState == 4) {
		h->ninjaPowerLastCount = pl->ninjaPowerStacks;
		effectStop(h, &h->ninjaPowerGain);
		h->comboLastCount = pl->comboPoints;
		effectStop(h, &h->comboLoss);
		effectStop(h, &h->comboGain);
		h->transitionActive = false;
		gaugeStop(gaugeOf(h, h->hp));
		gaugeStop(gaugeOf(h, h->hpLow));
		for (int k = 0; k < 3; k++)
			gaugeStop(gaugeOf(h, h->special[k]));
		h->skipStatAnimations = false;
	}
}

// The menu's controls (GameMenu.Tick): the shown ones' animations and gauges (shown: it and its parents up the chain, 16
// of them at most, visible). A parent before its child in the list has its own answer already (nothing here changes
// what's visible: the HUD's animators have no event hooks), unless its chain is that long.
static void menuControlsTick(Hud* h, float dt)
{
	bool shownAt[MAX_CTL];
	uint8_t chainAt[MAX_CTL]; // (the controls its answer covers)
	for (int i = 0; i < h->hud.count; i++) {
		HudCtl* c = &h->hud.c[i];
		int parent = h->hud.menu.controls[i].parent;
		bool shown;
		if (parent < 0) {
			shown = c->visible;
			chainAt[i] = 1;
		} else if (parent < i && chainAt[parent] < 16) {
			shown = c->visible && shownAt[parent];
			chainAt[i] = (uint8_t)(chainAt[parent] + 1);
		} else {
			shown = true;
			for (int k = i, guard = 0; k >= 0 && guard < 16; k = h->hud.menu.controls[k].parent, guard++)
				if (!h->hud.c[k].visible)
					shown = false;
			chainAt[i] = 16;
		}
		shownAt[i] = shown;
		if (!shown)
			continue;
		if (c->set)
			animatorTick(&c->anim, dt);
		if (c->gauge >= 0)
			gaugeTick(&h->gauges[c->gauge], dt);
	}
}

// ButtonRender.Tick: the flashes fade
static void flashesTick(Hud* h, float dt)
{
	if (h->flashA > 0)
		h->flashA -= dt;
	if (h->flashX > 0)
		h->flashX -= dt;
	if (h->flashTaunt > 0)
		h->flashTaunt -= dt;
}

// What animates over the player (Player.Tick's): its revive bubble (co-op), the 1-UP, the button mash prompt
static void overPlayerTick(Hud* h, Player* pl, float dt)
{
	// The revive bubble, from its start each time it shows, held while the player's being revived
	if (h->reviveSet && pl->reviveAnimVisible) {
		if (!h->reviveShown)
			animatorReset(&h->revive);
		h->revive.paused = pl->reviveAnimPaused;
		animatorTick(&h->revive, dt);
	}
	h->reviveShown = pl->reviveAnimVisible;
	// The 1-UP animates while it shows
	if (h->oneUpSet && pl->hudOneUpTimer > 0)
		animatorTick(&h->oneUp, dt);
	// The button mash prompt, from its start at each Play, while it shows
	if (h->buttonMashSet) {
		if (pl->buttonMashSerial != h->buttonMashSerial) {
			h->buttonMashSerial = pl->buttonMashSerial;
			int a = animFind(h->buttonMashSet, pl->buttonMashHold ? "Buttonhold" : "Buttonmash");
			if (a >= 0) {
				animatorSetAnim(&h->buttonMash, a);
				animatorReplay(&h->buttonMash);
			}
		}
		if (pl->buttonMashVisible)
			animatorTick(&h->buttonMash, dt);
	}
}

void hudTick(Hud* h, Scene* s, Player* pl, const StageCamera* cam, bool busy, float dt)
{
	(void)cam;
	(void)busy;
	if (!h || !h->ok || !pl)
		return;
	h->inPausedState = false;
	if (s->timeInStage >= 0.5f && !s->hudCutsceneActive && !h->reminderShown) { // (ShowChallengeUpdate(null))
		if (h->env.story)
			showChallengeUpdate(h, CHALLENGE_REMINDER, "");
		h->reminderShown = true;
	}
	tickChallengeUpdate(h, dt); // (MainHUD.TickChallengeUpdate / TickPowerLevelUp: story mode's popups)
	tickPowerLevelUp(h, dt);
	panelTick(h, pl, 0, 0, dt);
	// The balloon minigame (MainHUD on UpdateBalloonMiniGame)
	for (int i = 0; h->balloonTitle >= 0 && i < s->objectCount; i++) {
		if (!balloonCoordinatorIs(s->objects[i]))
			continue;
		bool countDownShown;
		int count;
		setVisible(h, h->balloonTitle, balloonCoordinatorHUD(s->objects[i], &countDownShown, &count));
		setVisible(h, h->balloonCountDown, countDownShown);
		if (h->balloonCountDown >= 0) { // (TitleOverride: the number, or none for its title, Start!)
			HudCtl* c = &h->hud.c[h->balloonCountDown];
			if (count > 0)
				snprintf(c->text, sizeof(c->text), "%d", count);
			else
				snprintf(c->text, sizeof(c->text), "%s", data(&h->hud, h->balloonCountDown)->text);
		}
	}
	// The boss bars
	bossMessages(h, s);
	for (int b = 0; b < 2; b++) {
		if (h->boss[b].shakeTimer > 0)
			h->boss[b].shakeTimer -= dt;
		if (h->boss[b].flashTimer > 0)
			h->boss[b].flashTimer -= dt;
		updateBossBarPosition(h);
	}
	flashesTick(h, dt);
	overPlayerTick(h, pl, dt);
}

void hudPlayerTick(Hud* h, Player* pl, float x, float y, float dt)
{
	if (!h || !h->ok || !pl)
		return;
	panelTick(h, pl, x, y, dt);
	flashesTick(h, dt);
	if (h->panelState != 1 && h->panelState != 3) // (its player not in the game yet: nothing over it)
		overPlayerTick(h, pl, dt);
}

void hudButtonsPressed(Hud* h, bool a, bool x, bool taunt)
{
	if (!h)
		return;
	if (a)
		h->flashA = 0.08f;
	if (x)
		h->flashX = 0.08f;
	if (taunt)
		h->flashTaunt = 0.08f;
}

// ---- Drawing ----

static void drawAnimated(const Hud* h, const HudCtl* c, float x, float y)
{
	if (!c->set)
		return;
	const AnimSet* sheet = h->env.sheetSet(c->set, c->palette);
	if (sheet)
		animDrawFrameColored(sheet, 0, animatorFrame(&c->anim), floorf(x), floorf(y), DEPTH, c->flipped, -1, c->animColor);
}

// A text's "[action=...]": its button's glyph (the menus' pause: START; the super attack: X; the taunt: R; else A, each
// flashing as pressed). Any case (a DialogControl's upper case text's).
static int buttonGlyph(const Hud* h, const char* text)
{
	const char* end = strchr(text, ']');
	int n = end ? (int)(end - text) : (int)strlen(text);
	char code[48];
	snprintf(code, sizeof(code), "%.*s", n, text);
	for (char* p = code; *p; p++)
		*p = (char)tolower((unsigned char)*p);
	if (strstr(code, "menupause"))
		return 4;
	int g = strstr(code, "specialattack") ? (h->flashX > 0 ? 3 : 2)
	      : strstr(code, "playertaunt")   ? (h->flashTaunt > 0 ? 9 : 8)
	                                      : (h->flashA > 0 ? 1 : 0);
	return h->glyphs[g].ok ? g : g & ~1;
}

// GameFont.FindActionCode: an "[action=...]" code at text[i] ("action=" in any case, its ']' anywhere after it in the
// whole text): its length up to the ']' (else -1)
static int actionCodeAt(const char* text, int i)
{
	if (text[i] != '[' || strlen(text + i) <= 8 || strncasecmp(text + i + 1, "action=", 7))
		return -1;
	const char* end = strchr(text + i + 8, ']');
	return end ? (int)(end - (text + i)) : -1;
}

// The letters text[from, to) as wide as GameFont.MeasureString counts them within the whole text: each one's spacing
// after it but the text's last letter's
static float runWidth(const GameFont* f, const char* text, int from, int to)
{
	if (to <= from)
		return 0;
	char buf[192];
	bool more = text[to] != 0;
	snprintf(buf, sizeof(buf), "%.*s%s", to - from, text + from, more ? "X" : "");
	return fontMeasureWidth(f, buf) - (more ? fontMeasureWidth(f, "X") : 0);
}

// GameFont.MeasureString(text, start, end) with its codes: an [action=...] code's button as wide as its glyph (found in
// the whole text, so counted whole once its '[' is in)
static float richWidth(const Hud* h, const GameFont* f, const char* text, int start, int end)
{
	float w = 0;
	int run = start;
	for (int i = start; i < end; i++) {
		int n = actionCodeAt(text, i);
		if (n < 0)
			continue;
		w += runWidth(f, text, run, i);
		int g = buttonGlyph(h, text + i);
		w += h->glyphs[g].ok ? (float)h->glyphs[g].w : 0;
		i += n;
		run = i + 1;
	}
	return w + runWidth(f, text, run, end < run ? run : end);
}

// A button prompt ("[action=...]" alone in a text, or before it): the button's glyph, centered on the text's place
// (GameFont.Render and ButtonRender.Render: its top 'A'-height-centered against the text, then up by its height;
// Color.White with the text's alpha).
static void drawButtonText(const Hud* h, const GameFont* f, int g, float x, float y, int alignment, u32 color)
{
	if (!h->glyphs[g].ok)
		return;
	int w = h->glyphs[g].w, hh = h->glyphs[g].h;
	if (alignment == 1)
		x -= ceilf((float)w * 0.5f);
	else if (alignment == 2)
		x -= (float)w;
	int aHeight = f ? fontGlyphHeight(f, 'A') : 0;
	float top = floorf(roundf(y) - (float)((aHeight - hh) / 2 - 1)) - (float)hh - 1;
	Tex3DS_SubTexture sub = {
		.width = (u16)w, .height = (u16)hh,
		.left = 0, .right = (float)w / h->glyphs[g].tex.width,
		.top = 1.0f, .bottom = 1.0f - (float)hh / h->glyphs[g].tex.height,
	};
	C2D_Image img = { (C3D_Tex*)&h->glyphs[g].tex, &sub };
	C2D_ImageTint tint;
	C2D_AlphaImageTint(&tint, (float)(color >> 24) / 255.0f);
	C2D_DrawImageAt(img, floorf(roundf(x)), top, DEPTH, color >> 24 == 0xFF ? NULL : &tint, 1.0f, 1.0f);
}

// A glyph's first w columns at (x, y) (DrawTexture with a source rectangle)
static void drawGlyphPart(const Hud* h, int g, int w, float x, float y)
{
	if (!h->glyphs[g].ok || w <= 0)
		return;
	int hh = h->glyphs[g].h;
	Tex3DS_SubTexture sub = {
		.width = (u16)w, .height = (u16)hh,
		.left = 0, .right = (float)w / h->glyphs[g].tex.width,
		.top = 1.0f, .bottom = 1.0f - (float)hh / h->glyphs[g].tex.height,
	};
	C2D_Image img = { (C3D_Tex*)&h->glyphs[g].tex, &sub };
	C2D_DrawImageAt(img, floorf(x), floorf(y), DEPTH, NULL, 1.0f, 1.0f);
}

static void drawTextControl(const Hud* h, const CtlSet* s, int i, float ox, float oy)
{
	const HudCtl* c = &s->c[i];
	const MenuControlData* d = data(s, i);
	const MenuControlExt* e = ext(s, i);
	const GameFont* f = fontOf(h, s, i);
	if (!c->text[0] || !f)
		return;
	float x = ox + c->x + c->renderOffsetX + (e ? e->textOffset[0] : 0);
	float y = oy + c->y + (e ? e->textOffset[1] : 0);
	const char* rest = c->text;
	int g = -1;
	if (!strncmp(c->text, "[action=", 8)) {
		g = buttonGlyph(h, c->text);
		const char* end = strchr(c->text, ']');
		rest = end ? end + 1 : "";
		if (!rest[0]) {
			drawButtonText(h, f, g, x, y, d->alignment, 0xFFFFFFFF);
			return;
		}
	}
	char text[sizeof(c->text)];
	snprintf(text, sizeof(text), "%s", rest);
	if (e && e->textCase == 2)
		for (char* p = text; *p; p++)
			*p = (char)(*p >= 'a' && *p <= 'z' ? *p - 'a' + 'A' : *p);
	// (a button then text: left aligned, the text after the button's width; Renderer.DrawTextAlignedDropShadow: the
	// shadow first, the button in it too, its outline the shadow's color when the text's is shown)
	float gw = g >= 0 && h->glyphs[g].ok ? (float)h->glyphs[g].w : 0;
	if (d->dropShadowOffset[0] != 0 || d->dropShadowOffset[1] != 0) {
		float sx = x + d->dropShadowOffset[0], sy = y + d->dropShadowOffset[1];
		if (g >= 0)
			drawButtonText(h, f, g, sx, sy, 0, c->shadow);
		menuDrawTextAligned(f, text, sx + gw, sy, g >= 0 ? 0 : d->alignment, c->scale, c->shadow,
		                    c->outline >> 24 ? c->shadow : kTransparent);
	}
	if (g >= 0)
		drawButtonText(h, f, g, x, y, 0, c->color);
	menuDrawTextAligned(f, text, x + gw, y, g >= 0 ? 0 : d->alignment, c->scale, c->color, c->outline);
}

static void drawControl(const Hud* h, const CtlSet* s, int i, float ox, float oy);
static void drawDetailsDialog(const Hud* h, const CtlSet* s, int det, const char* text, float cx, float cy);

static void drawChildren(const Hud* h, const CtlSet* s, int i, float ox, float oy)
{
	for (int k = i + 1; k < s->count; k++)
		if (s->menu.controls[k].parent == i)
			drawControl(h, s, k, ox, oy);
}

// MenuObject.Render by type: text controls draw what's in them first, the rest themselves first.
static void drawControl(const Hud* h, const CtlSet* s, int i, float ox, float oy)
{
	const HudCtl* c = &s->c[i];
	if (!c->visible)
		return;
	const char* type = s->menu.controls[i].type;
	bool text = !strcmp(type, "MenuTextControl") || !strcmp(type, "FloatTextControl") || !strcmp(type, "DialogControl");
	if (text) {
		drawChildren(h, s, i, ox, oy);
		drawTextControl(h, s, i, ox, oy);
		return;
	}
	if (!strcmp(type, "MenuTitleHeader")) { // (DisplayedTitle: upper case)
		const MenuControlData* d = data(s, i);
		const GameFont* f = fontOf(h, s, i);
		if (f && c->text[0]) {
			char title[sizeof(c->text)];
			snprintf(title, sizeof(title), "%s", c->text);
			for (char* p = title; *p; p++)
				*p = (char)(*p >= 'a' && *p <= 'z' ? *p - 'a' + 'A' : *p);
			menuDrawTitle(f, title, ox + c->x + c->renderOffsetX, oy + c->y, d->alignment, c->scale, menuColor(d->textColor),
			              menuColor(d->textColor2), menuColor(d->innerOutlineColor), menuColor(d->outerOutlineColor));
		}
		drawChildren(h, s, i, ox, oy);
		return;
	}
	if (c->gauge >= 0) {
		gaugeDraw(h, &h->gauges[c->gauge], s, ox + c->x + c->renderOffsetX, oy + c->y);
	} else if (!strcmp(type, "TiledAnimatedObject")) {
		const MenuControlExt* e = ext(s, i);
		const AnimSet* sheet = c->set && e && e->tileOffset[0] == 1 && !c->flipped ? h->env.sheetSet(c->set, c->palette) : NULL;
		// (copies a pixel apart, the boss name's and the survival banners' strips: drawn together, where each copy's
		// place is the first's and t pixels)
		int n = 0;
		float first = floorf(ox + c->x);
		for (; sheet && (float)n < c->repeatX; n++)
			if (floorf(ox + c->x + (float)n) != first + (float)n)
				sheet = NULL;
		if (sheet) {
			animDrawFrameStrip(sheet, 0, animatorFrame(&c->anim), first, floorf(oy + c->y), DEPTH, n, c->animColor);
		} else {
			for (int t = 0; (float)t < c->repeatX; t++)
				drawAnimated(h, c, ox + c->x + (float)t * (e ? e->tileOffset[0] : 0), oy + c->y);
		}
	} else if (c->set) {
		drawAnimated(h, c, ox + c->x + c->renderOffsetX, oy + c->y);
	}
	drawChildren(h, s, i, ox, oy);
}

// ---- Story mode's popups ----

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
// Easing.Sine.EaseInOut
static float sineEaseInOut(float p) { return (float)(-0.5 * (cos(3.14159265358979323846 * (double)p) - 1.0)); }

// MainHUD.ShowChallengeUpdate: the title (its prompt), the challenge's text after it, the badge (Completed or Failed)
// under the text's start, 5 s; the level's start reminder: the title alone in the update colors, 8 s. Sliding up 8 px
// over 0.3 s, fading in over 0.24 s and out over the last 0.16 s.
static void showChallengeUpdate(Hud* h, int kind, const char* text)
{
	if (h->chGroup < 0)
		return;
	bool reminder = kind == CHALLENGE_REMINDER, completed = kind == CHALLENGE_COMPLETED;
	setVisible(h, h->chGroup, true);
	if (h->chTitle >= 0) {
		const uint8_t* c = reminder ? gSettings.challengeTitleColorUpdate
		                 : completed ? gSettings.challengeTitleColorCompleted : gSettings.challengeTitleColorFailed;
		const uint8_t* o = reminder ? gSettings.challengeTitleOutlineColorUpdate
		                 : completed ? gSettings.challengeTitleOutlineColorCompleted
		                             : gSettings.challengeTitleOutlineColorFailed;
		h->hud.c[h->chTitle].color = settingColor(c);
		h->hud.c[h->chTitle].outline = settingColor(o);
	}
	setVisible(h, h->chText, false);
	setVisible(h, h->chBadge, false);
	if (h->chText >= 0 && !reminder && text[0]) {
		const uint8_t* c = completed ? gSettings.challengeDescriptionColorCompleted : gSettings.challengeDescriptionColorFailed;
		const uint8_t* o = completed ? gSettings.challengeDescriptionOutlineColorCompleted
		                             : gSettings.challengeDescriptionOutlineColorFailed;
		h->hud.c[h->chText].color = settingColor(c);
		h->hud.c[h->chText].outline = settingColor(o);
		snprintf(h->hud.c[h->chText].text, sizeof(h->hud.c[0].text), "%s", text);
		setVisible(h, h->chText, true);
	}
	if (h->chBadge >= 0 && !reminder) {
		setAnim(&h->hud.c[h->chBadge], completed ? "Completed" : "Failed");
		setVisible(h, h->chBadge, true);
	}
	h->chTimer = reminder ? 8.0f : 5.0f;
	h->chAnimTimer = 0;
}

void hudChallengeUpdate(Hud* h, bool completed, const char* text)
{
	if (!h || !h->ok)
		return;
	if (h->chTimer > 0) { // (_challengeUpdateQueue)
		if (h->chQueued < (int)(sizeof(h->chQueue) / sizeof(h->chQueue[0]))) {
			h->chQueue[h->chQueued].completed = completed;
			snprintf(h->chQueue[h->chQueued].text, sizeof(h->chQueue[0].text), "%s", text);
			h->chQueued++;
		}
		return;
	}
	showChallengeUpdate(h, completed ? CHALLENGE_COMPLETED : CHALLENGE_FAILED, text);
}

static void tickChallengeUpdate(Hud* h, float dt)
{
	if (!(h->chTimer > 0) || h->chGroup < 0)
		return;
	h->chTimer -= dt;
	h->chAnimTimer += dt;
	float dy = sineEaseInOut(1.0f - clamp01(h->chAnimTimer / 0.3f)) * 8.0f;
	float a = clamp01(h->chAnimTimer / 0.24f) * clamp01(h->chTimer / 0.16f);
	const Menu* m = &h->hud.menu;
	if (h->chTitle >= 0) {
		h->hud.c[h->chTitle].y = m->controls[h->chTitle].y + dy;
		h->hud.c[h->chTitle].color = withAlpha(h->hud.c[h->chTitle].color | 0xFF000000, a);
		h->hud.c[h->chTitle].outline = withAlpha(h->hud.c[h->chTitle].outline | 0xFF000000, a);
		h->hud.c[h->chTitle].shadow = withAlpha(h->hud.c[h->chTitle].shadow | 0xFF000000, a);
	}
	if (h->chText >= 0 && h->hud.c[h->chText].visible) { // (the title's width to its "]" (its button) on, 20 px
		                                                     // more; the badge 8 px right of the text's start less 20,
		                                                     // 4 px up)
		float tw = 0;
		if (h->chTitle >= 0 && !strncmp(h->hud.c[h->chTitle].text, "[action=", 8)) {
			int g = buttonGlyph(h, h->hud.c[h->chTitle].text);
			tw = h->glyphs[g].ok ? (float)h->glyphs[g].w : 0;
		}
		h->hud.c[h->chText].x = (h->chTitle >= 0 ? h->hud.c[h->chTitle].x : 0) + tw + 20.0f;
		h->hud.c[h->chText].y = m->controls[h->chText].y + dy;
		h->hud.c[h->chText].color = withAlpha(h->hud.c[h->chText].color | 0xFF000000, a);
		h->hud.c[h->chText].outline = withAlpha(h->hud.c[h->chText].outline | 0xFF000000, a);
		h->hud.c[h->chText].shadow = withAlpha(h->hud.c[h->chText].shadow | 0xFF000000, a);
	}
	if (h->chBadge >= 0 && h->hud.c[h->chBadge].visible) {
		if (h->chText >= 0) {
			h->hud.c[h->chBadge].x = h->hud.c[h->chText].x + 8.0f - 20.0f;
			h->hud.c[h->chBadge].y = h->hud.c[h->chText].y - 4.0f;
		}
		h->hud.c[h->chBadge].animColor = withAlpha(0xFFFFFFFF, a);
	}
	if (h->hud.c[h->chBadge >= 0 ? h->chBadge : 0].set && h->chBadge >= 0)
		animatorTick(&h->hud.c[h->chBadge].anim, dt);
	if (h->chTimer <= 0) {
		setVisible(h, h->chGroup, false);
		if (h->chQueued > 0) {
			bool completed = h->chQueue[0].completed;
			char text[96];
			snprintf(text, sizeof(text), "%s", h->chQueue[0].text);
			memmove(&h->chQueue[0], &h->chQueue[1], (size_t)(--h->chQueued) * sizeof(h->chQueue[0]));
			showChallengeUpdate(h, completed, text);
		}
	}
}

// MainHUD.GetCurrentPowerLevelUpShownTime: shorter with more queued
static float powerLevelUpShownTime(const Hud* h) { return h->plQueued > 3 ? 1.0f : h->plQueued > 1 ? 2.5f : 5.0f; }

// The power level up's portrait of the character
static void portraitPath(const char* character, char* path, size_t size)
{
	snprintf(path, size, "anim/Menu/LevelComplete/%s/%s.anm", character, character);
}

// MainHUD.ShowPowerLevelUp: the stripe, its title, the reward's description and details, the character's portrait
static void showPowerLevelUp(Hud* h, const char* character, int palette, const char* desc, const char* details)
{
	if (h->plStripe < 0)
		return;
	setVisible(h, h->plStripe, true);
	if (h->plPlayer >= 0) {
		HudCtl* c = &h->hud.c[h->plPlayer];
		char path[96], anim[40];
		portraitPath(character, path, sizeof(path));
		snprintf(anim, sizeof(anim), "%sportrait", character);
		c->set = character[0] ? h->env.dataSet(path) : NULL;
		c->palette = gForceClassicPalette ? 1 : palette; // (StaticForceClassicPalette: the classic row)
		if (c->set) {
			animatorInit(&c->anim, c->set);
			setAnim(c, anim);
		}
		setVisible(h, h->plPlayer, c->set != NULL);
	}
	if (h->plDesc >= 0)
		snprintf(h->hud.c[h->plDesc].text, sizeof(h->hud.c[0].text), "%s", desc);
	if (h->plDetails >= 0) {
		snprintf(h->hud.c[h->plDetails].text, sizeof(h->hud.c[0].text), "%s", details);
		setVisible(h, h->plDetails, details[0] != 0);
	}
	setVisible(h, h->plDesc, true);
	h->plTimer = powerLevelUpShownTime(h);
	h->plAnimTimer = 0;
	if (gPlaySoundHook) // (PowerLevelUpSound: each popup as it shows, a queued one too)
		gPlaySoundHook(gSettings.powerLevelUpSound);
}

bool gForceClassicPalette; // (SettingsSaveGame.StaticForceClassicPalette: the options')

void hudPowerLevelUp(Hud* h, const char* character, int palette, const char* description, const char* details)
{
	if (!h || !h->ok)
		return;
	if (h->plStripe >= 0 && h->hud.c[h->plStripe].visible) { // (_powerLevelUpQueue)
		if (h->plQueued < (int)(sizeof(h->plQueue) / sizeof(h->plQueue[0]))) {
			snprintf(h->plQueue[h->plQueued].character, sizeof(h->plQueue[0].character), "%s", character);
			h->plQueue[h->plQueued].palette = palette;
			snprintf(h->plQueue[h->plQueued].desc, sizeof(h->plQueue[0].desc), "%s", description);
			snprintf(h->plQueue[h->plQueued].details, sizeof(h->plQueue[0].details), "%s", details);
			h->plQueued++;
		}
		return;
	}
	showPowerLevelUp(h, character, palette, description, details);
}

void hudPreloadPowerLevelUp(Hud* h, const char* character, int palette)
{
	if (!h || !h->ok || !h->env.story || !character[0] || h->plPlayer < 0)
		return;
	char path[96];
	portraitPath(character, path, sizeof(path));
	const AnimSet* set = h->env.dataSet(path);
	if (set)
		h->env.preload(set, gForceClassicPalette ? 1 : palette);
}

bool hudPowerLevelUpShownAfter(const Hud* h, float dt)
{
	if (!h || !h->ok || h->plStripe < 0 || !h->hud.c[h->plStripe].visible)
		return false;
	if (!(h->plTimer > 0)) // (tickPowerLevelUp leaves it as it is)
		return true;
	float t = h->plTimer - dt;
	return t > 0 || h->plQueued > 0;
}

static void tickPowerLevelUp(Hud* h, float dt)
{
	if (!(h->plTimer > 0) || h->plStripe < 0)
		return;
	h->plTimer -= dt;
	h->plAnimTimer += dt;
	float dy = sineEaseInOut(1.0f - clamp01(h->plAnimTimer / 0.3f)) * 8.0f;
	float a = clamp01(h->plAnimTimer / 0.24f) * clamp01(h->plTimer / 0.16f);
	const Menu* m = &h->hud.menu;
	int parts[5] = { h->plStripe, h->plTitle, h->plDesc, h->plDetails, h->plPlayer };
	for (int k = 0; k < 5; k++) {
		int i = parts[k];
		if (i < 0)
			continue;
		HudCtl* c = &h->hud.c[i];
		c->y = m->controls[i].y + dy;
		c->color = withAlpha(menuColor(m->controls[i].textColor), a);
		c->outline = withAlpha(menuColor(m->controls[i].outlineColor), a);
		c->animColor = withAlpha(0xFFFFFFFF, a);
	}
	if (h->plTimer <= 0) {
		setVisible(h, h->plStripe, false);
		if (h->plQueued > 0) {
			typeof(h->plQueue[0]) q = h->plQueue[0];
			memmove(&h->plQueue[0], &h->plQueue[1], (size_t)(--h->plQueued) * sizeof(h->plQueue[0]));
			showPowerLevelUp(h, q.character, q.palette, q.desc, q.details);
		}
	}
}

void hudRoomChanged(Hud* h)
{
	if (!h || !h->ok)
		return;
	h->chTimer = h->chAnimTimer = 0;
	h->chQueued = 0;
	setVisible(h, h->chGroup, false);
	h->plTimer = h->plAnimTimer = 0;
	h->plQueued = 0;
	setVisible(h, h->plStripe, false);
	h->reminderShown = false;
	// (the room's own MainHUD got no boss messages before its focus: no boss bars, as the stage's Reset left them)
	hideBossBars(h);
}

void hudPausedTick(Hud* h, bool pausedState, float dt)
{
	if (!h || !h->ok)
		return;
	if (pausedState && !h->inPausedState && h->chTimer > 0.5f) { // (StatePaused's constructor)
		h->chAnimTimer += h->chTimer - 0.5f;
		h->chTimer = 0.5f;
	}
	h->inPausedState = pausedState;
	tickChallengeUpdate(h, dt);
	tickPowerLevelUp(h, dt);
}

void hudDraw(Hud* h, Scene* s, Player* pl)
{
	(void)s;
	(void)pl;
	if (!h || !h->ok)
		return;
	const CtlSet* hs = &h->hud;
	// Story mode's popups: the power level up's on the game screen, centered (its details a dialog's lines, drawn
	// after it); the challenge's at the 3DS screen's bottom left (the game's is at its own)
	if (h->plStripe >= 0) {
		const float px = (float)(SCREEN_W - HUD_W) / 2, py = (float)(SCREEN_H - HUD_H) / 2;
		HudCtl* det = h->plDetails >= 0 ? (HudCtl*)&hs->c[h->plDetails] : NULL;
		bool detShown = det && det->visible;
		if (det)
			det->visible = false;
		drawControl(h, hs, h->plStripe, px, py);
		if (det)
			det->visible = detShown;
		if (detShown && hs->c[h->plStripe].visible)
			drawDetailsDialog(h, hs, h->plDetails, det->text, px, py);
	}
	if (h->chGroup >= 0)
		drawControl(h, hs, h->chGroup, 0, (float)(SCREEN_H - HUD_H));
	// The panel: the screen's top left (the game's is there too)
	if (h->panel >= 0)
		drawControl(h, hs, h->panel, 0, 0);
	// The boss bars: the game screen's bottom, centered (its middle on the 3DS screen's)
	for (int b = 0; b < 2; b++)
		if (h->boss[b].name >= 0)
			drawControl(h, hs, h->boss[b].name, (float)(SCREEN_W - HUD_W) / 2, (float)(SCREEN_H - HUD_H));
}

void hudDrawTop(Hud* h)
{
	if (!h || !h->ok)
		return;
	// The balloon minigame's title and count down: the game screen's, centered
	if (h->balloonTitle >= 0)
		drawControl(h, &h->hud, h->balloonTitle, (float)(SCREEN_W - HUD_W) / 2, (float)(SCREEN_H - HUD_H) / 2);
}

void hudPanelStart(Hud* h, Player* pl)
{
	hudStart(h, NULL, pl);
	hudCoopStart(h);
}

void hudCoopStart(Hud* h)
{
	if (!h || !h->ok)
		return;
	// (the co-op overlays over the player: its revive bubble, the reviver's button and gauge)
	static const char* const kCoop[3] = { "ButtonLB", "FillGaugeEmpty", "FillGaugeFull" };
	for (int k = 0; k < 3; k++)
		if (!h->glyphs[5 + k].ok)
			loadGlyph(h, 5 + k, kCoop[k]);
	h->reviveSet = h->env.dataSet("anim/HUD/Revive/Revive.anm");
	if (h->reviveSet) {
		h->env.preload(h->reviveSet, 0);
		animatorInit(&h->revive, h->reviveSet);
		int a = animFind(h->reviveSet, "Revivebubble");
		if (a >= 0)
			animatorSetAnim(&h->revive, a);
	}
	h->reviveShown = false;
}

void hudPanelLeave(Hud* h)
{
	if (!h || !h->ok)
		return;
	h->panelGone = true;
	h->panelState = 0;
	setVisible(h, h->panel, false);
}

void hudPanelRejoin(Hud* h)
{
	if (h)
		h->panelGone = false;
}

// CharacterSelectionPanel.UpdateCharacterSelection (the game's mode): the hero's panel (PlayerHUD/<it>'s Panel<it>) and
// palette square in that palette row, its short name
static void panelShowHero(Hud* h, const char* internalName, const char* shortName, int palette)
{
	char path[96], anim[48], lower[32];
	lowerCopy(lower, sizeof(lower), internalName);
	snprintf(path, sizeof(path), "anim/HUD/PlayerHUD/%s/%s.anm", internalName, internalName);
	const AnimSet* set = h->env.dataSet(path); // (the one loaded for that path: the control's already if it's this)
	int ctls[2] = { h->characterPanel, h->paletteSquare };
	snprintf(anim, sizeof(anim), "Panel%s", lower);
	const char* anims[2] = { anim, "Palettesquare" };
	for (int i = 0; i < 2; i++) {
		if (ctls[i] < 0)
			continue;
		HudCtl* c = &h->hud.c[ctls[i]];
		if (!c->set || c->set != set) { // (AnimationPath: the hero's set, its start animation)
			loadAnim(h, c, path, anims[i], palette);
		} else if (c->palette != palette) { // (CurrentAnimationTextureID: its row only)
			c->palette = palette;
			h->env.preload(set, palette);
		}
	}
	if (h->characterName >= 0)
		snprintf(h->hud.c[h->characterName].text, sizeof(h->hud.c[0].text), "%s", shortName);
}

// StateContinue's and StateGameOver's destructors: the character's panel back, theirs gone
static void panelLeaveOut(Hud* h)
{
	if (h->panelState != 5 && h->panelState != 6)
		return;
	setVisible(h, h->characterPanel, true);
	setVisible(h, h->continuePanel, false);
	setVisible(h, h->gameOver, false);
}

void hudPanelContinue(Hud* h, int state, bool yes, int remaining)
{
	if (!h || !h->ok || h->panelGone || (state != 5 && state != 6))
		return;
	if (h->panelState != state) {
		panelLeaveOut(h);
		// (StateContinue's / StateGameOver's constructor: the panel to join's and the character's hidden, theirs shown)
		setVisible(h, h->pressToJoin, false);
		setVisible(h, h->characterPanel, false);
		setVisible(h, state == 6 ? h->continuePanel : h->gameOver, true);
		h->panelState = state;
	}
	if (state != 6)
		return;
	// (StateContinue's tick: the continues left; ContinueSelection's arrows)
	if (h->continueValue >= 0)
		snprintf(h->hud.c[h->continueValue].text, sizeof(h->hud.c[0].text), "%d", remaining);
	setVisible(h, h->continueYesArrow, yes);
	setVisible(h, h->continueNoArrow, !yes);
}

void hudPanelPick(Hud* h, const char* internalName, const char* shortName, int palette, bool paletteArrows, bool picked)
{
	if (!h || !h->ok)
		return;
	panelLeaveOut(h); // (from StateContinue: UseContinue)
	h->panelGone = false;
	h->panelState = picked ? 3 : 1;
	// (StateSelectCharacter's / StateWaitForPlayerSpawn's constructor: the hero's panel, no life bar, score or lives;
	// picking: the arrows, the palette's too unless the classic one's forced)
	setVisible(h, h->pressToJoin, false);
	setVisible(h, h->group, true);
	setVisible(h, h->hp, false);
	setVisible(h, h->hpLow, false);
	setVisible(h, h->mutationHP, false);
	setVisible(h, h->mutationHPLow, false);
	h->lifeBarVisible = false;
	setVisible(h, h->score, false);
	setVisible(h, h->lives, false);
	setVisible(h, h->livesLost, false);
	h->livesLostActive = false;
	setVisible(h, h->livesIcon, false);
	setVisible(h, h->specialInfinite, false);
	for (int k = 0; k < 3; k++)
		setVisible(h, h->special[k], false);
	setVisible(h, h->specialCount, false);
	setVisible(h, h->arrowLeft, !picked);
	setVisible(h, h->arrowsPalette, !picked && paletteArrows);
	setVisible(h, h->paletteSquare, !picked && paletteArrows);
	panelShowHero(h, internalName, shortName, palette);
}

void hudPanelInScene(Hud* h, bool in)
{
	if (h && h->ok && h->panelState == 3 && in)
		h->panelState = 0; // (StateWaitForPlayerSpawn's tick: its player in the scene, ready at this tick)
}

int hudPanelState(const Hud* h) { return h && h->ok ? h->panelState : 0; }

void hudPanelSkipStatAnimations(Hud* h)
{
	if (h)
		h->skipStatAnimations = true;
}

void hudPanelTick(Hud* h, Player* pl, float x, float y, float dt)
{
	if (!h || !h->ok || !pl)
		return;
	panelTick(h, pl, x, y, dt);
	// (Player.Tick's: its revive bubble, reset as it shows, held while it's being revived; the 1-UP)
	if (h->reviveSet && pl->reviveAnimVisible) {
		if (!h->reviveShown)
			animatorReset(&h->revive);
		h->revive.paused = pl->reviveAnimPaused;
		animatorTick(&h->revive, dt);
	}
	h->reviveShown = pl->reviveAnimVisible;
	if (h->oneUpSet && pl->hudOneUpTimer > 0)
		animatorTick(&h->oneUp, dt);
}

void hudPanelDraw(Hud* h, float ox, float oy)
{
	if (!h || !h->ok || h->panel < 0 || h->panelState == 0)
		return;
	drawControl(h, &h->hud, h->panel, ox, oy);
}

bool hudPanelZone(const Hud* h, float* x, float* y, float* w, float* hh)
{
	if (!h || !h->ok || h->characterPanel < 0)
		return false;
	const HudCtl* c = &h->hud.c[h->characterPanel];
	if (!c->set)
		return false;
	// (AnimatedObjectControl.GetSelectionZone: its frame's rectangle where it is; 10 x 10 for a narrower one)
	const TanmFrame* f = &c->set->frames[animatorFrame(&c->anim)];
	*x = c->x + (float)f->rectX;
	*y = c->y + (float)f->rectY;
	*w = f->rectW <= 2 ? 10 : (float)f->rectW;
	*hh = f->rectW <= 2 ? 10 : (float)f->rectH;
	return true;
}

// The score popups' colors (Player.SCORE_POPUP_COLORS)
static const u32 kScorePopupColors[4] = { 0xFF3FFBFF, 0xFFFE9E27, 0xFFFFFFFF, 0xFFAF0808 };
// The infinite ninja power popup's colors, its countdown's the first (Player.INFINITE_NINJA_POPUP_COLORS)
static const u32 kInfiniteNinjaPopupColors[3] = { 0xFF51FFFC, 0xFF51CFFF, 0xFF091CFF };

// Renderer.WrapString: lines broken at the last space before the text gets wider than `width`.
#define WRAP_LINE_SIZE 96 // (a survival perk's description has lines of up to about 75 characters)
static int wrapText(const GameFont* f, const char* text, int width, char lines[][WRAP_LINE_SIZE], int maxLines)
{
	int n = 0, start = 0, lastSpace = 0, len = (int)strlen(text);
	char buf[WRAP_LINE_SIZE];
	for (int i = 0; i < len && n < maxLines - 1; i++) {
		char c = text[i];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			lastSpace = i;
			continue;
		}
		snprintf(buf, sizeof(buf), "%.*s", i + 1 - start, text + start);
		if (fontMeasureWidth(f, buf) > (float)width && lastSpace - start > 0) {
			snprintf(lines[n++], WRAP_LINE_SIZE, "%.*s", lastSpace - start, text + start);
			start = lastSpace + 1;
		}
	}
	snprintf(lines[n++], WRAP_LINE_SIZE, "%s", text + (start < len ? start : len));
	return n;
}

// The same with GameFont's [action=...] codes: the line so far as wide as MeasureString counts it within the whole text
// (a code's button its glyph's width)
static int wrapRichText(const Hud* h, const GameFont* f, const char* text, int width, char lines[][WRAP_LINE_SIZE],
                        int maxLines)
{
	int n = 0, start = 0, lastSpace = 0, len = (int)strlen(text);
	for (int i = 0; i < len && n < maxLines - 1; i++) {
		char c = text[i];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			lastSpace = i;
			continue;
		}
		if (richWidth(h, f, text, start, i + 1) > (float)width && lastSpace - start > 0) {
			snprintf(lines[n++], WRAP_LINE_SIZE, "%.*s", lastSpace - start, text + start);
			start = lastSpace + 1;
		}
	}
	snprintf(lines[n++], WRAP_LINE_SIZE, "%s", text + (start < len ? start : len));
	return n;
}

// GameFont.Render of a line with its codes, centered on x (its MeasureString width): the letters in the text's color
// and outline, an [action=...] code's button in its place (drawButtonText: as the HUD's prompts draw it)
static void drawRichLine(const Hud* h, const GameFont* f, const char* line, float x, float y, u32 color, u32 outline)
{
	int len = (int)strlen(line);
	float left = x - ceilf(richWidth(h, f, line, 0, len) * 0.5f);
	int run = 0;
	for (int i = 0; i <= len; i++) {
		int n = i < len ? actionCodeAt(line, i) : -1;
		if (i < len && n < 0)
			continue;
		if (i > run) { // (the letters before it)
			char buf[WRAP_LINE_SIZE];
			snprintf(buf, sizeof(buf), "%.*s", i - run, line + run);
			menuDrawTextAligned(f, buf, left, y, 0, 1, color, outline);
			left += runWidth(f, line, run, i);
		}
		if (i == len)
			break;
		int g = buttonGlyph(h, line + i);
		drawButtonText(h, f, g, left, y, 0, color);
		left += h->glyphs[g].ok ? (float)h->glyphs[g].w : 0;
		i += n;
		run = i + 1;
	}
}

// A popup's details (the power level up's, the survival perk's: a DialogControl, its text all shown, ResetText's
// GoToEndOfBlock): its box 460 px of the original's 480 and so 380 of the 3DS's 400, its lines no wider, each centered
// in it (CenterText), 16 px apart (LineOffset), upper case, an [action=...] code the port's button; on the game screen
// at (cx, cy)
static void drawDetailsDialog(const Hud* h, const CtlSet* s, int det, const char* text, float cx, float cy)
{
	const HudCtl* c = &s->c[det];
	const GameFont* f = fontOf(h, s, det);
	if (!f || !text[0])
		return;
	char upper[192];
	snprintf(upper, sizeof(upper), "%s", text);
	for (char* p = upper; *p; p++)
		*p = (char)toupper((unsigned char)*p);
	char lines[6][WRAP_LINE_SIZE];
	int n = 0;
	for (char* part = upper; part && n < 6;) {
		char* nl = strchr(part, '\n');
		if (nl)
			*nl = 0;
		n += wrapRichText(h, f, part, 380, lines + n, 6 - n);
		part = nl ? nl + 1 : NULL;
	}
	for (int k = 0; k < n; k++)
		drawRichLine(h, f, lines[k], cx + c->x + 230, cy + c->y + 16.0f * (float)k, c->color, c->outline);
}

void hudDrawOverlay(Hud* h, Scene* s, Player* pl, float drawX, float drawY)
{
	(void)s;
	if (!h || !h->ok || !pl || !pl->c.obj.active)
		return;
	float px = pl->c.obj.pos.x - drawX, py = pl->c.obj.pos.y - pl->c.obj.pos.z - drawY; // (Position.To2D)
	const float spawnIDOffset[2] = { 0, -62 };
	if (playerHasControl(pl)) {
		// The spawn ID bubble, its first 3 seconds in control (not the How To Play's players'): the underlay and the
		// "P1" flashing
		if (pl->hudSpawnIDShowTimer > 0 && pl->hudSpawnIDShowTimer <= 3 && !pl->htp.active && h->spawnIDSet) {
			const AnimSet* sheet = h->env.sheetSet(h->spawnIDSet, 0);
			bool flash = fmodf(pl->hudSpawnIDShowTimer, 0.4f) < 0.2f;
			u32 base = settingColor(pl->pf->infoSpawnIDBaseColor), fl = settingColor(pl->pf->infoSpawnIDFlashColor);
			u32 c1 = flash ? base : kBlack, c2 = flash ? fl : base;
			char overlay[32]; // (its number: "Bubbleoverlayp" + PlayerID + 1)
			snprintf(overlay, sizeof(overlay), "Bubbleoverlayp%d", pl->playerId + 1);
			const char* anims[3] = { "Bubbleunderlay", "Bubbleframe", overlay };
			u32 colors[3] = { c1, kWhite, c2 };
			float x = px + (pl->c.obj.flipped ? -spawnIDOffset[0] : spawnIDOffset[0]), y = py + spawnIDOffset[1];
			for (int k = 0; k < 3 && sheet; k++) {
				int a = animFind(h->spawnIDSet, anims[k]);
				if (a >= 0)
					animDrawFrameColored(sheet, 0, h->spawnIDSet->anims[a].firstFrame, floorf(x), floorf(y), DEPTH, false,
					                     -1, colors[k]);
			}
		}
	}
	// A downed player's revive bubble (co-op: not in a cutscene nor waiting for the game's load; nor, survival's,
	// sucked into its portal)
	if (pl->reviveAnimVisible && h->reviveSet && pl->c.state != PLAYER_STATE_WAIT_FOR_GAME_LOAD &&
	    pl->c.state != PLAYER_STATE_CUTSCENE) {
		const AnimSet* sheet = h->env.sheetSet(h->reviveSet, 0);
		if (sheet)
			animDrawFrame(sheet, 0, animatorFrame(&h->revive), floorf(px + pl->pf->reviveAnimOffset[0]),
			              floorf(py + pl->pf->reviveAnimOffset[1]), DEPTH, false);
	}
	// The score popups: rising and cycling colors (infinite ninja power's its own, blinking in its first color once
	// it's risen)
	const GameFont* nutshell = h->fonts[0];
	for (int i = 0; i < pl->scorePopupCount && nutshell; i++) {
		float t = 0.8f - pl->scorePopups[i].timer;
		float k = t / 0.5f;
		k = k < 0 ? 0 : k > 1 ? 1 : k;
		bool infinite = pl->scorePopups[i].type == 1;
		int step = (int)(t / 0.05f);
		u32 color = infinite ? kInfiniteNinjaPopupColors[step % 3] : kScorePopupColors[step % 4];
		if (infinite && t >= 0.6f) {
			if (!(fmodf(t - 0.5f - 0.1f, 0.1f) < 0.05f))
				continue;
			color = kInfiniteNinjaPopupColors[0];
		}
		char lines[4][WRAP_LINE_SIZE];
		int lineCount = wrapText(nutshell, pl->scorePopups[i].text, 65, lines, 4);
		float x = px + spawnIDOffset[0];
		float y = py + spawnIDOffset[1] - k * 12 - (12 * (float)lineCount - 1);
		for (int l = 0; l < lineCount; l++, y += 12)
			menuDrawTextAligned(nutshell, lines[l], x, y, 1, 1, color, kBlack);
	}
	// Infinite ninja power's seconds left, once its popup's gone: blinking under 2 seconds, faster under 1
	bool infinitePopup = false;
	for (int i = 0; i < pl->scorePopupCount; i++)
		infinitePopup |= pl->scorePopups[i].type == 1;
	for (int i = 0; i < pl->statusEffectCount && nutshell && !infinitePopup; i++) {
		if (pl->statusEffects[i].type != PLAYER_STATUS_INFINITE_NINJA_POWER || !pl->statusEffects[i].timed)
			continue;
		float left = pl->statusEffects[i].timeRemaining;
		int seconds = (int)ceilf(left);
		bool on = left < 1 ? fmodf(left, 0.1f) < 0.05f : left < 2 ? fmodf(left, 0.48f) < 0.24f : true;
		if (on && seconds > 0) {
			char text[12];
			snprintf(text, sizeof(text), "%d", seconds);
			menuDrawTextAligned(nutshell, text, px + spawnIDOffset[0], py + spawnIDOffset[1] - 12, 1, 1,
			                    kInfiniteNinjaPopupColors[0], kBlack);
		}
	}
	// The 1-UP: rising, blinking out
	if (pl->hudOneUpTimer > 0 && h->oneUpSet) {
		bool on = pl->hudOneUpTimer < 0.3f ? fmodf(pl->hudOneUpTimer, 0.1f) < 0.05f : true;
		if (on) {
			float k = (0.8f - pl->hudOneUpTimer) / 0.3f;
			k = k < 0 ? 0 : k > 1 ? 1 : k;
			const AnimSet* sheet = h->env.sheetSet(h->oneUpSet, 0);
			if (sheet)
				animDrawFrame(sheet, 0, animatorFrame(&h->oneUp), floorf(px + spawnIDOffset[0]),
				              floorf(py + spawnIDOffset[1] - k * 16), DEPTH, false);
		}
	}
	// A reviver's ReviveInstigator (co-op): its button (CheerUpRevive's, L) and under it, while it holds it, its gauge
	// (GaugeBar: the background, then the bar's region as full as the hold)
	if (pl->showReviveInstigatorHUD) {
		float gx = px + pl->pf->reviveInstigatorHUDOffset[0], gy = py + pl->pf->reviveInstigatorHUDOffset[1];
		if (pl->reviveInstigatorTimer > 0 && h->glyphs[6].ok && h->glyphs[7].ok) {
			float hold = gSettings.reviveInstigatorHoldDuration;
			float ratio = hold > 0 ? fminf(pl->reviveInstigatorTimer / hold, 1) : 1;
			drawGlyphPart(h, 6, h->glyphs[6].w, gx + 6, gy + 24);
			drawGlyphPart(h, 7, (int)ceilf(18.0f * ratio), gx + 6 + 1, gy + 24 + 1);
		}
		drawButtonText(h, h->fonts[1], 5, gx + 16, gy + 16, 1, kWhite);
	}
	// Player.RenderOverlay: the button mash prompt (ButtonMashHUDOffset)
	if (pl->buttonMashVisible && h->buttonMashSet) {
		const AnimSet* sheet = h->env.sheetSet(h->buttonMashSet, 0);
		if (sheet)
			animDrawFrame(sheet, 0, animatorFrame(&h->buttonMash), floorf(px - 1), floorf(py - 64), DEPTH, false);
	}
	// The grab reaction's prompt, and the special attack reminder
	if (pl->showGrabReactionHUD && h->grab.count > 0) {
		CtlSet* g = &h->grab;
		placeControl(g, 0, px + (-16), py + (-82)); // (GrabReactionHUDOffset)
		drawControl(h, g, 0, 0, 0);
	}
	if (pl->showSpecialAttackReminderHUD && h->reminder.count > 0) {
		CtlSet* r = &h->reminder;
		placeControl(r, 0, px + gSettings.specialAttackReminderHUDOffset[0], py + gSettings.specialAttackReminderHUDOffset[1]);
		drawControl(h, r, 0, 0, 0);
	}
}

// ---- Survival: MainHUD's survival part (HudEnv.survival), what survival.c's SurvivalHud has it show ----

#define SV_MAX_STRINGS 96
static struct { const char* id; const char* text; } gSvStr[SV_MAX_STRINGS];
static int gSvStrCount;

// menu/SurvivalStrings.txt (tools/pack_frontend.py: id, text; line breaks written "\n"), parsed in place
static void svLoadStrings(Hud* h)
{
	size_t size;
	char* raw = dataReadFile("menu/SurvivalStrings.txt", &size);
	if (!raw)
		return;
	char* t = realloc(raw, size + 1);
	if (!t) {
		free(raw);
		return;
	}
	t[size] = 0;
	h->svStrings = t;
	gSvStrCount = 0;
	for (char* line = t; *line && gSvStrCount < SV_MAX_STRINGS;) {
		char* end = strchr(line, '\n');
		if (end)
			*end = 0;
		char* tab = strchr(line, '\t');
		if (tab) {
			*tab = 0;
			char* w = tab + 1;
			for (char* r = tab + 1; *r; r++) {
				if (r[0] == '\\' && r[1] == 'n') {
					*w++ = '\n';
					r++;
				} else if (*r != '\r') {
					*w++ = *r;
				}
			}
			*w = 0;
			gSvStr[gSvStrCount].id = line;
			gSvStr[gSvStrCount++].text = tab + 1;
		}
		if (!end)
			break;
		line = end + 1;
	}
}

static const char* svStr(const char* id)
{
	for (int i = 0; i < gSvStrCount; i++)
		if (!strcmp(gSvStr[i].id, id))
			return gSvStr[i].text;
	return "";
}

// The perks' status effects' names (Player.StatusEffectTypes from Vampire, 3)
static const char* const kSvPerkNames[8] = { "Vampire", "Brute", "AllIn", "Trickster", "UltraRad", "Chef", "Rush", "Healthier" };
// SurvivalInfo.ArenaModifier's names (from FasterEnemies, 1)
static const char* const kSvModifierNames[6] = { "FasterEnemies", "ExplodingEnemies", "LowGravity", "BouncingEnemies",
                                                 "MissileAttacks", "StrongWinds" };

static void svTextSet(Hud* h, int ctl, const char* text)
{
	if (ctl >= 0)
		snprintf(h->hud.c[ctl].text, sizeof(h->hud.c[0].text), "%s", text);
}

// A survival message's outline made ready for its fades (its text as svDrawTitle draws it: in capitals; text NULL: the
// control's own), when it's drawn at scale 1 (the outline's quick way)
static void svPrepareTitle(Hud* h, int i, const char* text)
{
	const CtlSet* s = &h->hud;
	if (i < 0 || s->c[i].scale != 1)
		return;
	const GameFont* f = fontOf(h, s, i);
	char title[sizeof(s->c[0].text)];
	snprintf(title, sizeof(title), "%s", text ? text : s->c[i].text);
	for (char* p = title; *p; p++)
		*p = (char)toupper((unsigned char)*p);
	if (f && title[0])
		fontPrepareTitleOutline(f, title);
}

void hudSurvivalStart(Hud* h, Survival* sm)
{
	if (!h || !h->ok || !h->env.survival || h->svGroup < 0)
		return;
	if (!h->svStrings)
		svLoadStrings(h);
	if (!h->svWindow.ok) { // (Menu\Window\WindowNinePatch: tools/pack_buttons.py's)
		size_t size;
		uint16_t* wh = dataReadFile("menu/WindowNinePatch.btn", &size);
		if (wh && size >= 4 && dataLoadTexture("menu/WindowNinePatch.t3x", &h->svWindow.tex)) {
			h->svWindow.w = wh[0];
			h->svWindow.h = wh[1];
			h->svWindow.ok = true;
		}
		free(wh);
	}
	CtlSet* s = &h->hud;
	int g = h->svGroup;
	h->svShards = find(h, "SurvivalShardsGroup", g);
	h->svShardsLeft = find(h, "SurvivalShardsLeftSide", h->svShards);
	h->svShardsIcon = find(h, "SurvivalShardsIcon", h->svShards);
	h->svShardsGauge = find(h, "SurvivalShardsGaugeBar", h->svShards);
	h->svShardsCount = find(h, "SurvivalShardsCount", h->svShards);
	h->svPerkGroup = find(h, "SurvivalPerkGroup", g);
	h->svPerkGauge = find(h, "SurvivalPerkGaugeBar", h->svPerkGroup);
	h->svPerkIcon = find(h, "SurvivalPerkIcon", h->svPerkGroup);
	h->svGo = find(h, "GoMessage", g);
	h->svAwesome = find(h, "AwesomeMessage", g);
	h->svDimension = find(h, "DimensionsMessage", g);
	h->svCrystal = find(h, "CrystalAcquiredMessage", g);
	h->svLevel = find(h, "ChallengeLevelIncreasedMessage", g);
	h->svVoteTimer = find(h, "VoteTimer", g);
	h->svModGroup = find(h, "ArenaModifierGroup", g);
	h->svModName = find(h, "ArenaModifierName", h->svModGroup);
	h->svModBG = find(h, "ArenaModifierBG", h->svModGroup);
	h->svModBGLeft = find(h, "ArenaModifierBGLeft", h->svModGroup);
	h->svModBGRight = find(h, "ArenaModifierBGRight", h->svModGroup);
	h->svModWarnLeft = find(h, "ArenaModifierWarningLeft", h->svModGroup);
	h->svModWarnRight = find(h, "ArenaModifierWarningRight", h->svModGroup);
	h->svReturnHome = find(h, "SurvivalReturnHome", g);
	h->svReturnHomeText = find(h, "SurvivalReturnHomeText", g);
	h->svTravelDeeper = find(h, "SurvivalTravelDeeper", g);
	h->svTravelDeeperText = find(h, "SurvivalTravelDeeperText", g);
	h->svPerkTitle = find(h, "SurvivalPerkTitle", h->svPerkStripe);
	h->svPerkDesc = find(h, "SurvivalPerkDesc", h->svPerkStripe);
	h->svPerkDetails = find(h, "SurvivalPerkDetails", h->svPerkStripe);
	h->svCollapseHole = find(h, "SurvivalPortalCollapseHole", h->svCollapse);
	h->svCollapseOverlay = find(h, "SurvivalPortalCollapseOverlay", h->svCollapse);
	// MainHUD.Init / Reset: the survival parts hidden
	const int hidden[] = { h->svGo, h->svAwesome, h->svDimension, h->svCrystal, h->svLevel, h->svVoteTimer, h->svShards,
	                       h->svPerkGroup, h->svModGroup, h->svPerkStripe, h->svReturnHome, h->svReturnHomeText,
	                       h->svTravelDeeper, h->svTravelDeeperText };
	for (unsigned k = 0; k < sizeof(hidden) / sizeof(hidden[0]); k++)
		setVisible(h, hidden[k], false);
	h->svShardsLeftX0 = h->svShardsLeft >= 0 ? s->c[h->svShardsLeft].x : 0;
	h->svDimensionY0 = h->svDimension >= 0 ? s->c[h->svDimension].y : 0;
	h->svPerkTitleY0 = h->svPerkTitle >= 0 ? s->c[h->svPerkTitle].y : 0;
	h->svPerkDescY0 = h->svPerkDesc >= 0 ? s->c[h->svPerkDesc].y : 0;
	h->svPerkDetailsY0 = h->svPerkDetails >= 0 ? s->c[h->svPerkDetails].y : 0;
	h->svPerkStripeY0 = h->svPerkStripe >= 0 ? s->c[h->svPerkStripe].y : 0;
	memset(h->svTitle, 0, sizeof(h->svTitle));
	h->svDimensionTimer = 0;
	h->svModShown = MODIFIER_NONE;
	h->svPerkIconPerk = -1;
	h->svPerkWasVisible = h->svCrystalWasAcquired = h->svCollapseWas = h->svPerkPopupWas = false;
	h->svVoteWas = false;
	h->svVoteLast = -1000;
	h->svVoteFxTimer = 1;
	h->svPerkRatio = 0;
	h->svPerkDetailsText[0] = 0;
	svTextSet(h, h->svPerkTitle, svStr("mnuPerkReward"));
	// The reward shards (their own controls: HUD/SurvivalRewards/Crystal's Crystalshard, every palette: the flash's and
	// the dimensions')
	h->svCrystalSet = h->env.dataSet("anim/HUD/SurvivalRewards/Crystal/Crystal.anm");
	if (h->svCrystalSet) {
		int rows = h->svCrystalSet->hdr->paletteRows > 0 ? h->svCrystalSet->hdr->paletteRows : 1;
		for (int r = 0; r < rows; r++)
			h->env.preload(h->svCrystalSet, r);
		int a = animFind(h->svCrystalSet, "Crystalshard");
		for (int i = 0; i < SURVIVAL_REWARD_SHARDS; i++) {
			animatorInit(&h->svShard[i], h->svCrystalSet);
			if (a >= 0)
				animatorSetAnim(&h->svShard[i], a);
		}
	}
	// (the counter's icon and the perk icon in every palette they're drawn in)
	if (h->svShardsIcon >= 0 && s->c[h->svShardsIcon].set) {
		const AnimSet* is = s->c[h->svShardsIcon].set;
		for (int r = 0; r < (is->hdr->paletteRows > 0 ? is->hdr->paletteRows : 1); r++)
			h->env.preload(is, r);
	}
	Gauge* sg = gaugeOf(h, h->svShardsGauge);
	if (sg && sg->set)
		for (int r = 0; r < (sg->set->hdr->paletteRows > 0 ? sg->set->hdr->paletteRows : 1); r++)
			h->env.preload(sg->set, r);
	// (the messages that fade, their outlines made now, behind the load: the dimension's name, crystal acquired,
	// challenge level increased)
	char id[48];
	snprintf(id, sizeof(id), "mnuDimension%s",
	         sm && sm->info && sm->info->currentDimension >= 0 ? sm->info->dims[sm->info->currentDimension].name : "");
	svPrepareTitle(h, h->svDimension, svStr(id));
	svPrepareTitle(h, h->svCrystal, NULL);
	svPrepareTitle(h, h->svLevel, NULL);
}

// A palette row: AnimationTextureIDMax for -1
static int svRow(const AnimSet* set, int row)
{
	if (row >= 0 || !set)
		return row < 0 ? 0 : row;
	return set->hdr->paletteRows > 0 ? set->hdr->paletteRows - 1 : 0;
}

// MenuTitleHeader.FadeIn / FadeOut (an alpha from its timer) and its Tick
static void svTitleFade(Hud* h, int k, bool fadeIn)
{
	h->svTitle[k].duration = 0.5f;
	h->svTitle[k].timer = 0.5f;
	h->svTitle[k].dir = fadeIn ? 1 : -1;
}

static float svTitleAlpha(const Hud* h, int k)
{
	if (!h->svTitle[k].dir || !(h->svTitle[k].duration > 0))
		return 1;
	float v = h->svTitle[k].dir > 0 ? 1 - h->svTitle[k].timer / h->svTitle[k].duration
	                                 : h->svTitle[k].timer / h->svTitle[k].duration;
	return v < 0 ? 0 : v > 1 ? 1 : v;
}

// A message shown or hidden, faded in or out as its flags change (Toggle...Message, Fade...Message)
static void svMessage(Hud* h, int k, int ctl, bool shown, bool fadeIn, float dt)
{
	if (shown && !h->svTitle[k].shownWas) {
		setVisible(h, ctl, true);
		h->svTitle[k].dir = 0;
		h->svTitle[k].timer = 0;
		if (k == 0)
			h->svDimensionTimer = 0;
	} else if (!shown && h->svTitle[k].shownWas) {
		setVisible(h, ctl, false);
	}
	if (fadeIn != h->svTitle[k].fadeWas && shown)
		svTitleFade(h, k, fadeIn);
	h->svTitle[k].shownWas = shown;
	h->svTitle[k].fadeWas = fadeIn;
	if (h->svTitle[k].timer > 0) {
		h->svTitle[k].timer -= dt;
		if (h->svTitle[k].timer <= 0) {
			if (h->svTitle[k].dir < 0)
				setVisible(h, ctl, false);
			h->svTitle[k].dir = 0;
		}
	}
}

void hudSurvivalTick(Hud* h, Survival* sm, float dt)
{
	if (!h || !h->ok || !h->env.survival || h->svGroup < 0)
		return;
	CtlSet* s = &h->hud;
	SurvivalHud* sh = &sm->hud;
	// The vote timer (ToggleVoteTimer: shown or not, its effect stopped; SetVoteTimer: the seconds left rounded up, a
	// pulse from 1.5 to 2.5 times its size (the less time left, the more) down to its own at each new number)
	if (h->svVoteTimer >= 0) {
		if (sh->voteTimerVisible != h->svVoteWas) {
			h->svVoteWas = sh->voteTimerVisible;
			h->svVoteLast = -1000;
			h->svVoteFxTimer = 1;
			s->c[h->svVoteTimer].scale = 1;
			setVisible(h, h->svVoteTimer, sh->voteTimerVisible);
		}
		if (sh->voteTimerVisible) {
			int num = (int)(sh->voteTimer + 0.99f);
			if (num >= 0)
				snprintf(s->c[h->svVoteTimer].text, sizeof(s->c[0].text), "%d", num);
			else
				setVisible(h, h->svVoteTimer, false);
			if (num != h->svVoteLast) {
				float r = sh->voteTimerRatio < 0 ? 0 : sh->voteTimerRatio > 1 ? 1 : sh->voteTimerRatio;
				h->svVoteFxStartScale = 1.5f + (1 - r) * 1.0f;
				h->svVoteFxTimer = 0;
				h->svVoteLast = num;
			}
		}
		if (h->svVoteFxTimer < 0.24f) { // (the effect's tick: Sine.EaseIn of its progress over 0.8 of it)
			h->svVoteFxTimer += dt;
			float sp = h->svVoteFxTimer / 0.24f / 0.8f;
			sp = sp < 0 ? 0 : sp > 1 ? 1 : sp;
			s->c[h->svVoteTimer].scale = h->svVoteFxStartScale + (1 - h->svVoteFxStartScale) * (sinf(sp * 1.5707964f - 1.5707964f) + 1);
		}
	}
	// ToggleSurvivalInfo: the counter (its icon and gauge in the dimension's crystal palette), the perk's
	setVisible(h, h->svShards, sh->showShards && !sh->hidden);
	int crystal = survivalCrystalPalette(sm->info);
	Gauge* sg = gaugeOf(h, h->svShardsGauge);
	if (sg) {
		sg->barPalette = crystal;
		float ratio = sh->countMax > 0 ? (float)sh->countShown / (float)sh->countMax : 0;
		if (ratio != sg->target)
			gaugeSetRatio(sg, ratio, 0);
		sg->bgVisible = sg->barVisible = true;
	}
	if (h->svShardsCount >= 0)
		snprintf(s->c[h->svShardsCount].text, sizeof(s->c[0].text), "%d/%d", sh->countShown, sh->countMax);
	if (h->svShardsLeft >= 0) // (SetCrystalShardsCount: the counter's left side's group where survival.c put it)
		moveControl(s, h->svShardsLeft, sh->leftSideX - s->c[h->svShardsLeft].x, 0);
	if (h->svShardsIcon >= 0) {
		HudCtl* ic = &s->c[h->svShardsIcon];
		ic->visible = sh->shardsIconVisible;
		ic->x = sh->shardsIcon.x;
		ic->y = sh->shardsIcon.y;
		ic->palette = svRow(ic->set, sh->shardsIconPalette);
		if (sh->crystalAcquired != h->svCrystalWasAcquired) { // (SetCrystalAcquired)
			const char* n = sm->info->currentDimension >= 0 ? sm->info->dims[sm->info->currentDimension].name : "";
			const char* a = !sh->crystalAcquired ? "Crystalshard" : !strcmp(n, "Future") ? "Crystalfuture"
			              : !strcmp(n, "Usagi") ? "Crystaledo" : !strcmp(n, "Gaming") ? "Crystalgaming"
			              : !strcmp(n, "Comics") ? "Crystalcomic" : !strcmp(n, "Aftermath") ? "Crystalaftermath"
			              : "Crystalprehistoric";
			setAnim(ic, a);
			h->svCrystalWasAcquired = sh->crystalAcquired;
		}
	}
	// The perk's gauge and icon (SetPerk, HidePerk, UnsetPerk)
	setVisible(h, h->svPerkGroup, sh->showPerk && sh->perkVisible && !sh->hidden);
	Gauge* pg = gaugeOf(h, h->svPerkGauge);
	if (sh->perkVisible && (!h->svPerkWasVisible || sh->perkRatio != h->svPerkRatio || sh->perk != h->svPerkIconPerk)) {
		if (h->svPerkIcon >= 0 && sh->perk >= 3 && sh->perk < 11) {
			char a[24];
			snprintf(a, sizeof(a), "Perk%s", kSvPerkNames[sh->perk - 3]);
			for (char* q = a + 4; *q; q++)
				*q = (char)tolower((unsigned char)*q);
			setAnim(&s->c[h->svPerkIcon], a);
		}
		if (pg) {
			gaugeSetRatio(pg, sh->perkRatioFrom, 0);
			gaugeSetRatio(pg, sh->perkRatio, 0.25f);
		}
		h->svPerkIconPerk = sh->perk;
		h->svPerkRatio = sh->perkRatio;
	} else if (!sh->perkVisible && h->svPerkWasVisible && pg && sh->perkRatio == 0) {
		gaugeSetRatio(pg, 0, 0);
	}
	h->svPerkWasVisible = sh->perkVisible;
	// The messages
	setVisible(h, h->svGo, sh->goMessage);
	setVisible(h, h->svAwesome, sh->awesomeMessage);
	if (sh->dimensionMessage && !h->svTitle[0].shownWas && h->svDimension >= 0 && sm->info->currentDimension >= 0) {
		char id[48];
		snprintf(id, sizeof(id), "mnuDimension%s", sm->info->dims[sm->info->currentDimension].name);
		svTextSet(h, h->svDimension, svStr(id));
	}
	svMessage(h, 0, h->svDimension, sh->dimensionMessage, sh->dimensionNameFadeIn, dt);
	svMessage(h, 1, h->svCrystal, sh->crystalAcquiredMessage, sh->crystalAcquiredFadeIn, dt);
	svMessage(h, 2, h->svLevel, sh->levelIncreasedMessage, sh->levelIncreasedFadeIn, dt);
	if (h->svDimension >= 0 && s->c[h->svDimension].visible) { // (TickDimensionName: it settles 8 px up)
		h->svDimensionTimer += dt;
		float t = h->svDimensionTimer / 0.3f;
		t = t < 0 ? 0 : t > 1 ? 1 : t;
		s->c[h->svDimension].y = h->svDimensionY0 + sineEaseInOut(1 - t) * 8.0f;
	}
	// The arena's modifier (ShowSurvivalArenaModifier: its name's background as wide as the name, centered)
	if (sh->modifierShown != h->svModShown) {
		h->svModShown = sh->modifierShown;
		bool shown = sh->modifierShown > MODIFIER_NONE && sh->modifierShown < MODIFIER_COUNT;
		setVisible(h, h->svModGroup, shown);
		if (shown && h->svModName >= 0) {
			char id[48];
			snprintf(id, sizeof(id), "mnu%s", kSvModifierNames[sh->modifierShown - 1]);
			svTextSet(h, h->svModName, svStr(id));
			const GameFont* f = fontOf(h, s, h->svModName);
			char upper[sizeof(s->c[0].text)];
			snprintf(upper, sizeof(upper), "%s", s->c[h->svModName].text);
			for (char* q = upper; *q; q++)
				*q = (char)toupper((unsigned char)*q);
			float w = f ? fontMeasureWidth(f, upper) : 0;
			if (h->svModBG >= 0) {
				HudCtl* bg = &s->c[h->svModBG];
				bg->repeatX = w + 2;
				placeControl(s, h->svModBG, (float)(int)(((float)HUD_W - bg->repeatX) / 2), bg->y);
				float lw = (float)tipWidth(h, h->svModBGLeft);
				if (h->svModBGLeft >= 0)
					placeControl(s, h->svModBGLeft, bg->x - lw, s->c[h->svModBGLeft].y);
				if (h->svModBGRight >= 0)
					placeControl(s, h->svModBGRight, bg->x + bg->repeatX, s->c[h->svModBGRight].y);
				if (h->svModWarnLeft >= 0) {
					placeControl(s, h->svModWarnLeft, s->c[h->svModBGLeft].x - 10, s->c[h->svModWarnLeft].y);
					animatorReplay(&s->c[h->svModWarnLeft].anim);
				}
				if (h->svModWarnRight >= 0) {
					placeControl(s, h->svModWarnRight, s->c[h->svModBGRight].x + 14, s->c[h->svModWarnRight].y);
					animatorReplay(&s->c[h->svModWarnRight].anim);
				}
			}
		}
	}
	// The dimension control panel's labels (ToggleDimensionalPortals: each frame as wide as its text)
	bool portals = sh->dimensionalPortals;
	setVisible(h, h->svReturnHome, portals);
	setVisible(h, h->svReturnHomeText, portals);
	setVisible(h, h->svTravelDeeper, portals);
	setVisible(h, h->svTravelDeeperText, portals);
	// The perk's popup (ShowSurvivalPerk, TickSurvivalPerk: in from 8 px down, faded in and out)
	bool popup = sh->perkTimer > 0;
	if (popup && !h->svPerkPopupWas && sh->perkPopup >= 3 && sh->perkPopup < 11) {
		const char* name = kSvPerkNames[sh->perkPopup - 3];
		char id[48];
		snprintf(id, sizeof(id), "mnuPerk%s", name);
		svTextSet(h, h->svPerkDesc, svStr(id));
		snprintf(id, sizeof(id), "mnuPerk%sDesc", name);
		const char* fmt = svStr(id);
		char num[16];
		snprintf(num, sizeof(num), "%d", (int)sm->data->perkDurations[sh->perkPopup - 3].v);
		// (string.Format's {0}: the perk's duration)
		char* o = h->svPerkDetailsText;
		size_t left = sizeof(h->svPerkDetailsText) - 1;
		for (const char* q = fmt; *q && left > 0; q++) {
			if (!strncmp(q, "{0}", 3)) {
				size_t n = strlen(num) < left ? strlen(num) : left;
				memcpy(o, num, n);
				o += n;
				left -= n;
				q += 2;
			} else {
				*o++ = *q;
				left--;
			}
		}
		*o = 0;
	}
	h->svPerkPopupWas = popup;
	setVisible(h, h->svPerkStripe, popup);
	if (popup) {
		float t = sh->perkAnimateTimer / 0.3f;
		t = t < 0 ? 0 : t > 1 ? 1 : t;
		float dy = sineEaseInOut(1 - t) * 8.0f;
		float a = clamp01(sh->perkAnimateTimer / 0.24f) * clamp01(sh->perkTimer / 0.16f);
		if (h->svPerkStripe >= 0) {
			s->c[h->svPerkStripe].y = h->svPerkStripeY0 + dy;
			s->c[h->svPerkStripe].animColor = withAlpha(kWhite, a);
		}
		const int texts[3] = { h->svPerkTitle, h->svPerkDesc, h->svPerkDetails };
		const float y0[3] = { h->svPerkTitleY0, h->svPerkDescY0, h->svPerkDetailsY0 };
		for (int k = 0; k < 3; k++)
			if (texts[k] >= 0) {
				s->c[texts[k]].y = y0[k] + dy;
				s->c[texts[k]].color = withAlpha(menuColor(data(s, texts[k])->textColor), a);
				s->c[texts[k]].outline = withAlpha(menuColor(data(s, texts[k])->outlineColor), a);
			}
	}
	// The reward shards: their animation (the white flash's row first, then the dimension's)
	for (int i = 0; i < SURVIVAL_REWARD_SHARDS; i++)
		if (sh->shards[i].visible && h->svCrystalSet)
			animatorTick(&h->svShard[i], dt);
	// The survival controls' animations and gauges (GameMenu.Tick: the shown ones; the panel's tick did the rest only
	// while the panel's up)
	const int groups[2] = { h->svGroup, h->svPerkStripe };
	for (int gi = 0; gi < 2; gi++) {
		int top = groups[gi];
		if (top < 0 || !s->c[top].visible)
			continue;
		for (int i = top; i < s->count; i++) {
			if (i != top && !menuIsInside(&s->menu, i, top))
				continue;
			bool shown = true;
			for (int k = i; k >= 0 && k != top; k = s->menu.controls[k].parent)
				if (!s->c[k].visible)
					shown = false;
			if (!shown || h->panelState == 4)
				continue; // (the panel's tick ticks the HUD's shown controls once it's up)
			if (s->c[i].set)
				animatorTick(&s->c[i].anim, dt);
			if (s->c[i].gauge >= 0)
				gaugeTick(&h->gauges[s->c[i].gauge], dt);
		}
	}
}

// The portals' labels' window (Menu/Window/WindowNinePatch, StretchMiddle): `m` px corners over (x, y, w, hh)
static void svWindowPart(const Hud* h, float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh)
{
	if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
		return;
	const C3D_Tex* t = &h->svWindow.tex;
	Tex3DS_SubTexture sub = {
		.width = (u16)sw, .height = (u16)sh,
		.left = sx / t->width, .right = (sx + sw) / t->width,
		.top = 1.0f - sy / t->height, .bottom = 1.0f - (sy + sh) / t->height,
	};
	C2D_Image img = { (C3D_Tex*)t, &sub };
	C2D_DrawImageAt(img, floorf(dx), floorf(dy), DEPTH, NULL, dw / sw, dh / sh);
}

static void svNinePatch(const Hud* h, float m, float x, float y, float w, float hh)
{
	float tw = (float)h->svWindow.w - 2 * m, th = (float)h->svWindow.h - 2 * m, cw = w - 2 * m, ch = hh - 2 * m;
	float sx[3] = { 0, m, m + tw }, sw[3] = { m, tw, m }, dx[3] = { x, x + m, x + m + cw }, dw[3] = { m, cw, m };
	float sy[3] = { 0, m, m + th }, sh[3] = { m, th, m }, dy[3] = { y, y + m, y + m + ch }, dh[3] = { m, ch, m };
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			svWindowPart(h, sx[c], sy[r], sw[c], sh[r], dx[c], dy[r], dw[c], dh[r]);
}

// A shard or the spinning icon on the 3DS screen: where the arena is ((wx, wy): the camera frame's top left there) as
// it leaves its portal, where the counter is ((ex, ey): the bottom right corner's) as it comes in
static void svBlend(float x, float y, float homeX, float homeY, float wx, float wy, float ex, float ey, float* ox,
                    float* oy)
{
	float d = sqrtf((x - homeX) * (x - homeX) + (y - homeY) * (y - homeY));
	float t = 1 - d / 200.0f;
	t = t < 0 ? 0 : t > 1 ? 1 : t;
	*ox = wx + (ex - wx) * t;
	*oy = wy + (ey - wy) * t;
}

// The survival HUD on the 3DS screen: the counter and its icon at the bottom right corner, the perk's gauge at the
// bottom left, the boss bars (hudDraw's), the messages and popups centered on the game screen, the portals' labels
// and the flying shards where the arena is
// One of the survival messages (MenuTitleHeaders: their fades' alpha): Go, Awesome, the dimension's name, crystal
// acquired, challenge level increased
static void svDrawTitle(Hud* h, int k, float cx, float cy)
{
	const CtlSet* s = &h->hud;
	const int titles[5] = { h->svGo, h->svAwesome, h->svDimension, h->svCrystal, h->svLevel };
	int i = titles[k];
	if (i < 0 || !s->c[i].visible)
		return;
	float a = k >= 2 ? svTitleAlpha(h, k - 2) : 1;
	const MenuControlData* d = data(s, i);
	const GameFont* f = fontOf(h, s, i);
	if (!f || !s->c[i].text[0] || a <= 0)
		return;
	char title[sizeof(s->c[0].text)];
	snprintf(title, sizeof(title), "%s", s->c[i].text);
	for (char* p = title; *p; p++)
		*p = (char)toupper((unsigned char)*p);
	menuDrawTitle(f, title, cx + s->c[i].x, cy + s->c[i].y, d->alignment, s->c[i].scale,
	              withAlpha(menuColor(d->textColor), a), withAlpha(menuColor(d->textColor2), a),
	              withAlpha(menuColor(d->innerOutlineColor), a), withAlpha(menuColor(d->outerOutlineColor), a));
}

void hudSurvivalDrawOverFade(Hud* h, const Survival* sm)
{
	if (!h || !h->ok || !h->env.survival || h->svGroup < 0 || sm->hud.hidden)
		return;
	const float cx = (float)(SCREEN_W - HUD_W) / 2, cy = (float)(SCREEN_H - HUD_H) / 2;
	svDrawTitle(h, 3, cx, cy); // (crystal acquired)
	svDrawTitle(h, 4, cx, cy); // (challenge level increased)
}

void hudSurvivalDraw(Hud* h, const Survival* sm, float ox, float oy)
{
	if (!h || !h->ok || !h->env.survival || h->svGroup < 0 || sm->hud.hidden)
		return;
	const CtlSet* s = &h->hud;
	const SurvivalHud* sh = &sm->hud;
	const float ex = (float)(SCREEN_W - HUD_W), ey = (float)(SCREEN_H - HUD_H); // (the bottom right corner's)
	const float cx = ex / 2, cy = ey / 2;                                         // (the game screen centered)
	// The counter (its icon drawn on its own: it flies about in the crystal spin)
	if (h->svShards >= 0 && s->c[h->svShards].visible) {
		HudCtl* ic = h->svShardsIcon >= 0 ? (HudCtl*)&s->c[h->svShardsIcon] : NULL;
		bool iconShown = ic && ic->visible;
		if (ic)
			ic->visible = false;
		drawControl(h, s, h->svShards, ex, ey);
		if (ic)
			ic->visible = iconShown;
		if (iconShown && ic->set) {
			float bx = ex, by = ey;
			if (sh->spinActive)
				svBlend(ic->x, ic->y, sm->data->hudShardsIcon[0], sm->data->hudShardsIcon[1], ox, oy, ex, ey, &bx, &by);
			drawAnimated(h, ic, bx + ic->x, by + ic->y);
		}
	}
	if (h->svPerkGroup >= 0 && s->c[h->svPerkGroup].visible)
		drawControl(h, s, h->svPerkGroup, 0, ey);
	if (h->svModGroup >= 0 && s->c[h->svModGroup].visible)
		drawControl(h, s, h->svModGroup, cx, ey);
	// The messages (MenuTitleHeaders: their fades' alpha) and the perk's popup, on the centered game screen
	for (int k = 0; k < 5; k++)
		svDrawTitle(h, k, cx, cy);
	if (h->svVoteTimer >= 0 && s->c[h->svVoteTimer].visible && s->c[h->svVoteTimer].text[0]) { // (the vote timer)
		const MenuControlData* d = data(s, h->svVoteTimer);
		const GameFont* f = fontOf(h, s, h->svVoteTimer);
		if (f)
			menuDrawTitle(f, s->c[h->svVoteTimer].text, cx + s->c[h->svVoteTimer].x, cy + s->c[h->svVoteTimer].y,
			              d->alignment, s->c[h->svVoteTimer].scale, menuColor(d->textColor), menuColor(d->textColor2),
			              menuColor(d->innerOutlineColor), menuColor(d->outerOutlineColor));
	}
	if (h->svPerkStripe >= 0 && s->c[h->svPerkStripe].visible) {
		HudCtl* det = h->svPerkDetails >= 0 ? (HudCtl*)&s->c[h->svPerkDetails] : NULL;
		bool detShown = det && det->visible;
		if (det)
			det->visible = false; // (the details: a dialog's lines, drawn below)
		drawControl(h, s, h->svPerkStripe, cx, cy);
		if (det)
			det->visible = detShown;
		if (detShown)
			drawDetailsDialog(h, s, h->svPerkDetails, h->svPerkDetailsText, cx, cy);
	}
	// The dimension control panel's labels over its portals (the arena's place on the 3DS screen), each in a window
	// as wide as its text
	const int labels[2][2] = { { h->svReturnHome, h->svReturnHomeText }, { h->svTravelDeeper, h->svTravelDeeperText } };
	for (int k = 0; k < 2; k++) {
		int frame = labels[k][0], text = labels[k][1];
		if (frame < 0 || text < 0 || !s->c[frame].visible)
			continue;
		const GameFont* f = fontOf(h, s, text);
		char upper[sizeof(s->c[0].text)];
		snprintf(upper, sizeof(upper), "%s", s->c[text].text);
		for (char* p = upper; *p; p++)
			*p = (char)toupper((unsigned char)*p);
		float w = (f ? (float)(int)fontMeasureWidth(f, upper) : 0) + 16;
		float fx = s->c[text].x - w * 0.5f, fy = s->c[frame].y, fh = (float)data(s, frame)->box[3];
		if (h->svWindow.ok)
			svNinePatch(h, 8, ox + fx, oy + fy, w, fh > 0 ? fh : 22);
		drawControl(h, s, text, ox, oy);
	}
	// The crystal shards flying in (their own controls: in the flash's row, then the dimension's)
	for (int i = 0; i < SURVIVAL_REWARD_SHARDS && h->svCrystalSet; i++) {
		if (!sh->shards[i].visible)
			continue;
		const AnimSet* sheet = h->env.sheetSet(h->svCrystalSet, svRow(h->svCrystalSet, sh->shards[i].palette));
		float bx, by;
		svBlend(sh->shards[i].x, sh->shards[i].y, sh->shardsIcon.x, sh->shardsIcon.y, ox, oy, ex, ey, &bx, &by);
		if (sheet)
			animDrawFrame(sheet, 0, animatorFrame(&h->svShard[i]), floorf(bx + sh->shards[i].x), floorf(by + sh->shards[i].y),
			              DEPTH, false);
	}
	// ...and their arrivals' sparkles (FX\Revive's)
	for (int i = 0; i < SURVIVAL_REWARD_SHARDS && sh->reviveSet; i++) {
		if (!sh->shards[i].vfxVisible)
			continue;
		const AnimSet* sheet = h->env.sheetSet(sh->reviveSet, 0);
		if (sheet)
			animDrawFrame(sheet, 0, animatorFrame(&sh->shards[i].vfx), floorf(ex + sh->shards[i].vfxX),
			              floorf(ey + sh->shards[i].vfxY), DEPTH, false);
	}
}

// The game over's portal collapse (SurvivalPortalCollapseGroup: the HUD menu's last control, so over all of it, the
// panels and boss bars too; its black hole ends over the whole screen and stays there through the context's fade)
void hudSurvivalDrawCollapse(Hud* h, const Survival* sm)
{
	if (!h || !h->ok || !h->env.survival || h->svGroup < 0 || sm->hud.hidden || !sm->hud.collapseActive)
		return;
	const CtlSet* s = &h->hud;
	const SurvivalHud* sh = &sm->hud;
	const float cx = (float)(SCREEN_W - HUD_W) / 2, cy = (float)(SCREEN_H - HUD_H) / 2; // (the game screen centered)
	const Animator* parts[2] = { &sh->collapseHole, &sh->collapseOverlay };
	const int ctls[2] = { h->svCollapseHole, h->svCollapseOverlay };
	for (int k = 0; k < 2; k++) {
		if (!parts[k]->set || !parts[k]->visible || ctls[k] < 0)
			continue;
		const MenuControlExt* e = ext(s, ctls[k]);
		const AnimSet* sheet = h->env.sheetSet(parts[k]->set, e ? e->palette : 0);
		if (sheet) // (its RenderOffset: the camera's shake)
			animDrawFrame(sheet, 0, animatorFrame(parts[k]), floorf(cx + s->c[ctls[k]].x - sm->s->shakeOffsetX),
			              floorf(cy + s->c[ctls[k]].y - sm->s->shakeOffsetY), DEPTH, false);
	}
}
