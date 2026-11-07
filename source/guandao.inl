// FootGuandao: a Foot soldier with a guandao that hurts whenever it idles, roams or seeks, blocks what's about to
// hit it, and gets its blade stuck for a while after a swing that misses. Included at the end of enemy.c.

// (FootTorch and FootHammer: FootGuandaos too)
static bool isGuandao(const Enemy* e)
{
	return F(e)->kind == ENEMY_FOOT_GUANDAO || F(e)->kind == ENEMY_FOOT_TORCH || F(e)->kind == ENEMY_FOOT_HAMMER;
}
static bool isTorch(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_TORCH; }
enum { TORCH_POKE_ATTACK = 41 };

// SetupGuandaoAlwaysHurt: its idle guandao's damage (specialAttack3; CanAlwaysHurt: not FootHammer's)
static void guandaoSetupAlwaysHurt(Enemy* e)
{
	if (F(e)->kind != ENEMY_FOOT_HAMMER)
		e->c.currentAttackDamage = damageInfoGenerate(e->specialAttack3, &e->c.obj);
}

static void guandaoStateStuck(Enemy* e, Scene* s, int step, float dt)
{
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, F(e)->stuckLoop);
		c->localTimer = F(e)->stuckDuration;
		break;
	case STEP_TICK:
		if (c->localTimer > 0) {
			c->localTimer -= dt;
			if (c->localTimer <= 0) {
				play(e, F(e)->stuckRecover);
				guandaoSetupAlwaysHurt(e);
			}
		} else if (c->anim.finished) {
			e->hasAttackMissed = false;
			onAttackEnd(e, s);
		}
		break;
	case STEP_DESTRUCTOR:
		e->hasAttackMissed = false;
		c->currentAttackDamage.valid = false;
		break;
	}
}

// FootGuandao's states and its overrides of EnemySpawn's (true: handled)
static bool guandaoRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	Character* c = C(e);
	switch (st) {
	case ENEMY_IDLE:
	case ENEMY_SEEKING:
		if (step == STEP_CONSTRUCTOR) {
			guandaoSetupAlwaysHurt(e);
		} else if (step == STEP_TICK && !isTorch(e) && isAboutToGetHit(e, s)) { // (CanBlock: not FootTorch's)
			changeState(e, s, ENEMY_BLOCKING);
			return true;
		} else if (step == STEP_DESTRUCTOR) {
			c->currentAttackDamage.valid = false;
		}
		return false;
	case ENEMY_ROAMING:
		if (step == STEP_CONSTRUCTOR)
			guandaoSetupAlwaysHurt(e);
		else if (step == STEP_DESTRUCTOR)
			c->currentAttackDamage.valid = false;
		return false;
	case GUANDAO_STUCK:
		guandaoStateStuck(e, s, step, dt);
		return true;
	case TORCH_POKE_ATTACK: // FootTorch.StatePokeAttack
		if (!isTorch(e))
			return false;
		if (step == STEP_CONSTRUCTOR)
			c->currentAttack = e->specialAttack2;
		baseStateAttack(e, s, step, dt);
		return true;
	}
	return false;
}

// FootGuandao.OnAttackOutcome (after Character's): it hit something after all; FootTorch's (after that): burnt counts
// too, and a poke it set off has it poke
static void guandaoOnAttackOutcome(Enemy* e, Scene* s, const AttackResult* r)
{
	if (r->valid && (r->result == RESULT_HURT || r->result == RESULT_KNOCKDOWN || r->result == RESULT_JUGGLE))
		e->hasAttackMissed = false;
	if (!isTorch(e) || !r->valid)
		return;
	if (r->result == RESULT_HURT || r->result == RESULT_KNOCKDOWN || r->result == RESULT_BURNT)
		e->hasAttackMissed = false;
	else if (r->victim && r->result == RESULT_POKE_TRIGGERED)
		changeState(e, s, TORCH_POKE_ATTACK);
}

// FootTorch.OnAttackEnd (before FootGuandao's): a miss leaves fire where its torch is (its weapon's first anchor)
static void torchOnAttackEnd(Enemy* e, Scene* s)
{
	if (!isTorch(e) || !e->hasAttackMissed || !e->specialAttack)
		return;
	Character* c = C(e);
	float ax = 0, ay = 0;
	if (c->hasEquip && c->equip.set) {
		const TanmFrame* fr = &c->equip.set->frames[animatorFrame(&c->equip)];
		if (fr->anchorCount > 0) {
			ax = c->equip.set->anchors[fr->anchorFirst].x;
			ay = c->equip.set->anchors[fr->anchorFirst].y;
		}
	}
	// (Position + anchor.To3D().InvertFacing(IsFacingRight), 0.1 in front)
	Vec3 v = { c->obj.pos.x + (c->obj.flipped ? -ax : ax), c->obj.pos.y, c->obj.pos.z - ay };
	projectileSpawn(s, &c->obj, e->specialAttack, (Vec3){ v.x, v.y + 0.1f, v.z }, (Vec3){ 0, 0, 0 });
}
