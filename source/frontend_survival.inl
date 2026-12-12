// ---- Survival's screens (frontend.c's, included at its end): the crystal collection over the main menu
// (CrystalCollectionMenu), the dimension skip after the character select (DimensionSkipMenu), the run's results
// (SurvivalResultsMenu, with its UnlockBanners) ----

static ButtonGlyph gSvWindow;  // Menu/Window/WindowNinePatch (the screens' NinePatchControls)
static bool        gSvWindowKept; // (...loaded with the menus: kept by svScreenClose)
static float*      gSvRatio;   // (the screen's AnimatedGaugeBars: each control's ratio)
static float*      gSvBoxW;    // (a NinePatchControl's width when not its Size's: > 0)
static float*      gSvBoxH;    // (...and its height)
static int*        gSvBarRow;  // (...its bar's palette row; 0: its own)
static FeMenu*     gSvMenu;    // (the screen they're for)

// The crystal animation and palette of SurvivalCrystals[index] (the dimension numbered index + 1:
// SurvivalInfo.GetCrystalAnimation / GetCrystalPalette)
static const char* svDimName(int index)
{
	for (int i = 0; i < gSurvDimCount; i++)
		if (gSurvDims[i].number == index + 1)
			return gSurvDims[i].name;
	return "";
}

static const char* svCrystalAnim(const char* n)
{
	return !strcmp(n, "Future") ? "Crystalfuture" : !strcmp(n, "Usagi") ? "Crystaledo" : !strcmp(n, "Gaming") ? "Crystalgaming"
	     : !strcmp(n, "Comics") ? "Crystalcomic" : !strcmp(n, "Aftermath") ? "Crystalaftermath" : "Crystalprehistoric";
}

static int svCrystalPalette(const char* n)
{
	return !strcmp(n, "Future") ? 1 : !strcmp(n, "Usagi") ? 3 : !strcmp(n, "Gaming") ? 4 : !strcmp(n, "Comics") ? 5
	     : !strcmp(n, "Aftermath") ? 6 : 2;
}

static const FeChar* svChar(const char* internalName)
{
	for (int i = 0; i < gCharCount; i++)
		if (!strcmp(gChars[i].internalName, internalName))
			return &gChars[i];
	return NULL;
}

// A frame of an animation of a control's set (its first: what a still control shows)
static int svFirstFrame(int set, const char* anim)
{
	if (set < 0)
		return -1;
	int a = animFind(&gSets[set].data, anim);
	if (a < 0)
		return -1;
	animLoadAnimSheets(&gSets[set].view, a);
	return (int)gSets[set].data.anims[a].firstFrame;
}

// AnimatedGaugeBar.RenderInner at (x, y): its background (left, the middle repeated over its width, right), then the
// bar up to its ratio (its middle repeated, the last one cut), then its tip; `width` wide (<= 0: its own Width)
static void svGauge(FeMenu* m, int i, float x, float y, int width)
{
	const MenuControlExt* e = m->menu.ext ? &m->menu.ext[i] : NULL;
	if (!e || !e->animPath[0])
		return;
	int s = loadSet(e->animPath, e->palette > 0 ? e->palette : 1);
	int bs = gSvBarRow && gSvBarRow[i] > 0 ? loadSet(e->animPath, gSvBarRow[i]) : s;
	if (s < 0 || bs < 0)
		return;
	float ratio = gSvRatio ? gSvRatio[i] : 1;
	int f[7];
	for (int k = 0; k < 7; k++)
		f[k] = e->gaugeAnims[k][0] ? svFirstFrame(k >= GAUGE_BAR_LEFT ? bs : s, e->gaugeAnims[k]) : -1;
	const AnimSet* v = &gSets[s].view;
	const AnimSet* bv = &gSets[bs].view;
	int w = width > 0 ? width : e->width;
	bool bgLeft = (e->flags & MENU_BG_LEFT) && f[GAUGE_BG_LEFT] >= 0;
	bool bgRight = (e->flags & MENU_BG_RIGHT) && f[GAUGE_BG_RIGHT] >= 0;
	int lw = bgLeft ? v->frames[f[GAUGE_BG_LEFT]].rectW : 0, rw = bgRight ? v->frames[f[GAUGE_BG_RIGHT]].rectW : 0;
	if (bgLeft)
		animDrawFrame(v, 0, (uint32_t)f[GAUGE_BG_LEFT], floorf(x), floorf(y), DEPTH, false);
	if (f[GAUGE_BG_MIDDLE] >= 0) {
		int mw = v->frames[f[GAUGE_BG_MIDDLE]].rectW;
		int n = w - lw - rw;
		for (float px = x + (float)lw; mw > 0 && n > 0; px += (float)mw, n -= mw)
			animDrawFrameColored(v, 0, (uint32_t)f[GAUGE_BG_MIDDLE], floorf(px), floorf(y), DEPTH, false, n < mw ? (float)n : -1,
			                     C2D_Color32(255, 255, 255, 255));
	}
	if (bgRight)
		animDrawFrame(v, 0, (uint32_t)f[GAUGE_BG_RIGHT], floorf(x + (float)(w - rw)), floorf(y), DEPTH, false);
	if (f[GAUGE_BAR] >= 0 && ratio > 0) {
		float full = (float)(w - e->barOffsetWidth * 2) * (ratio > 1 ? 1 : ratio);
		int bw = bv->frames[f[GAUGE_BAR]].rectW;
		for (float drawn = 0; bw > 0 && drawn < full; drawn += (float)bw)
			animDrawFrameColored(bv, 0, (uint32_t)f[GAUGE_BAR], floorf(x + drawn), floorf(y), DEPTH, false,
			                     drawn + (float)bw > full ? (float)(int)(full - drawn) : -1, C2D_Color32(255, 255, 255, 255));
		if (f[GAUGE_BAR_TIP] >= 0 && ratio >= 1)
			animDrawFrame(bv, 0, (uint32_t)f[GAUGE_BAR_TIP], floorf(x + full - 1), floorf(y), DEPTH, false);
	}
}

// The screens' NinePatchControls (their window, its Size) and their gauges and tiled controls
static void svNinePatch(FeMenu* m, int i, float x, float y)
{
	const MenuControlData* d = &m->menu.controls[i];
	float w = gSvBoxW && gSvBoxW[i] > 0 ? gSvBoxW[i] : (float)d->box[2];
	float h = gSvBoxH && gSvBoxH[i] > 0 ? gSvBoxH[i] : (float)d->box[3];
	drawNinePatch(&gSvWindow, 8, x, y, w, h);
}

static bool svDrawControl(FeMenu* m, int i, float x, float y)
{
	const char* type = m->menu.controls[i].type;
	if (!strcmp(type, "AnimatedGaugeBar")) {
		svGauge(m, i, x, y, 0);
		return true;
	}
	if (!strcmp(type, "TiledAnimatedObject") && m->ctl[i].set >= 0) {
		const MenuControlExt* e = m->menu.ext ? &m->menu.ext[i] : NULL;
		float step = e && e->tileOffset[0] > 0 ? e->tileOffset[0] : 1;
		int n = e ? (int)e->repeat[0] : 1;
		const AnimSet* v = &gSets[m->ctl[i].set].view;
		for (int t = 0; t < n; t++)
			animDrawFrameColored(v, 0, animatorFrame(&m->ctl[i].anim), floorf(x + (float)t * step), floorf(y), DEPTH, false, -1,
			                     m->ctl[i].color);
		return true;
	}
	return false;
}

static void svScreenOpen(FeMenu* m)
{
	gSvMenu = m;
	gSvRatio = calloc((size_t)m->count, sizeof(float));
	gSvBarRow = calloc((size_t)m->count, sizeof(int));
	gSvBoxW = calloc((size_t)m->count, sizeof(float));
	gSvBoxH = calloc((size_t)m->count, sizeof(float));
	for (int i = 0; gSvRatio && i < m->count; i++)
		gSvRatio[i] = 1;
	if (!gSvWindow.ok)
		loadGlyph(&gSvWindow, "WindowNinePatch");
	m->drawNinePatch = svNinePatch;
	m->drawControl = svDrawControl;
	m->floatText = true;
}

static void svScreenClose(void)
{
	free(gSvRatio);
	free(gSvBarRow);
	free(gSvBoxW);
	free(gSvBoxH);
	gSvRatio = NULL;
	gSvBarRow = NULL;
	gSvBoxW = NULL;
	gSvBoxH = NULL;
	gSvMenu = NULL;
	if (!gSvWindowKept)
		freeGlyph(&gSvWindow);
}

static void svText(FeMenu* m, int i, const char* text)
{
	if (i >= 0)
		snprintf(m->ctl[i].text, sizeof(m->ctl[0].text), "%s", text);
}

// SurvivalResultsMenu.SetProgressionCrystalsCount / SetProgressionCrystalsCountMax: the right-aligned "have/need" (or
// MAX) nudged left by half its width's difference from the control's first text, so it stays centered; the count's
// width is the one with its last digit a 9 (have/10 then 9), so it doesn't wobble as it counts up
static float gSvCountDefaultW;
static float svCountWidth(const FeMenu* m, int i, const char* text)
{
	const MenuControlData* d = &m->menu.controls[i];
	const GameFont* f = font(d->font);
	return f ? fontMeasureWidth(f, text) * (d->scale > 0 ? d->scale : 1) : 0;
}

static void svCountNudge(FeMenu* m, int i, const char* measured)
{
	if (i >= 0)
		m->ctl[i].dx = -(gSvCountDefaultW - svCountWidth(m, i, measured)) * 0.5f;
}

static void svSetCount(FeMenu* m, int i, int have, int need)
{
	if (i < 0)
		return;
	char text[24];
	if (have > 9)
		snprintf(text, sizeof(text), "%d9/%d", have / 10, need);
	else
		snprintf(text, sizeof(text), "9/%d", need);
	svCountNudge(m, i, text);
	snprintf(text, sizeof(text), "%d/%d", have, need);
	svText(m, i, text);
}

static void svSetCountMax(FeMenu* m, int i)
{
	if (i < 0)
		return;
	svText(m, i, str("mnuMaxShort"));
	svCountNudge(m, i, m->ctl[i].text);
}

// A control's place moved to (x, y) on the game screen (it and what's in it: MenuObject.Position's setter)
static void svPlace(FeMenu* m, int i, float x, float y)
{
	if (i < 0)
		return;
	float dx = x - (m->menu.controls[i].x + m->ctl[i].dx), dy = y - (m->menu.controls[i].y + m->ctl[i].dy);
	for (int k = 0; k < m->count; k++)
		if (k == i || menuIsInside(&m->menu, k, i)) {
			m->ctl[k].dx += dx;
			m->ctl[k].dy += dy;
		}
}

// ...moved by (dx, dy)
static void svMove(FeMenu* m, int i, float dx, float dy)
{
	if (i >= 0)
		svPlace(m, i, m->menu.controls[i].x + m->ctl[i].dx + dx, m->menu.controls[i].y + m->ctl[i].dy + dy);
}

// A hero's crystal level's progress (UpdateWithSelection / CrystalCollectionCharacterSelectionItem.Setup): its count
// text "have/need" (or Max) and its gauge's ratio
static void svLevelProgress(int total, int* level, char* count, size_t size, float* ratio)
{
	*level = survPowerLevel(total);
	int need, have;
	if (survStrict(*level, total, &need, &have)) {
		snprintf(count, size, "%d/%d", have, need);
		*ratio = need > 0 ? (float)have / (float)need : 0;
	} else {
		snprintf(count, size, "%s", str("mnuMaxShort"));
		*ratio = 1;
	}
}

// ---- CrystalCollectionMenu (over the main menu: the unlocked heroes, each one's crystals and power levels) ----

#define SV_HEROES 16
#define SV_LIST_SHOWN 6 // (CharacterList's MaxShownItems)
// The 3DS's layout (tools/mock_screens.py screen_crystals, fit): the list at the screen's left edge, each row with its
// crystals as the game's (CRYSTAL_PITCH apart from CRYSTAL_X, the first's place; its gauge ROW_GAUGE_W wide, not 49);
// the hero's panels narrower, from PANEL_X to PANEL_RIGHT (4 px in from the right edge), what's on them in its place on
// them, the sprite at their top right, the crystal sets' pairs and labels each SET_DX[k] over (evenly spaced), their
// header as far along them as it was; the list's cursor and stripes cut at the panels; the Back prompt at the bottom
// left, off the panels
#define CRYSTALS_PANEL_X       194.0f
#define CRYSTALS_PANEL_RIGHT   396.0f
#define CRYSTALS_ROW_GAUGE_W   40
#define CRYSTALS_CRYSTAL_X     95.0f
#define CRYSTALS_CRYSTAL_PITCH 17.0f
static const float kCrystalsSetDx[3] = { -2, -6, -15 };
#define SV_SPRITE_ROWS 16 // (a player set's palette rows: 12 or 13)
static struct {
	FeMenu* m;
	int     heroes[SV_HEROES], heroCount; // (gChars indices: the unlocked heroes, in the characters' order)
	int     selection, top;
	int     list, listGroup, name, sprite, level, levelIcon, crystals, gauge, levels, levelGroup;
	int     setCrystals[6], setTexts[3], setSquares[3];
	int     arrowUp, arrowDown;
	float   paletteTimer, idleTimer;
	// (CharSprite: the hero's menu copy of its player set (Idle and Idlewait: tools/pack_menu_subsets.py, preloaded
	// with the menus) in each palette its crystals unlock, every row a view sharing the copy's sheets; the whole set
	// read in its place in data without the copies)
	char           spritePath[96];
	const AnimSet* spriteData;  // (the copy's, or spriteOwnData)
	const AnimSet* spriteOwner; // (the view with the sheets: the copy's, or spriteOwnView)
	AnimSet        spriteOwnData, spriteOwnView;
	bool           spriteOwn;
	AnimSet        spriteViews[SV_SPRITE_ROWS];
	bool           spriteViewOk[SV_SPRITE_ROWS];
	Animator       spriteAnim;
	int            spriteRow;
} gCrystals;

static void crystalsFreeSprite(void)
{
	for (int r = 0; r < SV_SPRITE_ROWS; r++)
		if (gCrystals.spriteViewOk[r]) {
			animFreeSheets(&gCrystals.spriteViews[r]); // (a view sharing the owner's sheets: nothing freed)
			gCrystals.spriteViewOk[r] = false;
		}
	if (gCrystals.spriteOwn) {
		animFreeSheets(&gCrystals.spriteOwnView);
		animDataFree(&gCrystals.spriteOwnData);
		gCrystals.spriteOwn = false;
	}
	gCrystals.spriteData = gCrystals.spriteOwner = NULL;
	gCrystals.spritePath[0] = 0;
}

// The hero's set (UpdateWithSelection: CharSprite's AnimationPath): its menu copy, preloaded (pinned here too, as it's
// drawn by hand: freeUnusedSets would free it), else the whole set
static void crystalsLoadSprite(const FeChar* ch)
{
	char path[96];
	snprintf(path, sizeof(path), "anim/Players/%s/%s__Menu.anm", ch->animProject, ch->animProject);
	if (!strcmp(path, gCrystals.spritePath))
		return;
	crystalsFreeSprite();
	int s = loadSet(path, 1);
	if (s >= 0) {
		gSets[s].pinned = true;
		gCrystals.spriteData = &gSets[s].data;
		gCrystals.spriteOwner = &gSets[s].view;
	} else {
		char full[96];
		snprintf(full, sizeof(full), "anim/Players/%s/%s.anm", ch->animProject, ch->animProject);
		size_t size;
		void* blob = dataReadFile(full, &size);
		if (blob && animDataParse(&gCrystals.spriteOwnData, blob, size)) { // (a failed parse frees the blob)
			if (animLoadSheets(&gCrystals.spriteOwnView, &gCrystals.spriteOwnData, 1)) {
				gCrystals.spriteOwn = true;
				gCrystals.spriteData = &gCrystals.spriteOwnData;
				gCrystals.spriteOwner = &gCrystals.spriteOwnView;
			} else {
				animDataFree(&gCrystals.spriteOwnData);
			}
		}
	}
	if (gCrystals.spriteData) {
		snprintf(gCrystals.spritePath, sizeof(gCrystals.spritePath), "%s", path);
		animatorInit(&gCrystals.spriteAnim, gCrystals.spriteData);
	}
}

static const AnimSet* crystalsSpriteView(int row)
{
	if (!gCrystals.spriteData || row < 1 || row >= SV_SPRITE_ROWS)
		return NULL;
	if (!gCrystals.spriteViewOk[row]) {
		if (!animLoadSheetsShared(&gCrystals.spriteViews[row], gCrystals.spriteData, row, gCrystals.spriteOwner))
			return NULL;
		gCrystals.spriteViewOk[row] = true;
	}
	return &gCrystals.spriteViews[row];
}

static void crystalsSpritePlay(const char* anim)
{
	if (!gCrystals.spriteData)
		return;
	int a = animFind(gCrystals.spriteData, anim);
	if (a >= 0)
		animatorSetAnim(&gCrystals.spriteAnim, a);
}

// UpdateWithSelection: the selected hero's name, sprite, level, crystals, power levels, crystal sets
static void crystalsUpdate(void)
{
	FeMenu* m = gCrystals.m;
	if (gCrystals.heroCount <= 0)
		return;
	const FeChar* ch = &gChars[gCrystals.heroes[gCrystals.selection]];
	svText(m, gCrystals.name, ch->fullName);
	// (_characterSprite: the hero's player set, Idle, in its first palette)
	crystalsLoadSprite(ch);
	crystalsSpritePlay("Idle");
	gCrystals.spriteRow = 1;
	const uint8_t* c = saveHeroCrystals(saveGet(), ch->internalName);
	static const uint8_t none[SAVE_SURVIVAL_DIMENSIONS] = { 0 };
	if (!c)
		c = none;
	int total = 0;
	for (int d = 0; d < SAVE_SURVIVAL_DIMENSIONS; d++)
		total += c[d];
	int level;
	char count[32];
	float ratio;
	svLevelProgress(total, &level, count, sizeof(count), &ratio);
	char lv[8];
	snprintf(lv, sizeof(lv), "%d", level);
	svText(m, gCrystals.level, lv);
	svText(m, gCrystals.crystals, count);
	if (gCrystals.gauge >= 0 && gSvRatio)
		gSvRatio[gCrystals.gauge] = ratio;
	if (gCrystals.levelIcon >= 0)
		m->ctl[gCrystals.levelIcon].color = ch->menuColor;
	// (the crystal sets: each crystal's count, the palette a pair unlocks in white when both are there)
	for (int k = 0; k < 6; k++) {
		int i = gCrystals.setCrystals[k];
		if (i < 0)
			continue;
		m->ctl[i].color = c[k] > 0 ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(100, 100, 100, 255);
		m->ctl[i].anim.paused = c[k] <= 0; // (SetupCrystal, pauseIfAcquired false)
	}
	char hudPath[96];
	snprintf(hudPath, sizeof(hudPath), "anim/HUD/PlayerHUD/%s/%s.anm", ch->internalName, ch->internalName);
	for (int k = 0; k < 3; k++) {
		bool got = c[k * 2] > 0 && c[k * 2 + 1] > 0;
		if (gCrystals.setTexts[k] >= 0)
			m->ctl[gCrystals.setTexts[k]].textColor = got ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(128, 128, 128, 255);
		int sq = gCrystals.setSquares[k];
		if (sq >= 0) {
			ctlSetSet(&m->ctl[sq], hudPath, ch->survivalPalettes[k]);
			ctlPlay(&m->ctl[sq], "Palettesquare");
			m->ctl[sq].color = got ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(100, 100, 100, 255);
		}
	}
	gCrystals.paletteTimer = 1.5f;
	gCrystals.idleTimer = 3;
}

// The power levels' list (CharacterLevelGroup's clones, 12 px apart): each one's status and unlock, drawn by hand
static void crystalsDrawLevels(float ox, float oy)
{
	FeMenu* m = gCrystals.m;
	if (gCrystals.levelGroup < 0 || gCrystals.heroCount <= 0)
		return;
	const FeChar* ch = &gChars[gCrystals.heroes[gCrystals.selection]];
	int total = saveHeroCrystalTotal(saveGet(), ch->internalName);
	int st = find(m, "CharacterLevelStatus", gCrystals.levelGroup), ds = find(m, "CharacterLevelDesc", gCrystals.levelGroup);
	int pl = find(m, "CharacterLevelPalette", gCrystals.levelGroup);
	if (st < 0 || ds < 0)
		return;
	const MenuControlData* sd = &m->menu.controls[st];
	const MenuControlData* dd = &m->menu.controls[ds];
	const GameFont* sf = font(sd->font);
	const GameFont* df = font(dd->font);
	float dx = m->ctl[gCrystals.levelGroup].dx, dy = m->ctl[gCrystals.levelGroup].dy;
	// (the descriptions after the longer of Unlocked/Locked, 10 px on; a palette's square first)
	char unlocked[48], locked[48];
	snprintf(unlocked, sizeof(unlocked), "%s", str("mnuRewardUnlocked"));
	snprintf(locked, sizeof(locked), "%s", str("mnuRewardLocked"));
	upper(unlocked);
	upper(locked);
	float wmax = sf ? fmaxf(fontMeasureWidth(sf, unlocked), fontMeasureWidth(sf, locked)) : 0;
	float descX = sd->x + wmax + 10;
	char hudPath[96];
	snprintf(hudPath, sizeof(hudPath), "anim/HUD/PlayerHUD/%s/%s.anm", ch->internalName, ch->internalName);
	for (int k = 0; k < gSurvPowerCount; k++) {
		bool got = total >= gSurvPower[k].crystals;
		u32 color = got ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(128, 128, 128, 255);
		float y = oy + dy + 12.0f * (float)k;
		if (sf)
			menuDrawTextAligned(sf, got ? unlocked : locked, ox + dx + sd->x, y + sd->y, 0, 1, color, menuColor(sd->outlineColor));
		float tx = descX;
		if (gSurvPower[k].type == SURV_UNLOCK_PALETTE && pl >= 0) {
			int row = ch->survivalPalettes[gSurvPower[k].amount - 1];
			int s = loadSet(hudPath, row);
			int fr = svFirstFrame(s, "Palettesquare");
			if (fr >= 0) {
				const AnimSet* v = &gSets[s].view;
				animDrawFrameColored(v, 0, (uint32_t)fr, floorf(ox + dx + descX - (float)v->frames[fr].rectX),
				                     floorf(y + m->menu.controls[pl].y), DEPTH, false, -1, color);
				tx += (float)v->frames[fr].rectW + 3;
			}
		}
		char desc[64];
		snprintf(desc, sizeof(desc), "%s", str(gSurvPower[k].unlocks));
		if (df)
			menuDrawTextAligned(df, desc, ox + dx + tx, y + dd->y, 0, 1, color, menuColor(dd->outlineColor));
	}
}

#define LIST_ROW_DX 0.0f

// One hero's row of the list (CrystalCollectionCharacterSelectionItem: CharacterListItemGroup at its place, 25 px
// apart): its face, level, gauge, then its crystals (Setup's SetupCrystal: paused, white if had, else gray, its count
// up to 99 if there's one), at the 3DS's places (CRYSTALS_*)
static void crystalsDrawRow(int k, float ox, float oy)
{
	FeMenu* m = gCrystals.m;
	int g = find(m, "CharacterListItemGroup", -1);
	if (g < 0)
		return;
	const FeChar* ch = &gChars[gCrystals.heroes[k]];
	int row = k - gCrystals.top;
	float x = ox + m->menu.controls[gCrystals.list].x - m->menu.controls[g].x + LIST_ROW_DX;
	float y = oy + m->menu.controls[gCrystals.list].y + 25.0f * (float)row - m->menu.controls[gCrystals.list].y;
	int total = saveHeroCrystalTotal(saveGet(), ch->internalName);
	int level;
	char count[32];
	float ratio;
	svLevelProgress(total, &level, count, sizeof(count), &ratio);
	// (the row's parts as the menu has them, the face the hero's portrait, the level its)
	int face = find(m, "CharacterListItemHeroFace", g), lv = find(m, "CharacterListItemLevelValue", g);
	int icon = find(m, "CharacterListItemLevelIcon", g), gauge = find(m, "CharacterListItemGauge", g);
	int tip = find(m, "BackgroundTip", g), bg = find(m, "Background", g);
	if (tip >= 0 && m->ctl[tip].set >= 0)
		animDrawFrameColored(&gSets[m->ctl[tip].set].view, 0, animatorFrame(&m->ctl[tip].anim), floorf(x + m->menu.controls[tip].x),
		                     floorf(y + m->menu.controls[tip].y), DEPTH, false, -1, C2D_Color32(255, 255, 255, 255));
	if (bg >= 0)
		svDrawControl(m, bg, x + m->menu.controls[bg].x, y + m->menu.controls[bg].y);
	if (gauge >= 0 && gSvRatio) {
		gSvRatio[gauge] = ratio;
		svGauge(m, gauge, x + m->menu.controls[gauge].x, y + m->menu.controls[gauge].y, CRYSTALS_ROW_GAUGE_W);
	}
	if (icon >= 0 && m->ctl[icon].set >= 0)
		animDrawFrameColored(&gSets[m->ctl[icon].set].view, 0, animatorFrame(&m->ctl[icon].anim),
		                     floorf(x + m->menu.controls[icon].x), floorf(y + m->menu.controls[icon].y), DEPTH, false, -1,
		                     ch->menuColor);
	if (lv >= 0) {
		char t[8];
		snprintf(t, sizeof(t), "%d", level);
		const GameFont* f = font(m->menu.controls[lv].font);
		if (f)
			menuDrawTextAligned(f, t, x + m->menu.controls[lv].x, y + m->menu.controls[lv].y, m->menu.controls[lv].alignment, 1,
			                    C2D_Color32(255, 255, 255, 255), C2D_Color32(0, 0, 0, 255));
	}
	if (face >= 0) {
		char path[96], anim[40];
		snprintf(path, sizeof(path), "anim/Menu/LevelComplete/%s/%s.anm", ch->internalName, ch->internalName);
		snprintf(anim, sizeof(anim), "%sportrait", ch->internalName);
		int s = loadSet(path, 1);
		int fr = svFirstFrame(s, anim);
		if (fr >= 0)
			animDrawFrame(&gSets[s].view, 0, (uint32_t)fr, floorf(x + m->menu.controls[face].x), floorf(y + m->menu.controls[face].y),
			              DEPTH, false);
	}
	const uint8_t* have = saveHeroCrystals(saveGet(), ch->internalName);
	for (int d = 0; d < SAVE_SURVIVAL_DIMENSIONS; d++) {
		char n[40];
		snprintf(n, sizeof(n), "CharacterListItemCrystal%d", d);
		int c = find(m, n, g);
		const MenuControlExt* e = c >= 0 && m->menu.ext ? &m->menu.ext[c] : NULL;
		if (!e)
			continue;
		int got = have ? have[d] : 0;
		float cx = ox + CRYSTALS_CRYSTAL_X + CRYSTALS_CRYSTAL_PITCH * (float)d, cy = y + m->menu.controls[c].y;
		int fr = svFirstFrame(m->ctl[c].set, e->startAnim);
		if (fr >= 0)
			animDrawFrameColored(&gSets[m->ctl[c].set].view, 0, (uint32_t)fr, floorf(cx), floorf(cy), DEPTH, false, -1,
			                     got > 0 ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(100, 100, 100, 255));
		snprintf(n, sizeof(n), "CrystalCount%d", d);
		int t = find(m, n, c);
		const MenuControlData* td = t >= 0 ? &m->menu.controls[t] : NULL;
		const GameFont* f = td ? font(td->font) : NULL;
		if (f && got > 0) {
			char num[8];
			snprintf(num, sizeof(num), "%d", got < 99 ? got : 99);
			menuDrawTextAligned(f, num, cx + td->x - m->menu.controls[c].x, cy + td->y - m->menu.controls[c].y, td->alignment, 1,
			                    menuColor(td->textColor), menuColor(td->outlineColor));
		}
	}
}

// CharacterList's cursor (Cursor's Leftshort at the selected item) and stripes (Stripes' Leftshort at the others), under
// the rows: at the list's place, Offset (0, 25) apart, cut a pixel before the hero's panels
static void crystalsDrawCursors(float ox, float oy)
{
	FeMenu* m = gCrystals.m;
	static int cursorSet = -1, stripesSet = -1;
	static uint32_t cursor, stripes;
	if (cursorSet < 0 || !gSets[cursorSet].ok || strcmp(gSets[cursorSet].path, "anim/Menu/Common/Cursor/Cursor.anm"))
		cursorSet = loadListAnimNamed("anim/Menu/Common/Cursor/Cursor.anm", "Leftshort", &cursor);
	if (stripesSet < 0 || !gSets[stripesSet].ok || strcmp(gSets[stripesSet].path, "anim/Menu/Common/Stripes/Stripes.anm"))
		stripesSet = loadListAnimNamed("anim/Menu/Common/Stripes/Stripes.anm", "Leftshort", &stripes);
	const MenuControlData* d = &m->menu.controls[gCrystals.list];
	for (int k = gCrystals.top; k < gCrystals.heroCount && k < gCrystals.top + SV_LIST_SHOWN; k++) {
		float y = oy + d->y + 25.0f * (float)(k - gCrystals.top);
		int set = k == gCrystals.selection ? cursorSet : stripesSet;
		uint32_t fr = k == gCrystals.selection ? cursor : stripes;
		if (set < 0)
			continue;
		const AnimSet* v = &gSets[set].view;
		float x = floorf(ox + d->x);
		animDrawFrameColored(v, 0, fr, x, floorf(y), DEPTH, false, CRYSTALS_PANEL_X - 1 - (x + (float)v->frames[fr].rectX),
		                     C2D_Color32(255, 255, 255, 255));
	}
}

// Everything the crystal collection shows, loaded with the menus (preloadAll) so opening it and moving through its
// heroes reads nothing from the SD card: its menu file and its sets (not CharSprite's, a whole player set: the port
// draws the hero's menu copy), each hero's face, its palette squares (its survival palettes' rows) and the menu copy
// of its player set, the screens' window (kept until the menus are done: crystalsFreePreload)
static void crystalsPreload(void)
{
	if (!gSurvivalThere)
		return;
	menuKeep("CrystalCollection");
	FeMenu* m = menuOpenEx("CrystalCollection", NULL, "CharSprite");
	if (m) {
		for (int i = 0; i < m->count; i++)
			if (m->ctl[i].set >= 0) {
				animLoadAllSheets(&gSets[m->ctl[i].set].view);
				gSets[m->ctl[i].set].pinned = true;
			}
		menuClose(m);
	}
	for (int i = 0; i < gCharCount; i++) {
		const FeChar* ch = &gChars[i];
		char path[96];
		snprintf(path, sizeof(path), "anim/Menu/LevelComplete/%.23s/%.23s.anm", ch->internalName, ch->internalName);
		preloadSet(path, 1);
		snprintf(path, sizeof(path), "anim/HUD/PlayerHUD/%.23s/%.23s.anm", ch->internalName, ch->internalName);
		for (int k = 0; k < 5; k++)
			preloadSet(path, ch->survivalPalettes[k]);
		snprintf(path, sizeof(path), "anim/Players/%s/%s__Menu.anm", ch->animProject, ch->animProject);
		preloadSet(path, 1);
	}
	if (!gSvWindow.ok)
		loadGlyph(&gSvWindow, "WindowNinePatch");
	gSvWindowKept = true;
}

static void crystalsFreePreload(void)
{
	gSvWindowKept = false;
	freeGlyph(&gSvWindow);
}

// CharSprite at its place in the menu's order (CharProgressionBackground's, before PowerLevelsGroup: under the power
// levels' list, drawn after the menu): the hero facing left, in its palette
static bool crystalsDrawControl(FeMenu* m, int i, float x, float y)
{
	if (i != gCrystals.sprite)
		return svDrawControl(m, i, x, y);
	const AnimSet* v = crystalsSpriteView(gCrystals.spriteRow);
	if (v)
		animDrawFrame(v, 0, animatorFrame(&gCrystals.spriteAnim), floorf(x), floorf(y), DEPTH, true);
	return true;
}

#ifdef SURVIVAL_TEST
extern bool gDataLogReads;
static u64  gCrystalsLastTick;
#endif

static bool crystalsOpen(void)
{
#ifdef SURVIVAL_TEST
	playlogNote("crystals: open");
	gDataLogReads = true; // (each SD card read noted until it's closed)
	gCrystalsLastTick = 0;
	if (testCrystals()) { // (some heroes' crystals, in memory only: Leo at the top level, every palette his)
		static const struct {
			const char* hero;
			uint8_t     c[SAVE_SURVIVAL_DIMENSIONS];
		} kGive[] = { { "Leo", { 3, 1, 12, 2, 1, 99 } }, { "Michelangelo", { 1, 1, 0, 0, 2, 0 } },
		              { "Donatello", { 0, 4, 0, 0, 0, 0 } }, { "April", { 1, 1, 1, 1, 0, 0 } } };
		for (unsigned k = 0; k < sizeof(kGive) / sizeof(kGive[0]); k++) {
			uint8_t* c = saveHeroCrystals(saveGet(), kGive[k].hero);
			if (c)
				memcpy(c, kGive[k].c, sizeof(kGive[k].c));
		}
	}
#endif
	memset(&gCrystals.heroes, 0, sizeof(gCrystals.heroes));
	FeMenu* m = menuOpenEx("CrystalCollection", NULL, "CharSprite"); // (CharSprite drawn by hand)
	if (!m)
		return false;
	gCrystals.m = m;
	gMenus[1] = m;
	svScreenOpen(m);
	m->drawControl = crystalsDrawControl;
	gCrystals.list = find(m, "CharacterList", -1);
	gCrystals.listGroup = find(m, "CharacterListItemGroup", -1);
	gCrystals.name = find(m, "CharName", -1);
	gCrystals.sprite = find(m, "CharSprite", -1);
	gCrystals.level = find(m, "CharLevelValue", -1);
	gCrystals.levelIcon = find(m, "CharLevelIcon", -1);
	gCrystals.crystals = find(m, "CharCrystalCount", -1);
	gCrystals.gauge = find(m, "CharLevelGauge", -1);
	gCrystals.levels = find(m, "PowerLevelsGroup", -1);
	gCrystals.levelGroup = find(m, "CharacterLevelGroup", -1);
	gCrystals.arrowDown = find(m, "ArrowDown", -1);
	gCrystals.arrowUp = find(m, "ArrowUp", -1);
	for (int k = 0; k < 6; k++) {
		char n[32];
		snprintf(n, sizeof(n), "SetCrystal%d", k);
		gCrystals.setCrystals[k] = find(m, n, -1);
	}
	for (int k = 0; k < 3; k++) {
		char n[40];
		snprintf(n, sizeof(n), "SetCrystalPalette%d", k);
		gCrystals.setTexts[k] = find(m, n, -1);
		snprintf(n, sizeof(n), "SetCrystalPalette%dSquare", k);
		gCrystals.setSquares[k] = find(m, n, -1);
	}
	// (drawn by hand: the list's rows, the power levels' list, the sprite (crystalsDrawControl: not skipped, its set not
	// loaded))
	if (gCrystals.listGroup >= 0)
		m->ctl[gCrystals.listGroup].visible = false;
	if (gCrystals.levelGroup >= 0)
		m->ctl[gCrystals.levelGroup].visible = false;
	if (gCrystals.sprite >= 0)
		m->ctl[gCrystals.sprite].visible = true;
	svText(m, find(m, "Title", -1), str("mnuCrystals"));
	// (the 3DS's screen: the list at its left edge, the hero's panels at its right edge, narrower: CRYSTALS_*)
	float ox = (float)(SCREEN_W - HUD_W) / 2;
	int panel = find(m, "CharProgressionBackground", -1), sets = find(m, "CrystalSets", -1);
	float panelDx = panel >= 0 ? CRYSTALS_PANEL_X - (2 * ox + m->menu.controls[panel].x) : 0;
	float oldW = panel >= 0 ? (float)m->menu.controls[panel].box[2] : 0, newW = CRYSTALS_PANEL_RIGHT - CRYSTALS_PANEL_X;
	const char* const right[] = { "CharacterData", "CrystalSets" };
	for (unsigned k = 0; k < 2; k++)
		svMove(m, find(m, right[k], -1), ox + panelDx, 0);
	if (panel >= 0 && oldW > 0) {
		svMove(m, gCrystals.sprite, newW - oldW, 0);
		if (gSvBoxW) {
			gSvBoxW[panel] = newW;
			if (sets >= 0)
				gSvBoxW[sets] = newW;
		}
	}
	if (sets >= 0) {
		for (int k = 0; k < 3; k++) {
			char n[40];
			snprintf(n, sizeof(n), "SetCrystal%d", k * 2);
			svMove(m, find(m, n, sets), kCrystalsSetDx[k], 0);
			snprintf(n, sizeof(n), "SetCrystal%d", k * 2 + 1);
			svMove(m, find(m, n, sets), kCrystalsSetDx[k], 0);
			svMove(m, gCrystals.setTexts[k], kCrystalsSetDx[k], 0);
		}
		int header = find(m, "MenuTextControl", sets);
		if (header >= 0 && oldW > 0)
			svMove(m, header, roundf((m->menu.controls[header].x - m->menu.controls[sets].x) * (newW - oldW) / oldW), 0);
	}
	const char* const left[] = { "Header", "Title", "ArrowDown" };
	for (unsigned k = 0; k < 3; k++)
		svPlace(m, find(m, left[k], -1), m->menu.controls[find(m, left[k], -1)].x - ox, m->menu.controls[find(m, left[k], -1)].y);
	// Reset: the heroes not locked, in the characters' order
	gCrystals.heroCount = 0;
	for (int i = 0; i < gCharCount && gCrystals.heroCount < SV_HEROES; i++)
		if (heroLock(&gChars[i]) != HERO_LOCKED)
			gCrystals.heroes[gCrystals.heroCount++] = i;
	gCrystals.selection = gCrystals.top = 0;
	// Show: its music
	audioPlayMusic("Survival_CrystalCollection", "Survival_CrystalCollection_Intro", true, true, 1);
	crystalsUpdate();
	return true;
}

// Its frame with the buttons pressed: true once it's left (Cancel)
static bool crystalsTick(float dt, u32 down)
{
	FeMenu* m = gCrystals.m;
	if (!m)
		return true;
#ifdef SURVIVAL_TEST
	{ // (the frames that took longer than two screen refreshes, from one tick to the next)
		u64 now = svcGetSystemTick();
		double ms = gCrystalsLastTick ? (double)(now - gCrystalsLastTick) / (SYSCLOCK_ARM11 / 1000.0) : 0;
		if (ms > 34)
			playlogNote("crystals: slow frame %.1f ms", ms);
		gCrystalsLastTick = now;
	}
#endif
	if (down & KEY_B) { // (Cancel: StopMusic(), Hidden; its base's Cancel false: no sound)
		audioStopMusic(0.2f);
		return true;
	}
	int prev = gCrystals.selection;
	if ((down & KEY_UP) && gCrystals.heroCount > 0)
		gCrystals.selection = (gCrystals.selection + gCrystals.heroCount - 1) % gCrystals.heroCount;
	else if ((down & KEY_DOWN) && gCrystals.heroCount > 0)
		gCrystals.selection = (gCrystals.selection + 1) % gCrystals.heroCount;
	if (gCrystals.selection != prev) {
		playSound("Menus\\MainMenu_Move");
		if (gCrystals.selection < gCrystals.top)
			gCrystals.top = gCrystals.selection;
		if (gCrystals.selection >= gCrystals.top + SV_LIST_SHOWN)
			gCrystals.top = gCrystals.selection - SV_LIST_SHOWN + 1;
#ifdef SURVIVAL_TEST
		playlogNote("crystals: %s", gChars[gCrystals.heroes[gCrystals.selection]].internalName);
#endif
		crystalsUpdate();
	}
	if (gCrystals.arrowUp >= 0)
		m->ctl[gCrystals.arrowUp].visible = gCrystals.top > 0;
	if (gCrystals.arrowDown >= 0)
		m->ctl[gCrystals.arrowDown].visible = gCrystals.heroCount > SV_LIST_SHOWN;
	// (the sprite: the next palette the hero's crystals unlock every 1.5 s (ApplyNextValidPalette: each row of the set's
	// after the first, the first again past its last), Idlewait every 3 s)
	if (gCrystals.heroCount > 0) {
		const FeChar* ch = &gChars[gCrystals.heroes[gCrystals.selection]];
		gCrystals.paletteTimer -= dt;
		if (gCrystals.paletteTimer <= 0) {
			gCrystals.paletteTimer = 1.5f;
			int rows = gCrystals.spriteData ? gCrystals.spriteData->hdr->paletteRows : 0;
			int r = gCrystals.spriteRow;
			for (int guard = 0; rows > 1 && guard < rows; guard++) {
				r = r + 1 < rows && r + 1 < SV_SPRITE_ROWS ? r + 1 : 1;
				if (validPalette(ch, r))
					break;
			}
			gCrystals.spriteRow = r;
#ifdef SURVIVAL_TEST
			playlogNote("crystals: %s palette %d of %d", ch->internalName, r, rows);
#endif
		}
		if (gCrystals.spriteData) {
			int idle = animFind(gCrystals.spriteData, "Idle");
			if (gCrystals.spriteAnim.anim == idle) {
				gCrystals.idleTimer -= dt;
				if (gCrystals.idleTimer <= 0) {
					gCrystals.idleTimer = 3;
					crystalsSpritePlay("Idlewait");
				}
			} else if (gCrystals.spriteAnim.finished) {
				crystalsSpritePlay("Idle");
			}
			animatorTick(&gCrystals.spriteAnim, dt);
		}
	}
	menuTick(m, dt);
	return false;
}

static void crystalsDraw(void)
{
	FeMenu* m = gCrystals.m;
	if (!m)
		return;
	float ox = (float)(SCREEN_W - HUD_W) / 2, oy = (float)(SCREEN_H - HUD_H) / 2;
	menuDraw(m, ox, oy);
	crystalsDrawCursors(0, oy); // (the list at the 3DS screen's left edge)
	for (int k = gCrystals.top; k < gCrystals.heroCount && k < gCrystals.top + SV_LIST_SHOWN; k++)
		crystalsDrawRow(k, 0, oy);
	crystalsDrawLevels(ox, oy);
	Prompt back = { &gButtonB, "BackWhite", NULL }; // (ActiveButtons: Cancel, at the bottom left)
	drawPromptRowAt(&back, 1, NULL, 0, true);
}

static void crystalsBottomPicture(void) { menuBottomPicture(gCrystals.m, "Background", false); }

static void crystalsClose(void)
{
	if (!gCrystals.m)
		return;
	crystalsFreeSprite();
	gMenus[1] = NULL;
	menuClose(gCrystals.m);
	gCrystals.m = NULL;
	svScreenClose();
	freeUnusedSets();
#ifdef SURVIVAL_TEST
	gDataLogReads = false;
	playlogNote("crystals: closed");
	playlogFlush();
#endif
}

// ---- DimensionSkipMenu (after the character select: the level to start the run at, 1 to the highest reached) ----

// 0 picked (*level), -1 the app is closing
// The hero's crystals open the dimension skip (CharacterSelect.Accept: its power level's requirement)
static bool survDimensionSkipOpen(const FeChar* ch)
{
	if (!ch)
		return false;
	int total = saveHeroCrystalTotal(saveGet(), ch->internalName);
	for (int i = 0; i < gSurvPowerCount; i++)
		if (gSurvPower[i].type == SURV_UNLOCK_DIMENSION_SKIP)
			return total >= gSurvPower[i].crystals;
	return false;
}

// DimensionSkipMenu in the character select's context: the character select's StateFadeToSection fading in to it
// (rendered, not ticked), then its state (CharacterSelect.StateDimensionSkip: ticked); Accept: StopMusic(), Hidden:
// LaunchGame, SwitchToContext(1 s, black). The update the fade out ended in goes on here (its parts' frame).
static int runDimensionSkip(C3D_RenderTarget* top, int maxLevel, int* level)
{
	FeMenu* m = menuOpen("DimensionSkip", NULL);
	*level = 1;
	if (!m)
		return aptMainLoop() ? 0 : -1;
	gMenus[0] = m;
	svScreenOpen(m);
	int levelText = find(m, "Level", -1), portal = find(m, "PortalBG", -1), overlay = find(m, "PortalBGOverlay", -1);
	int title = find(m, "Title", -1), desc = find(m, "Description", -1);
	svText(m, title, str("mnuDimensionSkip"));
	svText(m, desc, str("mnuDimensionSkipDesc"));
	// (the 3DS's screen: the header and title at its left edge, as the crystal collection's; the dial stays centered)
	const char* const left[] = { "Header", "Title" };
	for (unsigned k = 0; k < 2; k++) {
		int i = find(m, left[k], -1);
		if (i >= 0)
			svPlace(m, i, m->menu.controls[i].x - (float)(SCREEN_W - HUD_W) / 2, m->menu.controls[i].y);
	}
	// (Show: the Turtle Lair's music, asked for at the character select's Accept; StateVisible: SkipToLevel 1)
	int skipMax = gSurvSkipLevelMax; // (GameSettings.SurvivalDimensionSkipLevelMax)
	int prev = 1;
	bool first = true;
	if (overlay >= 0)
		m->ctl[overlay].visible = false; // (Stop)
	menuBottomPicture(m, "Background", false); // (the bottom screen: its background, grey; black now)
	int result = -1;
	bool continuing = true, fadingIn = true;
	while (aptMainLoop()) {
		bool ticked = true;
		u32 down = 0;
		if (partyState() != PARTY_OFFLINE) // (a party's host picking its run's level: the other 3DS kept in touch)
			partyUpdate();
		if (!continuing) {
			hidScanInput();
			testScreen("dimskip");
			ticked = ctxTick();
			down = ticked && !gCtx.switching ? hidKeysDown() : 0;
		}
		// (StateFadeToSection: faded in, its state; until then rendered only)
		if (!continuing && ticked && fadingIn && gContextFade.state == FADER_FADED_IN)
			fadingIn = false;
		bool active = ticked && !continuing && !fadingIn && !gCtx.switching;
		continuing = false;
		if (active) {
			prev = *level;
			if (down & KEY_UP) { // (PressedUp)
				if (++*level > maxLevel)
					*level = maxLevel;
			} else if (down & KEY_DOWN) {
				if (--*level < 1)
					*level = 1;
			} else if (down & KEY_A) { // (Accept: the music stopped, hidden: LaunchGame, SwitchToContext(1 s, black))
				playSound("Menus\\MainMenu_Confirm");
				audioStopMusic(0.2f);
				ctxSwitch(1, true);
			}
		}
		// UpdateLevel: the level ("<max>+" at the dimension skip's highest), the portal shifting color as it changes
		if (first || prev != *level) {
			char t[16];
			if (skipMax > 0 && *level == skipMax)
				snprintf(t, sizeof(t), "%d+", skipMax);
			else
				snprintf(t, sizeof(t), "%d", *level);
			svText(m, levelText, t);
			if (!first && portal >= 0)
				ctlPlay(&m->ctl[portal], "Colorshift1");
			if (!first)
				playSound("Menus\\MainMenu_Move");
			first = false;
			prev = *level;
		}
		// (StateVisible's tick: the color shift's end sets the portal's palette (its tier) and overlay)
		if (active && portal >= 0 && m->ctl[portal].set >= 0 && m->ctl[portal].anim.finished) {
			const char* cur = animatorName(&m->ctl[portal].anim);
			if (!strcasecmp(cur, "Colorshift1")) {
				int tier = *level <= 2 ? 1 : *level <= 4 ? 2 : 3;
				ctlSetSet(&m->ctl[portal], gSets[m->ctl[portal].set].path, tier);
				if (overlay >= 0) {
					m->ctl[overlay].visible = tier > 1;
					if (tier > 1 && m->ctl[overlay].set >= 0) {
						ctlSetSet(&m->ctl[overlay], gSets[m->ctl[overlay].set].path, tier);
						ctlPlay(&m->ctl[overlay], tier == 2 ? "Moderate" : "Hard");
					}
				}
				ctlPlay(&m->ctl[portal], "Colorshift2");
			} else if (!strcasecmp(cur, "Colorshift2")) {
				ctlPlay(&m->ctl[portal], "Idle");
			}
		}
		if (active)
			menuTick(m, FRAME_TIME);
		ctxAudioTick();
		frameBegin(top);
		menuDraw(m, (float)(SCREEN_W - HUD_W) / 2, (float)(SCREEN_H - HUD_H) / 2);
		if (!fadingIn) // (its ButtonDisplay, Accept: once it ticks, its state's)
			drawPrompts(true, false);
		frameEndCtx();
		if (gCtx.switched) {
			result = 0;
			break;
		}
	}
	ctxEnd();
	bottomPictureDone();
	gMenus[0] = NULL;
	menuClose(m);
	svScreenClose();
	freeUnusedSets();
	return result;
}

// ---- SurvivalResultsMenu: the hero's crystals counted up, its power levels gained (their unlock banners), the run's
// score and time; then Try Again or Abandon ----

#define SV_BANNERS 4
// (the 3DS's results layout: the progression panel's height cut to its one row and the banners up as much; the banners'
// contents moved left, their yellow band less)
#define SV_PANEL_CUT 45
#define SV_BANNER_DX (-53)
#define SV_BAND_DX   37
typedef struct {
	bool  shown;
	float showTimer, animateTimer, shiftUp, y; // (y: its InitialPosition's)
	int   level, palette;   // (its power level; the palette square's row, 0 none)
	int   row;              // (whose: its player's row on the results)
	char  type[32], desc[48];
	int   crystals[2], crystalCount; // (a crystal set's dimensions' crystals: SurvivalCrystals indices)
} SvBanner;

static struct {
	SvBanner shown[SV_BANNERS];
	SvBanner queue[16];
	int      queued;
	float    showDuration;
} gSvBanners;

static void svBannerAdd(int row, int level, const char* type, const char* desc, int palette, const int* dims, int dimCount)
{
	if (gSvBanners.queued >= 16)
		return;
	SvBanner* b = &gSvBanners.queue[gSvBanners.queued++];
	memset(b, 0, sizeof(*b));
	b->row = row;
	b->level = level;
	b->palette = palette;
	snprintf(b->type, sizeof(b->type), "%s", type);
	snprintf(b->desc, sizeof(b->desc), "%s", desc);
	for (int k = 0; k < dimCount && k < 2; k++)
		b->crystals[b->crystalCount++] = dims[k];
}

// CheckPowerLevelRewards: the power level these crystals reach exactly, its unlock's banner (that player's)
static void svPowerLevelReward(int row, int crystalCount)
{
	for (int i = 0; i < gSurvPowerCount; i++) {
		if (gSurvPower[i].crystals != crystalCount)
			continue;
		static const char* const kDesc[] = { "", "mnuPowerLevelUpNinjaPowerreward", "mnuPowerLevelUpHPreward",
		                                     "mnuPowerLevelUpLifereward", "mnuDimensionSkip", "mnuUnlockPalette" };
		int t = gSurvPower[i].type;
		if (t < 1 || t > 5)
			return;
		svBannerAdd(row, i + 1, str("mnuLevelUp"), str(kDesc[t]), t == SURV_UNLOCK_PALETTE ? gSurvPower[i].amount : 0, NULL, 0);
		return;
	}
}

int frontendSurvivalResults(C3D_RenderTarget* top, const SurvivalResults* r)
{
	consoleClear();
	if (!loadFrontendData()) {
		freeFrontendData();
		return aptMainLoop() ? 1 : -1;
	}
	audioInit();
	audioLoadBank("Menu");
	gPlaySoundHook = audioPlayName; // (AnimatedObject2d.ProcessAnimationMessages: the menus' animations' sounds too)
	loadGlyph(&gButtonA, "ButtonA");
	loadGlyph(&gButtonB, "ButtonB");
	FeMenu* m = menuOpen("SurvivalResults", NULL);
	int result = -1;
	if (!m) {
		result = aptMainLoop() ? 1 : -1;
		goto done;
	}
	gMenus[0] = m;
	svScreenOpen(m);
	FeCtl* c = m->ctl;
	// The players (a party's two, P1 first; else the one): each one's row (its progression's controls: on the 3DS a
	// party's second player's row under the first, where the game's third player's is, the game's second column being
	// off the screen), its result and its sprite
	typedef struct {
		const FeChar* ch;
		int palette, score;
		const uint8_t* crystals, *starting;
		int count, gauge, value, levelIcon;
		int displayed, displayedLevel, target;
		char path[96], anim[48];
	} SvRow;
	SvRow rows[2];
	int np = r->players > 1 ? 2 : 1;
	for (int k = 0; k < np; k++) {
		SvRow* w = &rows[k];
		const SurvivalResultsPlayer* rp = r->players > 1 ? &r->player[k] : NULL;
		w->ch = svChar(rp ? rp->character : r->character);
		if (!w->ch)
			w->ch = &gChars[0];
		w->palette = rp ? rp->palette : r->palette;
		w->score = rp ? rp->score : r->score;
		w->crystals = rp ? rp->crystals : r->crystals;
		w->starting = rp ? rp->startingCrystals : r->startingCrystals;
	}
	// Init and Reset: the title, the players' progressions, results and sprites (the others hidden)
	svText(m, find(m, "Title", -1), str(r->success ? "mnuCongratulations" : "mnuTryAgain"));
	for (int i = 0; i < 6; i++) {
		char n[48];
		snprintf(n, sizeof(n), "CrystalProgressionGroup%d", i);
		int g = find(m, n, -1);
		if (g >= 0)
			c[g].visible = i == 0 || (np > 1 && i == 2);
		snprintf(n, sizeof(n), "ResultPlayer%d", i);
		int p = find(m, n, -1);
		if (p >= 0)
			c[p].visible = i < np;
		snprintf(n, sizeof(n), "PlayerSprite%d", i);
		int s = find(m, n, -1);
		if (s >= 0)
			c[s].visible = i < np;
		snprintf(n, sizeof(n), "PlayerSpriteUnderlay%d", i);
		s = find(m, n, -1);
		if (s >= 0)
			c[s].visible = false;
	}
	char num[32];
	for (int k = 0; k < np; k++) {
		SvRow* w = &rows[k];
		int g = k == 0 ? 0 : 2; // (its progression group)
		char n[48];
		snprintf(w->path, sizeof(w->path), "anim/Menu/LevelComplete/%s/%s.anm", w->ch->internalName, w->ch->internalName);
		snprintf(w->anim, sizeof(w->anim), "%sportrait", w->ch->internalName);
		snprintf(n, sizeof(n), "CrystalProgressionPlayerIcon%d", g);
		int progIcon = find(m, n, -1);
		snprintf(n, sizeof(n), "ResultPlayer%d", k);
		int resIcon = find(m, n, -1);
		if (progIcon >= 0) {
			ctlSetSet(&c[progIcon], w->path, w->palette);
			ctlPlay(&c[progIcon], w->anim);
		}
		if (resIcon >= 0) {
			ctlSetSet(&c[resIcon], w->path, w->palette);
			ctlPlay(&c[resIcon], w->anim);
		}
		snprintf(n, sizeof(n), "Score%d", k);
		snprintf(num, sizeof(num), "%d", w->score);
		svText(m, find(m, n, -1), num);
		snprintf(n, sizeof(n), "PlayerSprite%d", k);
		int sprite = find(m, n, -1);
		if (sprite >= 0) { // (the hero, knocked down; Levelcompletecutsceneb after a success)
			char sp[96];
			snprintf(sp, sizeof(sp), "anim/Players/%s/%s.anm", w->ch->animProject, w->ch->animProject);
			ctlSetSet(&c[sprite], sp, w->palette);
			ctlPlay(&c[sprite], r->success ? "Levelcompletecutsceneb" : "KnockdownStunned");
		}
		snprintf(n, sizeof(n), "LevelIcon%d", g);
		w->levelIcon = find(m, n, -1);
		if (w->levelIcon >= 0)
			c[w->levelIcon].color = w->ch->menuColor;
		snprintf(n, sizeof(n), "CrystalProgressionCount%d", g);
		w->count = find(m, n, -1);
		snprintf(n, sizeof(n), "CrystalProgressionGauge%d", g);
		w->gauge = find(m, n, -1);
		snprintf(n, sizeof(n), "ProgressionLevelValue%d", g);
		w->value = find(m, n, -1);
	}
	// (the session's time "mm:ss.ff", its score)
	int t = (int)(r->time * 100.0f);
	snprintf(num, sizeof(num), "%02d:%02d.%02d", t / 6000, t / 100 % 60, t % 100);
	svText(m, find(m, "ResultsTimeValue", -1), num);
	snprintf(num, sizeof(num), "%d", r->score);
	svText(m, find(m, "ResultsScoreValue", -1), num);
	// (the crystals collected this run, each dimension's)
	for (int k = 0; k < 6; k++) {
		char n[24];
		snprintf(n, sizeof(n), "CrystalCount%d", k);
		int v = r->crystals[k] - r->startingCrystals[k];
		snprintf(num, sizeof(num), "%d", v > 0 ? v : 0);
		svText(m, find(m, n, -1), num);
	}
	// The progressions: from each hero's crystals before the run to its crystals now
	gSvCountDefaultW = rows[0].count >= 0 ? svCountWidth(m, rows[0].count, m->ctl[rows[0].count].text) : 0; // (as loaded)
	int need, have;
	for (int k = 0; k < np; k++) {
		SvRow* w = &rows[k];
		int startTotal = 0;
		w->target = 0;
		for (int d = 0; d < 6; d++) {
			startTotal += w->starting[d];
			w->target += w->crystals[d];
		}
		w->displayed = startTotal;
		w->displayedLevel = survPowerLevel(startTotal);
		snprintf(num, sizeof(num), "%d", w->displayedLevel);
		svText(m, w->value, num);
		if (survStrict(w->displayedLevel, w->displayed, &need, &have)) {
			svSetCount(m, w->count, have, need);
			if (w->gauge >= 0)
				gSvRatio[w->gauge] = need > 0 ? (float)have / (float)need : 0;
		} else {
			svSetCountMax(m, w->count);
			if (w->gauge >= 0)
				gSvRatio[w->gauge] = 1;
		}
	}
	// (the level up's white icon and bar, its sparkle: hidden till a level's gained)
	int lvIcon = find(m, "LevelUpIcon", -1), lvBar = find(m, "LevelUpBar", -1), lvVfx = find(m, "LevelUpVFX", -1);
	int bannerGroup = find(m, "UnlockBannerGroup", -1);
	if (lvIcon >= 0)
		c[lvIcon].visible = false;
	if (lvBar >= 0)
		c[lvBar].visible = false;
	if (lvVfx >= 0)
		c[lvVfx].visible = false;
	if (bannerGroup >= 0)
		c[bannerGroup].visible = false; // (_menu.Remove: its clones drawn by hand)
	memset(&gSvBanners, 0, sizeof(gSvBanners));
	gSvBanners.showDuration = gSurvBannerShowDuration > 0 ? gSurvBannerShowDuration : 3;
	// (the 3DS's screen: the game screen's left 400 px, the title centered on it; the progression panel narrowed to its
	// one player's row (the game's 273 x 85 px hold six), its title centered over that; the unlock banners up under it,
	// their four rows clear of the prompts, and their contents 53 px left (the widest, the third crystal set's reward
	// with its palette's square, ending at x 396, not 449), their yellow band 37 px right of that (starting at x 177,
	// where the left panels end: fading in behind the hero's face, running off the screen's edge))
	float ox = 0, oy = (float)(SCREEN_H - HUD_H) / 2;
	int title = find(m, "Title", -1);
	if (title >= 0)
		c[title].dx = (float)(SCREEN_W - HUD_W) / 2;
	int rightPanel = find(m, "CrystalProgression", -1);
	if (rightPanel >= 0 && gSvBoxW) {
		const MenuControlData* d = &m->menu.controls[rightPanel];
		gSvBoxW[rightPanel] = 141;
		gSvBoxH[rightPanel] = (float)d->box[3] - SV_PANEL_CUT + (np > 1 ? 23 : 0); // (a party's: its second row)
		int t = find(m, "CrystalProgressionTitle", rightPanel);
		if (t >= 0)
			c[t].dx = (float)d->x + 141.0f / 2 - (float)d->x - (float)d->box[2] / 2;
	}
	if (bannerGroup >= 0) {
		c[bannerGroup].dx = SV_BANNER_DX;
		c[bannerGroup].dy = -SV_PANEL_CUT + (np > 1 ? 23 : 0);
	}
	audioPlayMusic("Survival_Result", "Survival_Result_Intro", true, true, 1);
	enum { RES_ANIMATING, RES_IDLE } state = RES_ANIMATING;
	enum { LU_NONE, LU_WHITE, LU_VFX, LU_DONE } luDesired = LU_NONE, luCurrent = LU_NONE;
	int pendingGains = 0, gainRows[16]; // (_levelGains: the players whose level's gained, in turn)
	float timer = 0; // (StateAnimating's _timer: the crystal count's and the level up's white fade's, shared)
	int leaveResult = 1;
	bool paletteChecked = false;
	ctxStartFromGame(top); // (its music asked for at its Reset, above)
	menuBottomPicture(m, "Wall", false); // (the bottom screen: its lair wall, grey: not its title or heroes)
	while (aptMainLoop()) {
		hidScanInput();
		testScreen("results");
		// (a party's: the host's buttons from the lockstep (SurvivalResultsMenu's Controller: the host's, Try Again and
		// Abandon for both), the guest's B its own Leave; the other 3DS gone its own way: this one's own buttons)
		u32 coopDown = 0;
		int coopIn = gCoopInput ? gCoopInput(&coopDown) : 1;
		if (coopIn < 0) {
			gCoopInput = NULL;
			coopIn = 1;
			coopDown = 0;
		}
		bool ticked = coopIn > 0 && ctxTick();
		u32 down = ticked && !gCtx.switching ? (gCoopInput ? coopDown : hidKeysDown()) : 0;
		bool guestLeave = gCoopInput && (down & FRONTEND_GUEST_LEAVE);
		down &= ~FRONTEND_GUEST_LEAVE;
		if (guestLeave) {
			gCoopInput = NULL; // (each 3DS's own from here)
			if (!partyIsHost()) { // (Cancel, not the host: Abandon, this 3DS's own)
				leaveResult = 1;
				audioStopMusic(0.2f);
				ctxSwitch(1, true);
				down = 0;
			}
		}
		// (StateAnimating's progress, and its skip, once ContextManager's fade is in)
		bool fadedIn = ticked && !gCtx.switching && gContextFade.state == FADER_FADED_IN;
		// Accept / Cancel: while animating, skip to its end (Skip, faded in); then Try Again or Abandon (StopMusic(),
		// SwitchToContext(1 s, black))
		bool skip = false;
		if (ticked && !gCtx.switching && (down & (KEY_A | KEY_B))) {
			if (state == RES_ANIMATING) {
				skip = fadedIn;
			} else {
				// (TryAgain / Abandon: no sound of their own, Accept/Cancel return false)
				leaveResult = (down & KEY_A) ? 0 : 1;
				audioStopMusic(0.2f);
				ctxSwitch(1, true);
			}
		}
		if (state == RES_ANIMATING && fadedIn) {
			// UpdateProgress: a crystal at a time for every player (or all at once to skip), a level gained at its
			// requirement (each player's in turn: _levelGains)
			for (int guard = 0; guard < (skip ? 1000 : 1); guard++) {
				bool progressing = false;
				if (pendingGains > 0 && !skip) {
					// UpdateLevelUp: the white icon and bar fading in over the player's level's, its sparkle, the level gained
					SvRow* w = &rows[gainRows[0]];
					if (luDesired != LU_NONE) {
						if (luCurrent == LU_WHITE) { // (leaving the white fade: its icon and bar hidden, the sparkle over the level's own)
							if (lvIcon >= 0)
								c[lvIcon].visible = false;
							if (lvBar >= 0)
								c[lvBar].visible = false;
						}
						luCurrent = luDesired;
						luDesired = LU_NONE;
						if (luCurrent == LU_WHITE) {
							if (lvIcon >= 0 && w->levelIcon >= 0) {
								c[lvIcon].visible = true;
								svPlace(m, lvIcon, m->menu.controls[w->levelIcon].x + c[w->levelIcon].dx,
								        m->menu.controls[w->levelIcon].y + c[w->levelIcon].dy);
								c[lvIcon].color = C2D_Color32(255, 255, 255, 0);
							}
							if (lvBar >= 0 && w->gauge >= 0) {
								c[lvBar].visible = true;
								svPlace(m, lvBar, m->menu.controls[w->gauge].x + c[w->gauge].dx,
								        m->menu.controls[w->gauge].y + c[w->gauge].dy);
								c[lvBar].color = C2D_Color32(255, 255, 255, 0);
							}
							timer = 0; // (the progress's own timer: what's left of the fade delays the next crystal)
						} else if (luCurrent == LU_VFX) {
							if (lvVfx >= 0 && w->levelIcon >= 0) {
								c[lvVfx].visible = true;
								svPlace(m, lvVfx, m->menu.controls[w->levelIcon].x + c[w->levelIcon].dx,
								        m->menu.controls[w->levelIcon].y + c[w->levelIcon].dy);
								animatorReplay(&c[lvVfx].anim);
							}
							playSound("Menus\\SideMissionComplete");
							// DoLevelGain
							w->displayedLevel++;
							snprintf(num, sizeof(num), "%d", w->displayedLevel);
							svText(m, w->value, num);
							svPowerLevelReward(gainRows[0], w->displayed);
							if (w->displayedLevel >= gSurvPowerCount) {
								svSetCountMax(m, w->count);
								if (w->gauge >= 0)
									gSvRatio[w->gauge] = 1;
							}
						}
					}
					if (luCurrent == LU_WHITE) {
						timer += FRAME_TIME;
						float a = timer / 0.12f;
						a = a > 1 ? 1 : a;
						if (lvIcon >= 0)
							c[lvIcon].color = C2D_Color32(255, 255, 255, (u8)(255 * a));
						if (lvBar >= 0)
							c[lvBar].color = C2D_Color32(255, 255, 255, (u8)(255 * a));
						if (a >= 1)
							luDesired = LU_VFX;
					} else if (luCurrent == LU_VFX && (lvVfx < 0 || c[lvVfx].anim.finished)) {
						if (lvVfx >= 0)
							c[lvVfx].visible = false;
						luDesired = LU_DONE;
					} else if (luCurrent == LU_DONE) {
						memmove(&gainRows[0], &gainRows[1], sizeof(int) * (size_t)(--pendingGains));
						luCurrent = LU_NONE;
						if (pendingGains > 0)
							luDesired = LU_WHITE; // (the next one's)
					}
					progressing = true;
				} else {
					timer -= skip ? 1.0f : FRAME_TIME;
					if (timer > 0) {
						progressing = true;
					} else {
						bool counted = false;
						for (int k = 0; k < np; k++) {
							SvRow* w = &rows[k];
							int req = survRequirement(w->displayedLevel);
							if (w->displayed >= req && w->displayedLevel < gSurvPowerCount) {
								int base = w->displayedLevel > 0 ? survRequirement(w->displayedLevel - 1) : 0;
								svSetCount(m, w->count, req - base, req - base);
								if (w->gauge >= 0)
									gSvRatio[w->gauge] = 1;
								if (skip) { // (DoLevelGain at once)
									w->displayedLevel++;
									snprintf(num, sizeof(num), "%d", w->displayedLevel);
									svText(m, w->value, num);
									svPowerLevelReward(k, w->displayed);
									if (w->displayedLevel >= gSurvPowerCount) {
										svSetCountMax(m, w->count);
										if (w->gauge >= 0)
											gSvRatio[w->gauge] = 1;
									}
								} else if (pendingGains < 16) {
									gainRows[pendingGains++] = k;
									luDesired = LU_WHITE;
								}
								progressing = true;
							} else if (w->displayed < w->target) {
								w->displayed++;
								survStrict(w->displayedLevel, w->displayed, &need, &have);
								if (need <= 0)
									need = have;
								svSetCount(m, w->count, have, need);
								timer = 1.0f / (gSurvCrystalCountSpeed > 0 ? gSurvCrystalCountSpeed : 4);
								if (w->gauge >= 0)
									gSvRatio[w->gauge] = need > 0 ? (float)have / (float)need : 0;
								counted = true;
								progressing = true;
							}
						}
						if (counted && !skip) // (CRYSTAL_TICK: once for them all)
							playSound("Menus\\CharacterSelection_Move");
					}
				}
				if (!progressing) {
					state = RES_IDLE;
					break;
				}
			}
			if (skip && state == RES_ANIMATING) {
				state = RES_IDLE;
				pendingGains = 0;
				if (lvIcon >= 0)
					c[lvIcon].visible = false;
				if (lvBar >= 0)
					c[lvBar].visible = false;
				if (lvVfx >= 0)
					c[lvVfx].visible = false;
			}
		}
		if (state == RES_IDLE && !paletteChecked) {
			// (StateAnimating's exit: CheckPaletteRewards, each player's: a crystal set completed this run, its palette's
			// banner)
			paletteChecked = true;
			for (int k = 0; k < np; k++)
				for (int set = 0; set < 3; set++) {
					int a = set * 2, b = a + 1;
					bool before = rows[k].starting[a] > 0 && rows[k].starting[b] > 0;
					bool now = rows[k].crystals[a] > 0 && rows[k].crystals[b] > 0;
					if (!before && now) {
						int dims[2] = { a, b };
						svBannerAdd(k, survPowerLevel(rows[k].target), str("mnuSetReward"), str("mnuUnlockPalette"), set + 1, dims, 2);
					}
				}
		}
		// The unlock banners (UnlockBanner: in from 8 px down, faded in, shown a while, faded out; the ones under a
		// gone one moving up 23 px at 170 px/s; a queued one in the first free place): with the context's ticks
		bool shifted = !ticked;
		for (int k = 1; k < SV_BANNERS && ticked; k++)
			if (gSvBanners.shown[k].shown && !gSvBanners.shown[k - 1].shown) {
				gSvBanners.shown[k].shiftUp += 23;
				gSvBanners.shown[k - 1] = gSvBanners.shown[k];
				memset(&gSvBanners.shown[k], 0, sizeof(SvBanner));
				shifted = true;
			}
		for (int k = 0; k < SV_BANNERS && ticked; k++) {
			SvBanner* b = &gSvBanners.shown[k];
			if (!b->shown)
				continue;
			b->showTimer -= FRAME_TIME;
			b->animateTimer += FRAME_TIME;
			if (b->shiftUp > 0) {
				float d = fminf(b->shiftUp, 170.0f * FRAME_TIME);
				b->shiftUp -= d;
				b->y -= d;
			}
			if (b->showTimer <= 0)
				b->shown = false;
		}
		if (!shifted && gSvBanners.queued > 0 && bannerGroup >= 0)
			for (int k = 0; k < SV_BANNERS; k++)
				if (!gSvBanners.shown[k].shown) {
					gSvBanners.shown[k] = gSvBanners.queue[0];
					memmove(&gSvBanners.queue[0], &gSvBanners.queue[1], sizeof(SvBanner) * (size_t)(--gSvBanners.queued));
					SvBanner* b = &gSvBanners.shown[k];
					b->shown = true;
					b->animateTimer = 0;
					b->showTimer = gSvBanners.showDuration;
					b->y = m->menu.controls[bannerGroup].y + c[bannerGroup].dy + (float)(k * 23);
					break;
				}
		if (ticked)
			menuTick(m, FRAME_TIME);
		ctxAudioTick();
		frameBegin(top);
		menuDraw(m, ox, oy);
		// (the banners, drawn by hand from UnlockBannerGroup's parts)
		for (int k = 0; k < SV_BANNERS && bannerGroup >= 0; k++) {
			const SvBanner* b = &gSvBanners.shown[k];
			if (!b->shown)
				continue;
			const SvRow* bw = &rows[b->row < np ? b->row : 0]; // (whose banner: its hero's face, color, palettes)
			float t = b->animateTimer / 0.3f;
			t = t > 1 ? 1 : t;
			float dy = (float)(-0.5 * (cos(M_PI * (double)(1 - t)) - 1.0)) * 8.0f;
			float a = fminf(b->animateTimer / 0.24f, 1) * fminf(fmaxf(b->showTimer, 0) / 0.16f, 1);
			float by = b->y - m->menu.controls[bannerGroup].y + dy;
			float bx = c[bannerGroup].dx;
			u32 white = C2D_Color32(255, 255, 255, (u8)(255 * a));
			int parts[] = { find(m, "UnlockBanner", bannerGroup), find(m, "UnlockPlayerLevelIcon", bannerGroup) };
			for (int p = 0; p < 2; p++)
				if (parts[p] >= 0 && c[parts[p]].set >= 0)
					animDrawFrameColored(&gSets[c[parts[p]].set].view, 0, animatorFrame(&c[parts[p]].anim),
					                     floorf(ox + bx + (p == 0 ? SV_BAND_DX : 0) + m->menu.controls[parts[p]].x),
					                     floorf(oy + by + m->menu.controls[parts[p]].y),
					                     DEPTH, false, -1, p == 1 ? withAlpha(bw->ch->menuColor, a) : white);
			int face = find(m, "UnlockPlayerIcon", bannerGroup);
			int fs = loadSet(bw->path, bw->palette), ff = svFirstFrame(fs, bw->anim);
			if (face >= 0 && ff >= 0)
				animDrawFrameColored(&gSets[fs].view, 0, (uint32_t)ff, floorf(ox + bx + m->menu.controls[face].x),
				                     floorf(oy + by + m->menu.controls[face].y), DEPTH, false, -1, white);
			int lv = find(m, "UnlockPlayerLevelValue", bannerGroup), ty = find(m, "UnlockType", bannerGroup);
			int ds = find(m, "UnlockDesc", bannerGroup);
			const GameFont* f = lv >= 0 ? font(m->menu.controls[lv].font) : NULL;
			if (f) {
				snprintf(num, sizeof(num), "%d", b->level);
				menuDrawTextAligned(f, num, ox + bx + m->menu.controls[lv].x, oy + by + m->menu.controls[lv].y,
				                    m->menu.controls[lv].alignment, 1, white, withAlpha(C2D_Color32(0, 0, 0, 255), a));
			}
			const GameFont* tf = ty >= 0 ? font(m->menu.controls[ty].font) : NULL;
			const GameFont* dfnt = ds >= 0 ? font(m->menu.controls[ds].font) : NULL;
			if (tf && dfnt) {
				char tu[32], du[48];
				snprintf(tu, sizeof(tu), "%s", b->type);
				snprintf(du, sizeof(du), "%s", b->desc);
				if (m->menu.ext && m->menu.ext[ty].textCase == 2)
					upper(tu);
				if (m->menu.ext && m->menu.ext[ds].textCase == 2)
					upper(du);
				float tx = ox + bx + m->menu.controls[ty].x, yy = oy + by + m->menu.controls[ty].y;
				menuDrawTextAligned(tf, tu, tx, yy, 0, 1, withAlpha(menuColor(m->menu.controls[ty].textColor), a),
				                    withAlpha(menuColor(m->menu.controls[ty].outlineColor), a));
				float nx = tx + fontMeasureWidth(tf, tu) + 2;
				// (a crystal set's crystals, then the description; a palette's square after it)
				for (int k2 = 0; k2 < b->crystalCount; k2++) {
					int cs = loadSet("anim/HUD/SurvivalRewards/Crystal/Crystal.anm", svCrystalPalette(svDimName(b->crystals[k2])));
					int cf = svFirstFrame(cs, svCrystalAnim(svDimName(b->crystals[k2])));
					if (cf >= 0) {
						const AnimSet* v = &gSets[cs].view;
						int cr = find(m, "UnlockCrystal0", bannerGroup);
						animDrawFrameColored(v, 0, (uint32_t)cf, floorf(nx - (float)v->frames[cf].rectX),
						                     floorf(oy + by + (cr >= 0 ? m->menu.controls[cr].y : 165)), DEPTH, false, -1, white);
						nx += (float)v->frames[cf].rectW + 1;
					}
				}
				menuDrawTextAligned(dfnt, du, nx + 2, oy + by + m->menu.controls[ds].y, 0, 1,
				                    withAlpha(menuColor(m->menu.controls[ds].textColor), a),
				                    withAlpha(menuColor(m->menu.controls[ds].outlineColor), a));
				if (b->palette > 0) {
					char hp[96];
					snprintf(hp, sizeof(hp), "anim/HUD/PlayerHUD/%s/%s.anm", bw->ch->internalName, bw->ch->internalName);
					int ps = loadSet(hp, bw->ch->survivalPalettes[b->palette - 1]);
					int pf = svFirstFrame(ps, "Palettesquare");
					int sq = find(m, "UnlockedPalette", bannerGroup);
					if (pf >= 0 && sq >= 0)
						animDrawFrameColored(&gSets[ps].view, 0, (uint32_t)pf, floorf(nx + 2 + fontMeasureWidth(dfnt, du) + 2 - 58 +
						                                                           (m->menu.controls[sq].x - m->menu.controls[ds].x) * 0),
						                     floorf(oy + by + m->menu.controls[sq].y), DEPTH, false, -1, white);
				}
			}
		}
		// (ButtonDisplay: Try Again and Abandon; a party's guest: Leave only)
		Prompt p[2] = { { &gButtonA, NULL, str("mnuTryAgain") }, { &gButtonB, NULL, str("mnuContinueAbandon") } };
		if (gCoopInput && !partyIsHost())
			drawPromptRow(&(Prompt){ &gButtonB, NULL, str("mnuLeave") }, 1, "NutshellNewsOutline", C2D_Color32(0, 80, 208, 255));
		else
			drawPromptRow(p, 2, "NutshellNewsOutline", C2D_Color32(0, 80, 208, 255));
		frameEndCtx();
		if (gCtx.switched) {
			result = leaveResult;
			break;
		}
	}
	ctxEnd();
	bottomPictureDone();
	gMenus[0] = NULL;
	menuClose(m);
	svScreenClose();
done:
	audioStopMusic(0);
	freeGlyph(&gButtonA);
	freeGlyph(&gButtonB);
	freeAllSets();
	freeFrontendData();
	audioFreeBanks();
	audioExit();
	return result;
}
