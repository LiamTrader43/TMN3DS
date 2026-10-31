#include "howtoplay.h"

#include <math.h>
#include <string.h>

#include "camblock.h"
#include "enemy.h"

static HtpSequence* seqOf(SceneObject* o) { return (HtpSequence*)o; }

// ---- HowToPlayPlayerController ----

static void controllerRefresh(void* ctx);

static void controllerClearInput(HtpController* c)
{
	c->finished = true;
	c->actionCount = 0;
	c->delayTimer = c->delayDuration = c->holdTimer = c->holdDuration = 0;
	c->justPressed = c->isPressed = c->wasPressed = false;
	c->movementTarget = NULL;
}

static void controllerReset(HtpController* c)
{
	controllerClearInput(c);
	c->initialized = false;
}

static void controllerPrepareMovement(HtpController* c, SceneObject* target, float delay, float stoppingDistance)
{
	controllerClearInput(c);
	c->finished = false;
	c->delayDuration = delay;
	c->movementTarget = target;
	c->movementStoppingDistance = stoppingDistance;
}

// PrepareInput: its actions ("+" separated)
static void controllerPrepareInput(HtpController* c, const char* actions, float delay, float holdDuration)
{
	controllerClearInput(c);
	c->finished = false;
	for (const char* p = actions; *p && c->actionCount < 4;) {
		const char* e = strchr(p, '+');
		size_t n = e ? (size_t)(e - p) : strlen(p);
		if (n >= sizeof(c->actions[0]))
			n = sizeof(c->actions[0]) - 1;
		memcpy(c->actions[c->actionCount], p, n);
		c->actions[c->actionCount++][n] = 0;
		p += n + (e ? 1 : 0);
		if (!e)
			break;
	}
	c->delayDuration = delay;
	c->holdDuration = holdDuration;
}

static void controllerTick(HtpController* c, float dt)
{
	if (!c->finished) {
		c->delayTimer += dt;
		if (c->delayTimer >= c->delayDuration) {
			c->isPressed = true;
			if (c->movementTarget && c->owner) {
				float dx = c->movementTarget->pos.x - c->owner->c.obj.pos.x, dy = c->movementTarget->pos.y - c->owner->c.obj.pos.y;
				float sd = c->movementStoppingDistance;
				if (sd > 0 && dx * dx + dy * dy <= sd * sd)
					c->finished = true;
			} else {
				c->holdTimer += dt;
				if (c->holdTimer >= c->holdDuration) {
					c->finished = true;
					c->isPressed = false;
				}
			}
		}
	}
	c->justPressed = !c->wasPressed && c->isPressed;
	c->wasPressed = c->isPressed;
}

// Whether one of its actions is that one (and it isn't finished)
static bool controllerHas(const HtpController* c, const char* action)
{
	if (c->finished)
		return false;
	for (int i = 0; i < c->actionCount; i++)
		if (!strcmp(c->actions[i], action))
			return true;
	return false;
}

// The input as the player's reads of the controller find it now: IsTriggered / IsJustTriggered of its buttons'
// actions, GetDirection of the analog stick's (its move's actions, or towards its target), nothing on the d-pad
static void controllerRefresh(void* ctx)
{
	HtpController* c = ctx;
	PlayerInput* in = &c->input;
	memset(in, 0, sizeof(*in));
	static const struct { const char* action; uint8_t bit; } kButtons[] = {
		{ "PlayerJump", PLAYER_BUTTON_JUMP }, { "PlayerAttack", PLAYER_BUTTON_ATTACK },
		{ "PlayerBackflip", PLAYER_BUTTON_BACKFLIP }, { "PlayerSpecialAttack", PLAYER_BUTTON_SPECIAL },
		{ "PlayerTaunt", PLAYER_BUTTON_TAUNT }, { "PlayerCheerUpRevive", PLAYER_BUTTON_CHEER_UP },
	};
	for (size_t i = 0; i < sizeof(kButtons) / sizeof(kButtons[0]); i++)
		if (controllerHas(c, kButtons[i].action)) {
			if (c->isPressed)
				in->held |= kButtons[i].bit;
			if (c->justPressed)
				in->pressed |= kButtons[i].bit;
		}
	if (c->finished)
		return;
	if (c->movementTarget) { // (MovementAnalog towards it, while pressed, held or just pressed alike)
		if (c->isPressed && c->owner) {
			float dx = c->movementTarget->pos.x - c->owner->c.obj.pos.x, dy = c->movementTarget->pos.y - c->owner->c.obj.pos.y;
			if (dx != 0 || dy != 0) { // (NormalizedOrZero: Vector2.Normalize, times the inverse length; then y up)
				float inv = 1.0f / sqrtf(dx * dx + dy * dy);
				dx *= inv;
				dy *= inv;
			}
			in->analogX = in->analogPressedX = dx;
			in->analogY = in->analogPressedY = -dy;
		}
		return;
	}
	// (left before right, down before up)
	bool l = controllerHas(c, "PlayerMoveAnalogLeft"), r = controllerHas(c, "PlayerMoveAnalogRight");
	bool d = controllerHas(c, "PlayerMoveAnalogDown"), u = controllerHas(c, "PlayerMoveAnalogUp");
	in->analogX = l && c->isPressed ? -1.0f : r && c->isPressed ? 1.0f : 0;
	in->analogY = d && c->isPressed ? -1.0f : u && c->isPressed ? 1.0f : 0;
	in->analogPressedX = l && c->justPressed ? -1.0f : r && c->justPressed ? 1.0f : 0;
	in->analogPressedY = d && c->justPressed ? -1.0f : u && c->justPressed ? 1.0f : 0;
}

// ---- HowToPlaySequence ----

static const LevelGroups* gGroups; // (the level's: set by the host's scene setup, as for camera blocks)

static void flashAdd(HowToPlay* h, int action, float duration);
static void flashRemove(HowToPlay* h, int action);
static void hideCharacterPanels(HowToPlay* h) { h->characterPanels = false; }

static HtpController* freeController(HowToPlay* h)
{
	for (int i = 0; i < 4; i++) {
		bool used = false;
		for (int k = 0; k < h->allCount && !used; k++)
			used = (h->all[k].player && h->all[k].player->in == &h->controllers[i].input) ||
			       (h->all[k].secondPlayer && h->all[k].secondPlayer->in == &h->controllers[i].input);
		if (!used)
			return &h->controllers[i];
	}
	return &h->controllers[0];
}

static HtpController* controllerOf(HowToPlay* h, const Player* p)
{
	for (int i = 0; i < 4; i++)
		if (p && p->in == &h->controllers[i].input)
			return &h->controllers[i];
	return NULL;
}

// SpawnPlayer: the character's pooled player in the scene at pos, on a scripted controller
static Player* spawnPlayer(HowToPlay* h, const char* character, Vec3 pos)
{
	HtpController* c = freeController(h);
	controllerReset(c);
	Player* p = h->host.spawnPlayer(h->host.ctx, character, pos, c);
	if (p)
		p->htp.controlled = true;
	return p;
}

// SetupPlayer
static void setupPlayer(HtpSequence* q, Player* p, int index, bool flipped, int startingHP, int startingNP)
{
	HtpController* c = controllerOf(q->h, p);
	if (c) {
		c->owner = p;
		c->howToPlayerIndex = index;
	}
	playerStartGame(p);
	p->c.minHP = q->data->playerMinHP;
	p->c.hp = p->c.maxHP;
	p->htp.active = true;
	p->c.attackBoxesInflated = q->data->playerAlwaysHit; // (HowToPlayAlwaysHit)
	p->htp.allowBackAttacks = false;
	p->htp.disallowGrabbingEnemies = false;
	p->htp.invincibility = true;
	p->c.obj.flipped = flipped;
	if (startingHP >= 0)
		p->c.hp = startingHP;
	if (startingNP >= 0)
		p->ninjaPowerStacks = startingNP;
}

static void addPlayers(HtpSequence* q)
{
	const LvlHowToPlaySequence* d = q->data;
	if (q->reusedPlayer) {
		q->player = q->reusedPlayer;
		q->player->c.obj.flipped = false;
	} else {
		q->player = spawnPlayer(q->h, d->playerCharacter, q->obj.pos);
	}
	if (q->player)
		setupPlayer(q, q->player, 0, false, d->playerStartingHPEnabled ? d->playerStartingHPValue : -1,
		            d->playerStartingNPEnabled ? d->playerStartingNPValue : -1);
	if (d->secondPlayerCharacter[0]) {
		if (q->reusedSecondPlayer)
			q->secondPlayer = q->reusedSecondPlayer;
		else
			q->secondPlayer = spawnPlayer(q->h, d->secondPlayerCharacter,
			                              (Vec3){ d->secondPlayerSpawnPosition[0], d->secondPlayerSpawnPosition[1],
			                                      d->secondPlayerSpawnPosition[2] });
		if (q->secondPlayer)
			setupPlayer(q, q->secondPlayer, 1, true, d->playerStartingHPEnabled ? d->playerSecondStartingHPValue : -1,
			            d->playerStartingNPEnabled ? d->playerSecondStartingNPValue : -1);
	}
	q->playerEnterRequested = true;
	if (q->startedFromInterruption) {
		const HtpSequence* prev = q->previous >= 0 ? &q->h->all[q->previous] : NULL;
		// (the game compares the previous sequence's second character with itself: always equal)
		q->sequenceDelay = prev && strcmp(prev->data->playerCharacter, d->playerCharacter) ? 1.0f : 0.25f;
		q->startedFromInterruption = false;
		return;
	}
	if (!q->reusedPlayer && q->player)
		playerEnterHowToPlay(q->player);
	if (!q->reusedSecondPlayer && q->secondPlayer)
		playerEnterHowToPlay(q->secondPlayer);
}

static void despawnPlayer(HowToPlay* h, Player* p)
{
	playerForceIdle(p);
	HtpController* c = controllerOf(h, p);
	h->host.despawnPlayer(h->host.ctx, p);
	if (c)
		controllerReset(c);
}

static void removePlayers(HtpSequence* q)
{
	despawnPlayer(q->h, q->player);
	q->player = NULL;
	if (q->secondPlayer) {
		despawnPlayer(q->h, q->secondPlayer);
		q->secondPlayer = NULL;
	}
}

// The enemy group's members (the level's object indices) as the scene's objects
static int groupMembers(const HtpSequence* q, Scene* s, SceneObject** out, int max)
{
	int g = q->data->enemyGroup;
	if (!gGroups || g < 0 || g >= gGroups->groupCount)
		return 0;
	const LvlGroup* grp = &gGroups->groups[g];
	int n = 0;
	for (int k = 0; k < grp->memberCount && n < max; k++) {
		int idx = gGroups->members[grp->firstMember + k];
		if (idx >= 0 && idx < s->levelCount)
			out[n++] = s->level[idx];
	}
	return n;
}

// ResetWave: the group's objects out (and not active at the next reset)
static void resetWave(HtpSequence* q, Scene* s)
{
	SceneObject* m[HTP_MAX_WAVE];
	int n = groupMembers(q, s, m, HTP_MAX_WAVE);
	for (int i = 0; i < n; i++) {
		sceneSetActive(s, m[i], false);
		m[i]->startActive = false;
	}
}

// StartWave: the group's objects reset and in (an enemy as the sequence has it), then their PostReset
static void startWave(HtpSequence* q, Scene* s)
{
	SceneObject* m[HTP_MAX_WAVE];
	int n = groupMembers(q, s, m, HTP_MAX_WAVE);
	for (int i = 0; i < n; i++) {
		SceneObject* o = m[i];
		if (o->vt->reset)
			o->vt->reset(o, s);
		sceneSetActive(s, o, true);
		if (o->kind == OBJ_ENEMY)
			enemySetHowToPlay((Enemy*)o, q->data->enemyCanAttack, q->data->enemyCanMove, q->data->enemyHP);
		if (q->waveCount < HTP_MAX_WAVE)
			q->waveContent[q->waveCount++] = o;
	}
	for (int i = 0; i < n; i++)
		if (m[i]->vt->postReset)
			m[i]->vt->postReset(m[i], s);
}

static void nextEvent(HtpSequence* q)
{
	q->eventIndex++;
	q->eventTimer = 0;
	q->eventStarted = false;
}

static void updateEvent(HtpSequence* q, Scene* s, float dt)
{
	if (q->sequenceDelay > 0) {
		q->sequenceDelay -= dt;
		return;
	}
	if (q->eventIndex >= q->data->eventCount)
		return;
	const LvlHowToPlayEvent* ev = &q->data->events[q->eventIndex];
	bool done = false;
	HtpController* c = NULL;
	switch (ev->playerIndex) {
	case 0: c = controllerOf(q->h, q->player); break;
	case 1: c = controllerOf(q->h, q->secondPlayer); break;
	default: done = true; break;
	}
	if (!done) {
		switch (ev->type) {
		case HOWTOPLAY_EVENT_PLAYER_INPUT:
			if (!q->eventStarted) {
				if (c)
					controllerPrepareInput(c, ev->inputAction, ev->inputDelay, ev->inputHoldDuration);
				q->eventStarted = true;
			} else if (!c || c->finished) {
				done = true;
			}
			break;
		case HOWTOPLAY_EVENT_PLAYER_MOVEMENT:
			if (!q->eventStarted) {
				SceneObject* target = ev->movementTarget == HOWTOPLAY_TARGET_P1 ? (q->player ? &q->player->c.obj : NULL)
				                    : ev->movementTarget == HOWTOPLAY_TARGET_P2 ? (q->secondPlayer ? &q->secondPlayer->c.obj : NULL)
				                    : ev->movementTarget >= 0 && ev->movementTarget < s->levelCount ? s->level[ev->movementTarget]
				                                                                                : NULL;
				if (c)
					controllerPrepareMovement(c, target, ev->movementDelay, ev->movementStoppingDistance);
				q->eventStarted = true;
			} else if ((playerIsInStateGrab(q->player) && ev->movementStopOnGrab) || !c || c->finished) {
				done = true;
			}
			break;
		case HOWTOPLAY_EVENT_WAIT:
			if (!q->eventStarted) {
				if (ev->waitDramaticPauseDuration > 0)
					s->freezeFrameDuration = ev->waitDramaticPauseDuration;
				q->eventStarted = true;
			} else if ((ev->waitUntilHurt && q->player->htp.hasBeenHurt) || q->eventTimer >= ev->waitDuration) {
				done = true;
			}
			break;
		case HOWTOPLAY_EVENT_MAGNETIZE_ENEMIES:
			q->player->htp.allowBackAttacks = true;
			q->player->htp.disallowGrabbingEnemies = true;
			for (int i = 0; i < q->waveCount; i++) {
				SceneObject* o = q->waveContent[i];
				if (o->kind == OBJ_ENEMY && !enemyIsInStateKO((Enemy*)o) && !charIsDead(&((Enemy*)o)->c)) {
					((Enemy*)o)->htpCanAttack = false; // (pulled in, they no longer attack)
					enemyMagnetizeForHowToPlay((Enemy*)o, s);
				}
			}
			done = true;
			break;
		case HOWTOPLAY_EVENT_PLAYER_ATTACK_ALWAYS_HIT_ENABLE:
			q->player->c.attackBoxesInflated = true;
			done = true;
			break;
		}
	}
	if (done) {
		if (c)
			controllerClearInput(c);
		nextEvent(q);
		updateEvent(q, s, 0);
		if (c)
			controllerTick(c, 0);
	}
}

static void updateDisplayInput(HtpSequence* q, Scene* s, float dt)
{
	if (q->displayInputIndex >= q->data->inputCount || q->skipped)
		return;
	const LvlHowToPlayInput* di = &q->data->inputs[q->displayInputIndex];
	if (di->waitUntilHurt && !q->displayInputDidHurtReaction) {
		if (q->player->htp.hasBeenHurt && q->player->htp.hurtShouldPause) {
			q->player->htp.hurtDidPause = true;
			s->freezeFrameDuration = 1;
			q->displayInputDidHurtReaction = true;
		}
		return;
	}
	q->displayInputDelayTimer += dt;
	if (!(q->displayInputDelayTimer >= di->delay))
		return;
	const int32_t actions[4] = { di->action1, di->action2, di->action3, di->action4 };
	if (!q->displayInputStarted) {
		q->displayInputStarted = true;
		for (int k = 0; k < 4; k++)
			if (actions[k] >= 0)
				flashAdd(q->h, actions[k], di->holdDuration);
	}
	q->displayInputHoldTimer += dt;
	if (q->displayInputHoldTimer >= di->holdDuration) {
		for (int k = 0; k < 4; k++)
			if (actions[k] >= 0)
				flashRemove(q->h, actions[k]);
		q->displayInputIndex++;
		q->displayInputStarted = false;
		q->displayInputDelayTimer = q->displayInputHoldTimer = 0;
		q->displayInputDidHurtReaction = false;
	}
}

// PreparePlayerForReuse: a hop to where the next sequence wants it
static void preparePlayerForReuse(Player* p, Vec3 next)
{
	Vec3 pos = p->c.obj.pos, control = { next.x, next.y, next.z - 300.0f };
	float duration = 0.5f;
	if (pos.x != next.x)
		p->c.obj.flipped = next.x < pos.x;
	float dx = pos.x - next.x, dy = pos.y - next.y;
	if (sqrtf(dx * dx + dy * dy) < 16.0f) {
		control = next;
		duration = 0.25f;
	}
	playerStartHowToPlayHop(p, pos, next, control, duration, true);
}

static bool anyEnemyActive(const HtpSequence* q)
{
	for (int i = 0; i < q->waveCount; i++)
		if (q->waveContent[i]->kind == OBJ_ENEMY && q->waveContent[i]->active)
			return true;
	return false;
}

static void handleExit(HtpSequence* q, Scene* s)
{
	q->player->htp.invincibility = true;
	bool reused = false, reused2 = false;
	HtpSequence* next = q->next >= 0 ? &q->h->all[q->next] : NULL;
	Vec3 nextPos = next ? next->obj.pos : (Vec3){ 0, 0, 0 };
	Vec3 nextSecond = next ? (Vec3){ next->data->secondPlayerSpawnPosition[0], next->data->secondPlayerSpawnPosition[1],
	                                 next->data->secondPlayerSpawnPosition[2] } : (Vec3){ 0, 0, 0 };
	if (next) {
		if (q->player && q->player->c.obj.active && q->player->c.obj.visibleOnScreen) {
			if (!strcmp(q->data->playerCharacter, next->data->playerCharacter)) {
				preparePlayerForReuse(q->player, nextPos);
				next->reusedPlayer = q->player;
				reused = true;
			} else if (!strcmp(q->data->playerCharacter, next->data->secondPlayerCharacter)) {
				preparePlayerForReuse(q->player, nextSecond);
				next->reusedSecondPlayer = q->player;
				reused = true;
			}
		}
		if (q->secondPlayer && q->secondPlayer->c.obj.active && q->secondPlayer->c.obj.visibleOnScreen) {
			if (!strcmp(q->data->secondPlayerCharacter, next->data->playerCharacter)) {
				preparePlayerForReuse(q->secondPlayer, nextPos);
				next->reusedPlayer = q->secondPlayer;
				reused2 = true;
			} else if (!strcmp(q->data->secondPlayerCharacter, next->data->secondPlayerCharacter)) {
				preparePlayerForReuse(q->secondPlayer, nextSecond);
				next->reusedSecondPlayer = q->secondPlayer;
				reused2 = true;
			}
		}
	}
	if (!reused && q->player && q->player->c.obj.active) {
		if (q->player->c.obj.visibleOnScreen)
			playerExitHowToPlay(q->player);
		else if (q->secondPlayer) // (the game's: the second player out, for the first off screen)
			q->secondPlayer->c.obj.active = false;
	}
	if (!reused2 && q->secondPlayer && q->secondPlayer->c.obj.active) {
		if (q->secondPlayer->c.obj.visibleOnScreen)
			playerExitHowToPlay(q->secondPlayer);
		else
			q->secondPlayer->c.obj.active = false;
	}
	for (int i = 0; i < q->waveCount; i++) {
		SceneObject* o = q->waveContent[i];
		if (o->kind == OBJ_ENEMY && !enemyIsInStateKO((Enemy*)o) && !charIsDead(&((Enemy*)o)->c))
			enemyDespawnJumpAway((Enemy*)o, s);
	}
	q->playerExitRequested = true;
}

// InterruptSequence: the page flipped (its flashes gone, its enemies out at once)
static void interruptSequence(HtpSequence* q, Scene* s)
{
	q->interrupted = true;
	q->h->flashCount = 0; // (ClearActionFlashes)
	for (int i = 0; i < q->waveCount; i++)
		if (q->waveContent[i]->kind == OBJ_ENEMY)
			sceneSetActive(s, q->waveContent[i], false);
}

static void handleCleanup(HtpSequence* q, Scene* s)
{
	HtpSequence* next = q->next >= 0 ? &q->h->all[q->next] : NULL;
	if ((q->player && (!next || !next->reusedPlayer)) || q->interrupted)
		removePlayers(q);
	for (int i = 0; i < q->waveCount; i++)
		sceneSetActive(s, q->waveContent[i], false);
	// (the effects, if interrupted, the projectiles, breakables and hazards out)
	for (int i = 0; i < s->objectCount; i++) {
		SceneObject* o = s->objects[i];
		if (((o->kind == OBJ_FX || o->kind == OBJ_PARTICLEFX) && q->interrupted) || o->kind == OBJ_PROJECTILE ||
		    o->kind == OBJ_BREAKABLE || o->kind == OBJ_HAZARD)
			sceneSetActive(s, o, false);
	}
	q->obj.active = false;
}

static void sequenceTick(SceneObject* o, Scene* s, float dt);

static void sequenceReset(SceneObject* o, Scene* s)
{
	HtpSequence* q = seqOf(o);
	if (q->player && !q->reusedPlayer)
		removePlayers(q);
	o->active = o->startActive; // (GameObject2d.Reset)
	q->previous = q->next = -1;
	q->reusedPlayer = q->reusedSecondPlayer = NULL;
	q->h = NULL;
	q->interrupted = q->skipped = q->flipBackRequested = q->flipNextRequested = q->startedFromInterruption = false;
	q->player = NULL;
	q->eventIndex = 0;
	q->eventTimer = 0;
	q->eventStarted = false;
	q->sequenceDelay = 0;
	q->startedSequence = q->showingHUD = false;
	q->playerEnterRequested = q->playerEnterCompleted = q->playerExitRequested = false;
	q->displayInputIndex = 0;
	q->displayInputStarted = false;
	q->displayInputDelayTimer = q->displayInputHoldTimer = 0;
	q->displayInputDidHurtReaction = false;
	resetWave(q, s);
	q->waveCount = 0;
}

static void sequenceTick(SceneObject* o, Scene* s, float dt)
{
	HtpSequence* q = seqOf(o);
	if (!q->h)
		return;
	if (q->startedSequence && q->data->showPlayerHUD && !q->showingHUD) {
		// (ShowCharacterPanels)
		q->h->characterPanels = true;
		q->h->panelPlayers[0] = q->player;
		q->h->panelPlayers[1] = q->secondPlayer;
		q->h->panelsRadical = q->data->playerRadicalMode != 0;
		q->h->panelsSerial++;
		q->showingHUD = true;
	}
	if (!q->startedSequence) {
		addPlayers(q);
		hideCharacterPanels(q->h);
		startWave(q, s);
		q->startedSequence = true;
	}
	if (!q->player)
		return;
	Player* p = q->player;
	if (q->playerEnterRequested && !q->playerEnterCompleted) {
		if (playerHowToPlayHopping(p) || (q->secondPlayer && playerHowToPlayHopping(q->secondPlayer)))
			return;
		p->htp.invincibility = !q->data->playerCanBeHurt;
		p->htp.hasBeenHurt = false;
		p->htp.hurtReactionDelayTimer = 0;
		p->htp.hurtShouldPause = p->htp.hurtDidPause = false;
		p->htp.escapeRollOnHit = q->data->playerHurtEscapeRoll;
		p->htp.wakeUpRollOnHit = q->data->playerHurtWakeUpRoll;
		p->htp.quickStandOnHit = q->data->playerHurtQuickStand;
		p->htp.radicalMode = q->data->playerRadicalMode;
		q->playerEnterCompleted = true;
	}
	updateDisplayInput(q, s, dt);
	if (s->freezeFrameDuration > 0)
		return;
	// (CheckSkip: nothing; CheckFlipBack and CheckFlipNext: the local player's LB and RB; their buttons' flash isn't
	// drawn, the HUD having DisableButtonFlashRendering on)
	if (!q->interrupted && q->canFlipBack && q->h->flipBackPressed) {
		interruptSequence(q, s);
		q->flipBackRequested = true;
	}
	if (!q->interrupted && q->canFlipForward && q->h->flipNextPressed) {
		interruptSequence(q, s);
		q->flipNextRequested = true;
	}
	q->eventTimer += dt;
	if (q->eventIndex < q->data->eventCount && !q->interrupted) {
		updateEvent(q, s, dt);
		return;
	}
	if (!q->playerExitRequested && !q->interrupted)
		handleExit(q, s);
	if (((q->playerExitRequested && (!playerHowToPlayHopping(p) || !p->c.obj.active)) || q->interrupted) &&
	    !anyEnemyActive(q))
		handleCleanup(q, s);
}

static const ObjectVT sequenceVT = {
	.reset = sequenceReset,
	.tick = sequenceTick,
};

// ---- HowToPlay (the HUD's part that runs the sequences) ----

static void flashRemove(HowToPlay* h, int action)
{
	for (int i = h->flashCount - 1; i >= 0; i--)
		if (h->flashes[i].action == action) {
			memmove(&h->flashes[i], &h->flashes[i + 1], sizeof(h->flashes[0]) * (size_t)(h->flashCount - i - 1));
			h->flashCount--;
		}
}

static void flashAdd(HowToPlay* h, int action, float duration)
{
	flashRemove(h, action);
	if (h->flashCount < HTP_MAX_FLASHES)
		h->flashes[h->flashCount++] = (HtpFlash){ action, duration };
	h->flashArrowVisible = true; // (the "Buttonarrow" animation replayed)
	h->flashSerial++;
}

// UpdateActionFlashes (its arrow's animation ticked by the HUD while it's visible, after this)
static void flashesTick(HowToPlay* h, float dt)
{
	if (h->flashCount == 0)
		h->flashArrowVisible = false;
	for (int i = h->flashCount - 1; i >= 0; i--) {
		h->flashes[i].duration -= dt;
		if (h->flashes[i].duration <= 0) {
			memmove(&h->flashes[i], &h->flashes[i + 1], sizeof(h->flashes[0]) * (size_t)(h->flashCount - i - 1));
			h->flashCount--;
		}
	}
}

void howToPlayInit(HowToPlay* h, Scene* s, const HtpHost* host, bool story)
{
	memset(h, 0, sizeof(*h));
	h->scene = s;
	h->host = *host;
	h->story = story;
	h->current = -1;
}

void howToPlaySetGroups(const LevelGroups* groups) { gGroups = groups; }

SceneObject* howToPlayAddSequence(HowToPlay* h, const LvlObject* o, const LvlHowToPlaySequence* data)
{
	if (h->allCount >= HTP_MAX_SEQUENCES)
		return NULL;
	HtpSequence* q = &h->all[h->allCount++];
	memset(q, 0, sizeof(*q));
	q->obj.vt = &sequenceVT;
	q->obj.kind = OBJ_HOWTOPLAY_SEQUENCE;
	q->obj.name = o->name;
	q->obj.pos = q->obj.initialPos = (Vec3){ o->pos[0], o->pos[1], o->pos[2] };
	q->obj.active = q->obj.startActive = o->startActive != 0;
	q->obj.initialized = true;
	q->data = data;
	q->name = o->name;
	q->previous = q->next = -1;
	return &q->obj;
}

static int cmpName(const void* a, const void* b, void* ctx)
{
	const HowToPlay* h = ctx;
	return strcmp(h->all[*(const int*)a].name, h->all[*(const int*)b].name);
}

void howToPlayReset(HowToPlay* h)
{
	h->state = 0;
	h->current = -1;
	h->flashCount = 0;
	h->characterPanels = false;
	h->panelPlayers[0] = h->panelPlayers[1] = NULL;
	h->flashArrowVisible = false;
	h->noteTextDelayTimer = 0;
	h->noteTextDelayFinished = false;
	h->exited = h->skipTriggered = false;
	for (int i = 0; i < 4; i++)
		controllerReset(&h->controllers[i]);
	// (the sequences in name order, the arcade's left out; the first can't flip back, the last forward; out)
	h->count = 0;
	for (int i = 0; i < h->allCount; i++)
		h->order[h->count++] = i;
	for (int i = 1; i < h->count; i++) // (insertion sort: List.Sort's result for distinct names)
		for (int k = i; k > 0 && cmpName(&h->order[k - 1], &h->order[k], h) > 0; k--) {
			int t = h->order[k];
			h->order[k] = h->order[k - 1];
			h->order[k - 1] = t;
		}
	for (int i = h->count - 1; i >= 0; i--) {
		HtpSequence* q = &h->all[h->order[i]];
		q->canFlipBack = q->canFlipForward = true;
		if (q->data->hideInArcadeMode && !h->story) {
			memmove(&h->order[i], &h->order[i + 1], sizeof(h->order[0]) * (size_t)(h->count - i - 1));
			h->count--;
		}
	}
	if (h->count > 0) {
		h->all[h->order[0]].canFlipBack = false;
		h->all[h->order[h->count - 1]].canFlipForward = false;
	}
	for (int i = 0; i < h->count; i++) {
		HtpSequence* q = &h->all[h->order[i]];
		q->obj.startActive = false;
		q->obj.active = false;
	}
	h->sequenceIndex = 0;
}

const LvlHowToPlaySequence* howToPlayCurrent(const HowToPlay* h)
{
	return h->current >= 0 ? h->all[h->current].data : NULL;
}

static bool startNext(HowToPlay* h, bool flipBack, bool flipNext);

// StateHowToPlay's tick: the next sequence started once the current one's done (or the How To Play exited), then the
// hold to skip's exit
static void stateHowToPlayTick(HowToPlay* h)
{
	bool flipBack = false, flipNext = false;
	if (h->current >= 0) {
		HtpSequence* cur = &h->all[h->current];
		flipBack = cur->flipBackRequested;
		flipNext = cur->flipNextRequested;
		if (!cur->obj.active)
			h->current = -1;
	}
	if (h->current < 0 && !startNext(h, flipBack, flipNext))
		return;
	if (h->skipTriggered) // (_howToSkipControl.Triggered)
		h->exited = true;
}

// StateHowToPlay's tick without a current sequence: the next one started (its index flipped back or forward first);
// false once there's none (Exit)
static bool startNext(HowToPlay* h, bool flipBack, bool flipNext)
{
	Scene* s = h->scene;
	if (flipBack) {
		if (h->sequenceIndex < 2)
			h->sequenceIndex = 2;
		h->sequenceIndex -= 2;
	} else if (flipNext && h->sequenceIndex > h->count - 1) {
		h->sequenceIndex = h->count - 1;
	}
	if (h->sequenceIndex >= h->count || (h->sequenceIndex != 0 && h->all[h->order[h->sequenceIndex - 1]].skipped)) {
		h->exited = true; // (Exit: to the character select)
		return false;
	}
	int qi = h->order[h->sequenceIndex];
	HtpSequence* q = &h->all[qi];
	hideCharacterPanels(h);
	Player* reused = q->reusedPlayer;
	Player* reused2 = q->reusedSecondPlayer;
	sequenceReset(&q->obj, s);
	q->startedFromInterruption = flipBack || flipNext;
	if (q->startedFromInterruption) {
		q->reusedPlayer = q->reusedSecondPlayer = NULL;
	} else {
		q->reusedPlayer = reused;
		q->reusedSecondPlayer = reused2;
	}
	q->h = h;
	q->obj.active = true;
	if (h->sequenceIndex > 0)
		q->previous = h->order[h->sequenceIndex - 1];
	if (h->sequenceIndex < h->count - 1)
		q->next = h->order[h->sequenceIndex + 1];
	h->current = qi;
	h->noteTextDelayTimer = q->data->noteTextDelay;
	h->noteTextDelayFinished = false;
	h->flashCount = 0; // (ClearActionFlashes)
	h->sequenceSerial++; // (the HUD's texts: its progress, controls, notes)
	h->sequenceIndex++;
	return true;
}

void howToPlayHudTick(HowToPlay* h, float dt)
{
	Scene* s = h->scene;
	// (GameHUD.Tick: its FSM: StateInitializing on to StateHowToPlay, whose tick starts the sequences; Exit switches
	// contexts, the HUD ticking on until then)
	if (h->state == 0) {
		h->state = 1;
		h->current = -1;
	} else if (!h->exited) {
		stateHowToPlayTick(h);
	}
	// (IgnoreFreezeFrame: a freeze frame on, the current sequence's tick here too)
	if (s->freezeFrameDuration > 0 && h->current >= 0)
		sequenceTick(&h->all[h->current].obj, s, dt);
	// (_hud.Tick: the RadicalMode group's animations while it's shown; then _radicalModeHUD.Tick, open, the scene not held)
	for (int i = 0; i < s->playerCount; i++)
		playerRadicalHudMenuTick(s->players[i], dt);
	for (int i = 0; i < s->playerCount; i++)
		playerRadicalHudTick(s->players[i], dt);
	flashesTick(h, dt);
	h->noteTextDelayTimer -= dt;
	if (h->noteTextDelayTimer <= 0 && !h->noteTextDelayFinished)
		h->noteTextDelayFinished = true;
}

void howToPlayControllersTick(HowToPlay* h, float dt)
{
	for (int i = 0; i < 4; i++)
		if (h->controllers[i].owner)
			controllerTick(&h->controllers[i], dt);
}

void howToPlayRefreshInput(HtpController* c) { controllerRefresh(c); }

int howToPlayPlayerIndex(HowToPlay* h, const Player* p)
{
	HtpController* c = controllerOf(h, p);
	return c ? c->howToPlayerIndex : -1;
}
