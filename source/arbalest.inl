// FootArbalest: a Foot soldier with a crossbow. It keeps its distance and shoots a bolt, then reloads before it
// can shoot again; a target close by gets a quick melee hit instead. Its crossbow plays "Loaded" animations while it
// has a bolt, and an ammo animator shows the bolt. Included at the end of enemy.c.



static bool isArbalest(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_ARBALEST; }

// FootArbalest.PlayEquipmentAnimation: "<name>Loaded" unless firing, out of bolts or retreating
static const char* arbalestEquipmentAnimName(const Character* c, const char* name, char* buf, size_t size)
{
	const Enemy* e = (const Enemy*)c;
	if (!isArbalest(e) || !strcmp(name, "Fire") || e->mustReload || strstr(name, "Retreat"))
		return name;
	snprintf(buf, size, "%sLoaded", name);
	return buf;
}

// FootArbalest.Init: its ammo animator, on its crossbow's set
static void arbalestInit(Enemy* e, const AnimSet* equipSet)
{
	if (!equipSet)
		return;
	animatorInit(&e->ammoAnim, equipSet);
	e->ammoAnim.audible = NULL; // (its IsVisibleOnScreen follows the arbalest's; never told its audibility)
	e->c.ammo = &e->ammoAnim;
}

// FootArbalest.Reset (before the rest): its ammo reset and stopped
static void arbalestPreReset(Enemy* e)
{
	if (e->c.ammo) {
		animatorReset(e->c.ammo);
		animatorStop(e->c.ammo);
	}
}

// FootArbalest.Reset (after the rest): the shot its default attack, reach as far as its range
static void arbalestReset(Enemy* e)
{
	e->mustReload = false;
	e->currentAttackReach = (Rect){ 0, 0, (int)F(e)->arbalestRange.max, 1 };
}

static void arbalestStateReloading(Enemy* e, Scene* s, int step, float dt)
{
	(void)dt;
	Character* c = C(e);
	switch (step) {
	case STEP_CONSTRUCTOR:
		play(e, "ArbaletReload");
		c->wasStateInterrupted = true;
		break;
	case STEP_TICK:
		if (c->anim.finished) {
			c->wasStateInterrupted = false;
			changeState(e, s, ENEMY_IDLE);
		}
		break;
	case STEP_DESTRUCTOR:
		if (!c->wasStateInterrupted)
			e->mustReload = false;
		break;
	}
}

// FootArbalest's states and its overrides of EnemySpawn's (true: handled)
static bool arbalestRunState(Enemy* e, Scene* s, uint8_t st, int step, float dt)
{
	switch (st) {
	case ENEMY_IDLE:
		if (step == STEP_TICK) {
			if (e->mustReload) {
				changeState(e, s, ARBALEST_RELOADING);
				return true;
			}
			if (tryQuickMeleeAttack(e, s, e->target)) {
				changeState(e, s, ENEMY_QUICK_MELEE_ATTACK);
				return true;
			}
		}
		return false;
	case ENEMY_SEEKING:
		if (step == STEP_TICK && tryQuickMeleeAttack(e, s, e->target)) {
			changeState(e, s, ENEMY_QUICK_MELEE_ATTACK);
			return true;
		}
		return false;
	case ARBALEST_RELOADING:
		arbalestStateReloading(e, s, step, dt);
		return true;
	}
	return false;
}
