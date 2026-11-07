// FootWhip (a FootBasic): its attack is the whip, cracked at its target from range; caught, the player is held and
// hurt every so often (Player.StartWhipGrab) while the Foot pulls itself level with them. Up close it hits like a
// Foot soldier (a quick melee). Its whip attacks on a player are spaced out by GroupAttackDelayManager. Included at
// the end of enemy.c.

enum { WHIP_ATTACK = 40, WHIP_ATTACK_REMOTE, WHIP_GRAB, WHIP_ATTACK_MISS, WHIP_ATTACK_RECOVERY };

static bool isWhip(const Enemy* e) { return e->data->e.kind == ENEMY_FOOT_WHIP; }

// FootWhip.GetWhipAttackReach: as far as the whip's tip in its hold animation, less a little
static Rect whipAttackReach(const Enemy* e)
{
	const Character* c = &e->c;
	float x = 0;
	if (c->hasEquip) {
		const AnimSet* set = c->equip.set;
		int ai = animFind(set, "Whipgrabhold");
		if (ai >= 0) { // FindAnimationFirstAnchor
			const TanmAnim* an = &set->anims[ai];
			for (int f = 0; f < an->frameCount && x == 0; f++) {
				const TanmFrame* fr = &set->frames[an->firstFrame + f];
				bool found = false;
				for (uint32_t k = 0; k < fr->anchorCount && !found; k++) {
					const TanmAnchor* a = &set->anchors[fr->anchorFirst + k];
					if (!strcmp(animString(set, a->name), "WhipTip")) {
						x = (float)a->x;
						found = true;
					}
				}
				if (found)
					break;
			}
		}
	}
	return (Rect){ 0, 0, (int)x - 8, 1 };
}

// FootWhip.Reset (after FootBasic's): its reach is the whip's, its attack the whip
static void whipReset(Enemy* e)
{
	e->currentAttackReach = whipAttackReach(e);
	e->defaultAttack = e->specialAttack;
	e->isDoingRunInAttack = false;
	e->hasLassoBox = false;
}

// FootWhip.TryStartAttack: also not while another whip's attack on the target is too recent
static bool whipTryStartAttack(Enemy* e, Scene* s, bool priority)
{
	if (isReadyToAttack(e) && e->target && e->slot && e->slot->type == SLOT_ATTACK &&
	    sceneWhipAttackCanStart(s, e->target)) {
		if (needsTokenToAttack(e))
			return requestSlotToken(e, priority);
		return true;
	}
	return false;
}

static bool testWhipAttackGrab(const Enemy* e, const Player* p)
{
	// (a mutated player: hit instead of grabbed)
	return p && e->hasLassoBox && (playerIsMutationApplied(p) || charCanCurrentlyBeGrabbed(&p->c)) &&
	       hitsPlayer(e, e->lassoBox, e->specialAttack, p);
}

static void startWhipGrabRecovery(Enemy* e, Scene* s) { changeState(e, s, WHIP_ATTACK_RECOVERY); }

static void whipOnSpecialGrabVictimInterrupt(Enemy* e, Scene* s, struct Player* victim)
{
	if (victim && inState(e, WHIP_GRAB) && !isKO(e)) {
		C(e)->wasStateInterrupted = false;
		startWhipGrabRecovery(e, s);
	}
}

static bool whipRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	const LvlEnemyFields* f = F(e);
	switch (st) {
	case ENEMY_IDLE:
	case ENEMY_SEEKING:
		// FootWhip.StateIdle / StateSeeking: a quick melee first, up close
		if (step == STEP_TICK && tryQuickMeleeAttack(e, s, e->target)) {
			changeState(e, s, ENEMY_QUICK_MELEE_ATTACK);
			return true;
		}
		return false;
	case WHIP_ATTACK:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->currentAttack = e->specialAttack;
			charFaceObject(c, e->target ? &e->target->c.obj : NULL);
			startAttack(e, s);
			e->hasLassoBox = false;
			if (e->target)
				sceneWhipAttackStart(s, e->target);
			e->isDoingRunInAttack = e->isRunInAttack;
			break;
		case STEP_TICK:
			if (animIs(e, c->currentAttack->anim) && c->anim.finished) {
				play(e, c->currentAttack->animLoop);
				// The whip's tip (its weapon's first anchor, as it is now), a point
				float ax = 0, ay = 0;
				if (c->hasEquip) {
					const TanmFrame* fr = &c->equip.set->frames[animatorFrame(&c->equip)];
					if (fr->anchorCount > 0) {
						ax = (float)c->equip.set->anchors[fr->anchorFirst].x;
						ay = (float)c->equip.set->anchors[fr->anchorFirst].y;
					}
				}
				e->lassoBox = offsetExt(e, (Rect){ (int)ax, (int)ay, 1, 1 });
				e->hasLassoBox = true;
				if (testWhipAttackGrab(e, e->target)) {
					if (playerIsMutationApplied(e->target)) { // (a mutation's hurt by it, the whip comes back)
						charApplyAttackDirect(&e->target->c, s, e->target->c.obj.pos, &c->currentAttackDamage, -1);
						changeState(e, s, WHIP_ATTACK_RECOVERY);
					} else {
						changeState(e, s, WHIP_GRAB);
					}
				} else
					changeState(e, s, WHIP_ATTACK_MISS); // (message 67 to itself)
			} else {
				charUpdateAttack(c, s, dt, HOMING_NORMAL);
			}
			break;
		case STEP_DESTRUCTOR:
			enemyStopAttack(c, s, c->nextState == WHIP_GRAB);
			e->isDoingRunInAttack = false;
			break;
		}
		return true;
	case WHIP_GRAB:
		switch (step) {
		case STEP_CONSTRUCTOR:
			c->currentAttack = e->specialAttack;
			play(e, c->currentAttack->animLoop);
			if (e->target) {
				playerStartWhipGrab(e->target, e, c->currentAttack, f->whipGrabDamageDelay, f->whipGrabDamageRepetitions);
				e->snapToPositionY = e->target->c.obj.pos.y;
				float dy = e->target->c.obj.pos.y - pos(e).y;
				e->snapToPositionDir = (float)((dy > 0) - (dy < 0));
				c->speed.y = f->snapToPositionSpeed * e->snapToPositionDir;
				c->maxSpeed.y = c->speed.y;
			}
			c->wasStateInterrupted = true;
			break;
		case STEP_TICK:
			if (!e->target)
				startWhipGrabRecovery(e, s);
			break;
		case STEP_POSTTICK:
			if ((e->snapToPositionDir > 0 && pos(e).y >= e->snapToPositionY) ||
			    (e->snapToPositionDir < 0 && pos(e).y <= e->snapToPositionY)) {
				c->obj.pos.y = e->snapToPositionY;
				e->snapToPositionDir = 0;
				c->speed.y = 0;
				c->maxSpeed.y = 0;
			}
			break;
		case STEP_DESTRUCTOR:
			if (c->wasStateInterrupted && e->target)
				playerInterruptWhipGrab(e->target);
			enemyStopAttack(c, s, false);
			break;
		}
		return true;
	case WHIP_ATTACK_MISS:
		switch (step) {
		case STEP_CONSTRUCTOR:
			play(e, e->specialAttack->animLoop);
			c->localTimer = f->whipGrabMissDuration;
			break;
		case STEP_TICK:
			c->localTimer -= dt;
			if (c->localTimer <= 0)
				changeState(e, s, WHIP_ATTACK_RECOVERY);
			break;
		}
		return true;
	case WHIP_ATTACK_RECOVERY:
		switch (step) {
		case STEP_CONSTRUCTOR:
			play(e, e->specialAttack->animRecovery);
			break;
		case STEP_TICK:
			if (c->anim.finished)
				changeState(e, s, ENEMY_IDLE);
			break;
		}
		return true;
	}
	return false;
}
