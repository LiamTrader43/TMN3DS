// FootGuandao: a Foot soldier with a guandao that hurts whenever it idles, roams or seeks, blocks what's about to
// hit it, and gets its blade stuck for a while after a swing that misses. Included at the end of enemy.c.

static bool isGuandao(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_GUANDAO; }

// SetupGuandaoAlwaysHurt: its idle guandao's damage (specialAttack3)
static void guandaoSetupAlwaysHurt(Enemy* e) { e->c.currentAttackDamage = damageInfoGenerate(e->specialAttack3, &e->c.obj); }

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
		} else if (step == STEP_TICK && isAboutToGetHit(e, s)) { // (CanBlock)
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
	}
	return false;
}

// FootGuandao.OnAttackOutcome (after Character's): it hit something after all
static void guandaoOnAttackOutcome(Enemy* e, const AttackResult* r)
{
	if (r->valid && (r->result == RESULT_HURT || r->result == RESULT_KNOCKDOWN || r->result == RESULT_JUGGLE))
		e->hasAttackMissed = false;
}
