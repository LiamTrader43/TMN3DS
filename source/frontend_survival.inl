// ---- Survival's screens (frontend.c's, included at its end): the crystal collection over the main menu
// (CrystalCollectionMenu), the dimension skip after the character select (DimensionSkipMenu), the run's results
// (SurvivalResultsMenu, with its UnlockBanners) ----

static ButtonGlyph gSvWindow;  // Menu/Window/WindowNinePatch (the screens' NinePatchControls)
static float*      gSvRatio;   // (the screen's AnimatedGaugeBars: each control's ratio)
static float*      gSvBoxW;    // (a NinePatchControl's width when not its Size's: > 0)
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
// bar up to its ratio (its middle repeated, the last one cut), then its tip
static void svGauge(FeMenu* m, int i, float x, float y)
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
	int w = e->width;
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
	drawNinePatch(&gSvWindow, 8, x, y, w, (float)d->box[3]);
}

static bool svDrawControl(FeMenu* m, int i, float x, float y)
{
	const char* type = m->menu.controls[i].type;
	if (!strcmp(type, "AnimatedGaugeBar")) {
		svGauge(m, i, x, y);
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
	gSvRatio = NULL;
	gSvBarRow = NULL;
	gSvBoxW = NULL;
	gSvMenu = NULL;
	freeGlyph(&gSvWindow);
}

static void svText(FeMenu* m, int i, const char* text)
{
	if (i >= 0)
		snprintf(m->ctl[i].text, sizeof(m->ctl[0].text), "%s", text);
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
static struct {
	FeMenu* m;
	int     heroes[SV_HEROES], heroCount; // (gChars indices: the unlocked heroes, in the characters' order)
	int     selection, top;
	int     list, listGroup, name, sprite, level, levelIcon, crystals, gauge, levels, levelGroup;
	int     setCrystals[6], setTexts[3], setSquares[3];
	int     arrowUp, arrowDown;
	float   paletteTimer, idleTimer;
	// (CharSprite: the hero's player set in each palette its crystals unlock, sharing one copy of its sheets)
	char    spritePath[96];
	AnimSet spriteData, spriteViews[8];
	bool    spriteOk, spriteViewOk[8];
	Animator spriteAnim;
	int     spriteRow;
} gCrystals;

static void crystalsFreeSprite(void)
{
	for (int r = 7; r >= 0; r--)
		if (gCrystals.spriteViewOk[r]) {
			animFreeSheets(&gCrystals.spriteViews[r]);
			gCrystals.spriteViewOk[r] = false;
		}
	if (gCrystals.spriteOk)
		animDataFree(&gCrystals.spriteData);
	gCrystals.spriteOk = false;
	gCrystals.spritePath[0] = 0;
}

static const AnimSet* crystalsSpriteView(int row)
{
	if (!gCrystals.spriteOk || row < 1 || row > 7)
		return NULL;
	if (!gCrystals.spriteViewOk[row]) {
		bool ok = row == 1 ? animLoadSheets(&gCrystals.spriteViews[1], &gCrystals.spriteData, 1)
		                   : gCrystals.spriteViewOk[1] && animLoadSheetsShared(&gCrystals.spriteViews[row], &gCrystals.spriteData,
		                                                                        row, &gCrystals.spriteViews[1]);
		if (!ok)
			return NULL;
		gCrystals.spriteViewOk[row] = true;
	}
	return &gCrystals.spriteViews[row];
}

static void crystalsSpritePlay(const char* anim)
{
	if (!gCrystals.spriteOk)
		return;
	int a = animFind(&gCrystals.spriteData, anim);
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
	char path[96];
	snprintf(path, sizeof(path), "anim/Players/%s/%s.anm", ch->animProject, ch->animProject);
	if (strcmp(path, gCrystals.spritePath)) {
		crystalsFreeSprite();
		size_t size;
		void* blob = dataReadFile(path, &size);
		gCrystals.spriteOk = blob && animDataParse(&gCrystals.spriteData, blob, size);
		if (gCrystals.spriteOk) {
			snprintf(gCrystals.spritePath, sizeof(gCrystals.spritePath), "%s", path);
			animatorInit(&gCrystals.spriteAnim, &gCrystals.spriteData);
		}
	}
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
// apart): its face, level, gauge (the 3DS's: no crystals, the hero's panel shows them)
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
		svGauge(m, gauge, x + m->menu.controls[gauge].x, y + m->menu.controls[gauge].y);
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
}

// CharacterList's cursor (Cursor's Leftshort at the selected item) and stripes (Stripes' Leftshort at the others), under
// the rows: at the list's place, Offset (0, 25) apart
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
		if (k == gCrystals.selection && cursorSet >= 0)
			animDrawFrame(&gSets[cursorSet].view, 0, cursor, floorf(ox + d->x), floorf(y), DEPTH, false);
		else if (k != gCrystals.selection && stripesSet >= 0)
			animDrawFrame(&gSets[stripesSet].view, 0, stripes, floorf(ox + d->x), floorf(y), DEPTH, false);
	}
}

static bool crystalsOpen(void)
{
	memset(&gCrystals.heroes, 0, sizeof(gCrystals.heroes));
	FeMenu* m = menuOpen("CrystalCollection", NULL);
	if (!m)
		return false;
	gCrystals.m = m;
	gMenus[1] = m;
	svScreenOpen(m);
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
	// (drawn by hand: the list's rows, the power levels' list, the sprite)
	if (gCrystals.listGroup >= 0)
		m->ctl[gCrystals.listGroup].visible = false;
	if (gCrystals.levelGroup >= 0)
		m->ctl[gCrystals.levelGroup].visible = false;
	if (gCrystals.sprite >= 0)
		m->ctl[gCrystals.sprite].visible = false;
	svText(m, find(m, "Title", -1), str("mnuCrystals"));
	// (the 3DS's screen: the list at its left edge, the hero's panels at its right edge)
	float ox = (float)(SCREEN_W - HUD_W) / 2;
	const char* const right[] = { "CharacterData", "CrystalSets" };
	for (unsigned k = 0; k < 2; k++)
		svPlace(m, find(m, right[k], -1), m->menu.controls[find(m, right[k], -1)].x + ox, m->menu.controls[find(m, right[k], -1)].y);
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
	if (down & KEY_B) {
		playSound("Menus\\MainMenu_Back");
		audioStopMusic(0);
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
		crystalsUpdate();
	}
	if (gCrystals.arrowUp >= 0)
		m->ctl[gCrystals.arrowUp].visible = gCrystals.top > 0;
	if (gCrystals.arrowDown >= 0)
		m->ctl[gCrystals.arrowDown].visible = gCrystals.heroCount > SV_LIST_SHOWN;
	// (the sprite: the next palette the hero's crystals unlock every 1.5 s (ApplyNextValidPalette), Idlewait every 3 s)
	if (gCrystals.heroCount > 0) {
		const FeChar* ch = &gChars[gCrystals.heroes[gCrystals.selection]];
		gCrystals.paletteTimer -= dt;
		if (gCrystals.paletteTimer <= 0) {
			gCrystals.paletteTimer = 1.5f;
			int rows = gCrystals.spriteOk ? gCrystals.spriteData.hdr->paletteRows : 0;
			int r = gCrystals.spriteRow;
			for (int guard = 0; rows > 1 && guard < rows; guard++) {
				r = r + 1 < rows && r + 1 <= 7 ? r + 1 : 1;
				if (validPalette(ch, r))
					break;
			}
			gCrystals.spriteRow = r;
		}
		if (gCrystals.spriteOk) {
			int idle = animFind(&gCrystals.spriteData, "Idle");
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
	if (gCrystals.sprite >= 0) { // (CharSprite: facing left, its palette)
		const AnimSet* v = crystalsSpriteView(gCrystals.spriteRow);
		const MenuControlData* d = &m->menu.controls[gCrystals.sprite];
		if (v)
			animDrawFrame(v, 0, animatorFrame(&gCrystals.spriteAnim), floorf(ox + d->x + m->ctl[gCrystals.sprite].dx),
			              floorf(oy + d->y + m->ctl[gCrystals.sprite].dy), DEPTH, true);
	}
	drawPrompts(false, true); // (ActiveButtons: Cancel)
}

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
}

// ---- DimensionSkipMenu (after the character select: the level to start the run at, 1 to the highest reached) ----

// 0 picked (*level), -1 the app is closing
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
	// (Show: the Turtle Lair's music; StateVisible: SkipToLevel 1)
	audioPlayMusic("MISC_Turtle_Lair_Loop", "MISC_Turtle_Lair_Intro", true, true, 1);
	int skipMax = gSurvSkipLevelMax; // (GameSettings.SurvivalDimensionSkipLevelMax)
	int prev = 1;
	bool first = true;
	if (overlay >= 0)
		m->ctl[overlay].visible = false; // (Stop)
	Fade fade = { 1, 0, 1 };
	bool leaving = false;
	int result = -1;
	while (aptMainLoop()) {
		hidScanInput();
		testScreen("dimskip");
		u32 down = leaving ? 0 : hidKeysDown();
		if (fade.level <= 0 && !leaving) {
			prev = *level;
			if (down & KEY_UP) { // (PressedUp)
				if (++*level > maxLevel)
					*level = maxLevel;
			} else if (down & KEY_DOWN) {
				if (--*level < 1)
					*level = 1;
			} else if (down & KEY_A) { // (Accept: the music stopped, hidden: LaunchGame)
				playSound("Menus\\MainMenu_Confirm");
				audioStopMusic(0);
				leaving = true;
				fadeTo(&fade, 1, 1);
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
		if (portal >= 0 && m->ctl[portal].set >= 0 && m->ctl[portal].anim.finished) {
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
		fadeTick(&fade, FRAME_TIME);
		menuTick(m, FRAME_TIME);
		audioTick(FRAME_TIME);
		frameBegin(top);
		menuDraw(m, (float)(SCREEN_W - HUD_W) / 2, (float)(SCREEN_H - HUD_H) / 2);
		drawPrompts(true, false); // (ActiveButtons: Accept)
		frameEnd(&fade);
		if (leaving && fade.level >= 1) {
			result = 0;
			break;
		}
	}
	gMenus[0] = NULL;
	menuClose(m);
	svScreenClose();
	freeUnusedSets();
	return result;
}

// ---- SurvivalResultsMenu: the hero's crystals counted up, its power levels gained (their unlock banners), the run's
// score and time; then Try Again or Abandon ----

#define SV_BANNERS 4
typedef struct {
	bool  shown;
	float showTimer, animateTimer, shiftUp, y; // (y: its InitialPosition's)
	int   level, palette;   // (its power level; the palette square's row, 0 none)
	char  type[32], desc[48];
	int   crystals[2], crystalCount; // (a crystal set's dimensions' crystals: SurvivalCrystals indices)
} SvBanner;

static struct {
	SvBanner shown[SV_BANNERS];
	SvBanner queue[16];
	int      queued;
	float    showDuration;
} gSvBanners;

static void svBannerAdd(int level, const char* type, const char* desc, int palette, const int* dims, int dimCount)
{
	if (gSvBanners.queued >= 16)
		return;
	SvBanner* b = &gSvBanners.queue[gSvBanners.queued++];
	memset(b, 0, sizeof(*b));
	b->level = level;
	b->palette = palette;
	snprintf(b->type, sizeof(b->type), "%s", type);
	snprintf(b->desc, sizeof(b->desc), "%s", desc);
	for (int k = 0; k < dimCount && k < 2; k++)
		b->crystals[b->crystalCount++] = dims[k];
}

// CheckPowerLevelRewards: the power level these crystals reach exactly, its unlock's banner
static void svPowerLevelReward(int crystalCount)
{
	for (int i = 0; i < gSurvPowerCount; i++) {
		if (gSurvPower[i].crystals != crystalCount)
			continue;
		static const char* const kDesc[] = { "", "mnuPowerLevelUpNinjaPowerreward", "mnuPowerLevelUpHPreward",
		                                     "mnuPowerLevelUpLifereward", "mnuDimensionSkip", "mnuUnlockPalette" };
		int t = gSurvPower[i].type;
		if (t < 1 || t > 5)
			return;
		svBannerAdd(i + 1, str("mnuLevelUp"), str(kDesc[t]), t == SURV_UNLOCK_PALETTE ? gSurvPower[i].amount : 0, NULL, 0);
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
	const FeChar* ch = svChar(r->character);
	if (!ch)
		ch = &gChars[0];
	FeCtl* c = m->ctl;
	// Init and Reset: the title, the one player's progression, result and sprite (the others hidden)
	svText(m, find(m, "Title", -1), str(r->success ? "mnuCongratulations" : "mnuTryAgain"));
	char path[96], anim[48];
	for (int i = 0; i < 6; i++) {
		char n[48];
		snprintf(n, sizeof(n), "CrystalProgressionGroup%d", i);
		int g = find(m, n, -1);
		if (g >= 0)
			c[g].visible = i == 0;
		snprintf(n, sizeof(n), "ResultPlayer%d", i);
		int p = find(m, n, -1);
		if (p >= 0)
			c[p].visible = i == 0;
		snprintf(n, sizeof(n), "PlayerSprite%d", i);
		int s = find(m, n, -1);
		if (s >= 0)
			c[s].visible = i == 0;
		snprintf(n, sizeof(n), "PlayerSpriteUnderlay%d", i);
		s = find(m, n, -1);
		if (s >= 0)
			c[s].visible = false;
	}
	snprintf(path, sizeof(path), "anim/Menu/LevelComplete/%s/%s.anm", ch->internalName, ch->internalName);
	snprintf(anim, sizeof(anim), "%sportrait", ch->internalName);
	int progIcon = find(m, "CrystalProgressionPlayerIcon0", -1), resIcon = find(m, "ResultPlayer0", -1);
	if (progIcon >= 0) {
		ctlSetSet(&c[progIcon], path, r->palette);
		ctlPlay(&c[progIcon], anim);
	}
	if (resIcon >= 0) {
		ctlSetSet(&c[resIcon], path, r->palette);
		ctlPlay(&c[resIcon], anim);
	}
	int score0 = find(m, "Score0", -1);
	char num[32];
	snprintf(num, sizeof(num), "%d", r->score);
	svText(m, score0, num);
	int sprite = find(m, "PlayerSprite0", -1);
	if (sprite >= 0) { // (the hero, knocked down; Levelcompletecutsceneb after a success)
		char sp[96];
		snprintf(sp, sizeof(sp), "anim/Players/%s/%s.anm", ch->animProject, ch->animProject);
		ctlSetSet(&c[sprite], sp, r->palette);
		ctlPlay(&c[sprite], r->success ? "Levelcompletecutsceneb" : "KnockdownStunned");
	}
	int levelIcon0 = find(m, "LevelIcon0", -1);
	if (levelIcon0 >= 0)
		c[levelIcon0].color = ch->menuColor;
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
	// The progression: from the crystals before the run to the hero's now
	int startTotal = 0, target = 0;
	for (int k = 0; k < 6; k++) {
		startTotal += r->startingCrystals[k];
		target += r->crystals[k];
	}
	int displayed = startTotal, displayedLevel = survPowerLevel(startTotal);
	int count0 = find(m, "CrystalProgressionCount0", -1), gauge0 = find(m, "CrystalProgressionGauge0", -1);
	int value0 = find(m, "ProgressionLevelValue0", -1);
	int need, have;
	snprintf(num, sizeof(num), "%d", displayedLevel);
	svText(m, value0, num);
	if (survStrict(displayedLevel, displayed, &need, &have)) {
		snprintf(num, sizeof(num), "%d/%d", have, need);
		svText(m, count0, num);
		if (gauge0 >= 0)
			gSvRatio[gauge0] = need > 0 ? (float)have / (float)need : 0;
	} else {
		svText(m, count0, str("mnuMaxShort"));
		if (gauge0 >= 0)
			gSvRatio[gauge0] = 1;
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
	// one player's row (the game's 273 px hold two), its title centered over that)
	float ox = 0, oy = (float)(SCREEN_H - HUD_H) / 2;
	int title = find(m, "Title", -1);
	if (title >= 0)
		c[title].dx = (float)(SCREEN_W - HUD_W) / 2;
	int rightPanel = find(m, "CrystalProgression", -1);
	if (rightPanel >= 0 && gSvBoxW) {
		const MenuControlData* d = &m->menu.controls[rightPanel];
		gSvBoxW[rightPanel] = 141;
		int t = find(m, "CrystalProgressionTitle", rightPanel);
		if (t >= 0)
			c[t].dx = (float)d->x + 141.0f / 2 - (float)d->x - (float)d->box[2] / 2;
	}
	audioPlayMusic("Survival_Result", "Survival_Result_Intro", true, true, 1);
	enum { RES_ANIMATING, RES_IDLE } state = RES_ANIMATING;
	enum { LU_NONE, LU_WHITE, LU_VFX, LU_DONE } luDesired = LU_NONE, luCurrent = LU_NONE;
	int pendingGains = 0;
	float timer = 0, luTimer = 0;
	Fade fade = { 1, 0, 1 };
	bool leaving = false;
	int leaveResult = 1;
	bool paletteChecked = false;
	while (aptMainLoop()) {
		hidScanInput();
		testScreen("results");
		u32 down = leaving ? 0 : hidKeysDown();
		bool fadedIn = fade.level <= 0 && !leaving;
		// Accept / Cancel: while animating, skip to its end (Skip); then Try Again or Abandon
		bool skip = false;
		if (fadedIn && (down & (KEY_A | KEY_B))) {
			if (state == RES_ANIMATING) {
				skip = true;
			} else {
				playSound((down & KEY_A) ? "Menus\\MainMenu_Confirm" : "Menus\\MainMenu_Back");
				leaveResult = (down & KEY_A) ? 0 : 1;
				leaving = true;
				fadeTo(&fade, 1, 1);
				audioStopMusic(1);
			}
		}
		if (state == RES_ANIMATING && fadedIn) {
			// UpdateProgress: a crystal at a time (or all at once to skip), a level gained at its requirement
			for (int guard = 0; guard < (skip ? 1000 : 1); guard++) {
				bool progressing = false;
				if (pendingGains > 0 && !skip) {
					// UpdateLevelUp: the white icon and bar fading in over the level's, its sparkle, the level gained
					if (luDesired != LU_NONE) {
						luCurrent = luDesired;
						luDesired = LU_NONE;
						if (luCurrent == LU_WHITE) {
							if (lvIcon >= 0 && levelIcon0 >= 0) {
								c[lvIcon].visible = true;
								svPlace(m, lvIcon, m->menu.controls[levelIcon0].x + c[levelIcon0].dx,
								        m->menu.controls[levelIcon0].y + c[levelIcon0].dy);
								c[lvIcon].color = C2D_Color32(255, 255, 255, 0);
							}
							if (lvBar >= 0 && gauge0 >= 0) {
								c[lvBar].visible = true;
								svPlace(m, lvBar, m->menu.controls[gauge0].x + c[gauge0].dx, m->menu.controls[gauge0].y + c[gauge0].dy);
								c[lvBar].color = C2D_Color32(255, 255, 255, 0);
							}
							luTimer = 0;
						} else if (luCurrent == LU_VFX) {
							if (lvVfx >= 0 && levelIcon0 >= 0) {
								c[lvVfx].visible = true;
								svPlace(m, lvVfx, m->menu.controls[levelIcon0].x + c[levelIcon0].dx,
								        m->menu.controls[levelIcon0].y + c[levelIcon0].dy);
								animatorReplay(&c[lvVfx].anim);
							}
							playSound("Menus\\SideMissionComplete");
							// DoLevelGain
							displayedLevel++;
							snprintf(num, sizeof(num), "%d", displayedLevel);
							svText(m, value0, num);
							svPowerLevelReward(displayed);
							if (displayedLevel >= gSurvPowerCount) {
								svText(m, count0, str("mnuMaxShort"));
								if (gauge0 >= 0)
									gSvRatio[gauge0] = 1;
							}
						} else if (luCurrent == LU_DONE) {
							if (lvIcon >= 0)
								c[lvIcon].visible = false;
							if (lvBar >= 0)
								c[lvBar].visible = false;
						}
					}
					if (luCurrent == LU_WHITE) {
						luTimer += FRAME_TIME;
						float a = luTimer / 0.12f;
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
						pendingGains--;
						luCurrent = LU_NONE;
					}
					progressing = true;
				} else {
					timer -= skip ? 1.0f : FRAME_TIME;
					if (timer > 0) {
						progressing = true;
					} else {
						int req = survRequirement(displayedLevel);
						if (displayed >= req && displayedLevel < gSurvPowerCount) {
							int base = displayedLevel > 0 ? survRequirement(displayedLevel - 1) : 0;
							snprintf(num, sizeof(num), "%d/%d", req - base, req - base);
							svText(m, count0, num);
							if (gauge0 >= 0)
								gSvRatio[gauge0] = 1;
							if (skip) { // (DoLevelGain at once)
								displayedLevel++;
								snprintf(num, sizeof(num), "%d", displayedLevel);
								svText(m, value0, num);
								svPowerLevelReward(displayed);
								if (displayedLevel >= gSurvPowerCount) {
									svText(m, count0, str("mnuMaxShort"));
									if (gauge0 >= 0)
										gSvRatio[gauge0] = 1;
								}
							} else {
								pendingGains++;
								luDesired = LU_WHITE;
							}
							progressing = true;
						} else if (displayed < target) {
							displayed++;
							survStrict(displayedLevel, displayed, &need, &have);
							if (need <= 0)
								need = have;
							snprintf(num, sizeof(num), "%d/%d", have, need);
							svText(m, count0, num);
							timer = 1.0f / (gSurvCrystalCountSpeed > 0 ? gSurvCrystalCountSpeed : 4);
							if (gauge0 >= 0)
								gSvRatio[gauge0] = need > 0 ? (float)have / (float)need : 0;
							if (!skip)
								playSound("Menus\\CharacterSelection_Move");
							progressing = true;
						}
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
			// (StateAnimating's exit: CheckPaletteRewards, a crystal set completed this run: its palette's banner)
			paletteChecked = true;
			for (int set = 0; set < 3; set++) {
				int a = set * 2, b = a + 1;
				bool before = r->startingCrystals[a] > 0 && r->startingCrystals[b] > 0;
				bool now = r->crystals[a] > 0 && r->crystals[b] > 0;
				if (!before && now) {
					int dims[2] = { a, b };
					svBannerAdd(survPowerLevel(target), str("mnuSetReward"), str("mnuUnlockPalette"), set + 1, dims, 2);
				}
			}
		}
		// The unlock banners (UnlockBanner: in from 8 px down, faded in, shown a while, faded out; the ones under a
		// gone one moving up 23 px at 170 px/s; a queued one in the first free place)
		bool shifted = false;
		for (int k = 1; k < SV_BANNERS; k++)
			if (gSvBanners.shown[k].shown && !gSvBanners.shown[k - 1].shown) {
				gSvBanners.shown[k].shiftUp += 23;
				gSvBanners.shown[k - 1] = gSvBanners.shown[k];
				memset(&gSvBanners.shown[k], 0, sizeof(SvBanner));
				shifted = true;
			}
		for (int k = 0; k < SV_BANNERS; k++) {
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
		fadeTick(&fade, FRAME_TIME);
		menuTick(m, FRAME_TIME);
		audioTick(FRAME_TIME);
		frameBegin(top);
		menuDraw(m, ox, oy);
		// (the banners, drawn by hand from UnlockBannerGroup's parts)
		for (int k = 0; k < SV_BANNERS && bannerGroup >= 0; k++) {
			const SvBanner* b = &gSvBanners.shown[k];
			if (!b->shown)
				continue;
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
					                     floorf(ox + bx + m->menu.controls[parts[p]].x), floorf(oy + by + m->menu.controls[parts[p]].y),
					                     DEPTH, false, -1, p == 1 ? withAlpha(ch->menuColor, a) : white);
			int face = find(m, "UnlockPlayerIcon", bannerGroup);
			int fs = loadSet(path, r->palette), ff = svFirstFrame(fs, anim);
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
					snprintf(hp, sizeof(hp), "anim/HUD/PlayerHUD/%s/%s.anm", ch->internalName, ch->internalName);
					int ps = loadSet(hp, ch->survivalPalettes[b->palette - 1]);
					int pf = svFirstFrame(ps, "Palettesquare");
					int sq = find(m, "UnlockedPalette", bannerGroup);
					if (pf >= 0 && sq >= 0)
						animDrawFrameColored(&gSets[ps].view, 0, (uint32_t)pf, floorf(nx + 2 + fontMeasureWidth(dfnt, du) + 2 - 58 +
						                                                           (m->menu.controls[sq].x - m->menu.controls[ds].x) * 0),
						                     floorf(oy + by + m->menu.controls[sq].y), DEPTH, false, -1, white);
				}
			}
		}
		// (ButtonDisplay: Try Again and Abandon)
		Prompt p[2] = { { &gButtonA, NULL, str("mnuTryAgain") }, { &gButtonB, NULL, str("mnuContinueAbandon") } };
		drawPromptRow(p, 2, "NutshellNewsOutline", C2D_Color32(0, 80, 208, 255));
		frameEnd(&fade);
		if (leaving && fade.level >= 1) {
			result = leaveResult;
			break;
		}
	}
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
