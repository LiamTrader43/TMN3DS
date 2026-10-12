// FootBallAndChain: a Foot soldier whose spinning ball hurts whenever it idles, roams or seeks. Included at the end
// of enemy.c.

static bool isBallAndChain(const Enemy* e) { return F(e)->kind == ENEMY_FOOT_BALL_AND_CHAIN; }

// FootBallAndChain.StateIdle/StateRoaming/StateSeeking, before EnemySpawn's: the ball's damage (its idle attack:
// specialAttack) while in them
static void ballChainBeforeState(Enemy* e, uint8_t st, int step)
{
	Character* c = C(e);
	if (st != ENEMY_IDLE && st != ENEMY_ROAMING && st != ENEMY_SEEKING)
		return;
	if (step == STEP_CONSTRUCTOR)
		c->currentAttackDamage = damageInfoGenerate(e->specialAttack, &c->obj); // SetupBallAndChainAlwaysHurt
	else if (step == STEP_DESTRUCTOR)
		c->currentAttackDamage.valid = false;
}

// FootBallAndChain.HorizontalFlipped: turning, the spinning ball jumps half a turn
static void ballChainOnSetFlipped(Character* c, bool flipped)
{
	(void)flipped;
	if (c->hasEquip && c->equip.set && strcmp(animatorName(&c->equip), "Spin") == 0) {
		int count = (int)c->equip.set->anims[c->equip.anim].frameCount;
		animatorSetFrame(&c->equip, (c->equip.frame + 4) % count);
	}
}

// FootBallAndChain.PlayAnimation: an animation whose ball spins keeps the spin going where it was
static bool ballChainPlayAnimation(Character* c, const char* name, bool keepFrame, float speed)
{
	if (!c->hasEquip)
		return false;
	const LvlEquipPair* pair = NULL;
	for (int i = 0; i < c->equipPairCount; i++)
		if (!strcmp(c->equipPairs[i].anim, name)) { // (StringA == animation: exact)
			pair = &c->equipPairs[i];
			break;
		}
	if (!pair || strcmp(pair->equipmentAnim, "Spin") != 0)
		return false;
	int frame = c->equip.frame;
	float delay = c->equip.delay;
	charPlayAnimationBase(c, name, keepFrame, speed);
	animatorSetFrame(&c->equip, frame);
	c->equip.delay = delay;
	return true;
}
