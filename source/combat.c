#include "combat.h"
#include "snapshot.h"

#include <math.h>
#include <string.h>

#include "settings.h"

GameSettings gSettings;

const AttackStats* attackFind(const AttackList* list, const char* name)
{
	for (int i = 0; i < list->count; i++)
		if (!strcmp(list->attacks[i].name, name))
			return &list->attacks[i];
	return NULL;
}

const AttackStats* attackAt(const AttackList* list, int index)
{
	if (index < 0 || index >= list->count) // -1: none
		return NULL;
	return &list->attacks[index];
}

// DamageInfo._nextAttackID: one counter for every attack in the game.
static int32_t nextAttackId = 1;

void combatSnapStatics(void) { SNAP_STATIC(nextAttackId, int32_t); }

static int32_t newAttackId(void)
{
	int32_t id = nextAttackId++;
	if (nextAttackId == 2147483646)
		nextAttackId = 1;
	return id;
}

DamageInfo damageInfoGenerate(const AttackStats* a, struct SceneObject* owner)
{
	DamageInfo d;
	memset(&d, 0, sizeof(d));
	d.valid = true;
	d.owner = owner;
	d.attackId = newAttackId();
	d.faceInstigatorOnHit = true;
	// DamageInfoEx.Setup
	d.attack = a;
	d.damage = a->damage;
	if (a->damagePlayer > 0) {
		d.hasDamagePlayer = true;
		d.damagePlayer = a->damagePlayer;
	}
	if (a->damageMutationFallback > 0) {
		d.hasDamageMutationFallback = true;
		d.damageMutationFallback = a->damageMutationFallback;
	}
	d.canInitiateGrab = a->cls == ATTACK_CLASS_ENEMY && a->canInitiateGrab;
	d.damageProperties = a->damageProperties;
	d.hurtDuration = a->hurtDuration;
	d.freezeDuration = a->freezeDuration;
	d.pushbackImpulse = a->pushbackImpulse;
	if (a->multiHitInfinite)
		d.attackId = ATTACK_ID_MULTIHIT;
	d.multiHitCount = a->multiHitCount;
	d.multiHitDelay = a->multiHitDelay;
	d.multiHitBossOnly = a->multiHitBossOnly;
	d.depth = a->depth;
	d.damageType = a->damageType;
	if (d.damageType == DAMAGE_DIZZY) {
		d.damageProperties |= DAMAGE_FLAG_ALWAYS_HURT;
		d.dizzyDuration = a->cls == ATTACK_CLASS_ENEMY ? a->dizzyDuration : gSettings.defaultDizzyDuration;
	} else if (d.damageType == DAMAGE_FREEZE || d.damageType == DAMAGE_PARADOX_CRYSTAL_FREEZE) {
		d.damageProperties |= DAMAGE_FLAG_NO_IMMEDIATE_DAMAGE;
	} else if (d.damageType == DAMAGE_SLIP || d.damageType == DAMAGE_POKE_TRIGGER) {
		d.damageProperties |= DAMAGE_FLAG_CUSTOM_HURT;
	}
	d.isShieldBreaker = a->isShieldBreaker;
	d.isKnockdown = a->isKnockdown;
	d.isKnockdownThrown = a->isKnockdownThrown;
	d.knockdownHorizontalImpulse = a->knockdownHorizontalImpulse;
	d.knockdownVerticalImpulse = a->knockdownVerticalImpulse;
	d.knockdownGroundBounceFactor = a->knockdownGroundBounceFactor;
	d.knockdownGroundHorizontalBounceOverride = a->knockdownGroundHorizontalBounceOverride;
	d.knockdownGroundVerticalBounceOverride = a->knockdownGroundVerticalBounceOverride;
	d.knockdownVerticalRepositionHeight = a->knockdownVerticalRepositionHeight;
	d.canBeBlocked = a->canBeBlocked;
	return d;
}

void damageInfoReset(DamageInfo* d) { d->hasHit = false; }

void damageInfoRefresh(DamageInfo* d, bool forceNewAttackId)
{
	damageInfoReset(d);
	if (d->attackId != ATTACK_ID_MULTIHIT || forceNewAttackId)
		d->attackId = newAttackId();
}

Rect rectUnion(Rect a, Rect b)
{
	int x = a.x < b.x ? a.x : b.x, y = a.y < b.y ? a.y : b.y;
	int r = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w, bt = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
	return (Rect){ x, y, r - x, bt - y };
}

Rect rectIntersect(Rect a, Rect b)
{
	if (!rectIntersects(a, b))
		return (Rect){ 0, 0, 0, 0 };
	int r = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
	int l = a.x > b.x ? a.x : b.x;
	int t = a.y > b.y ? a.y : b.y;
	int bt = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
	return (Rect){ l, t, r - l, bt - t };
}

// ParisMath.Angle (Vector2): 0..2pi.
static float angleOf(float x, float y)
{
	float a = (float)atan2((double)y, (double)x);
	if (fabsf(a - 6.28318548f) < 1.401298e-45f)
		a = 0;
	if (a < 0)
		a = 6.28318548f + a;
	return a;
}

// Vector2.Normalize (XNA): divides by the length computed in double.
static void normalize2(float* x, float* y)
{
	float inv = 1.0f / (float)sqrt((double)(*x * *x + *y * *y));
	*x *= inv;
	*y *= inv;
}

float parisAngleBetween(float ax, float ay, float bx, float by)
{
	if ((ax == 0 && ay == 0) || (bx == 0 && by == 0))
		return 0;
	normalize2(&ax, &ay);
	normalize2(&bx, &by);
	float n = angleOf(bx, by) - angleOf(ax, ay);
	if (n > 3.14159274f)
		n -= 6.28318548f;
	else if (n < -3.14159274f)
		n += 6.28318548f;
	return n;
}

// ---- EllipseCollisionManager ----

static double innerCoef[11], outerCoef[11];
static bool ellipseReady;

static void ellipseInit(void)
{
	for (int i = 0; i <= 10; i++) {
		int n = 4 << i;
		innerCoef[i] = 0.5 / cos(4.0 * acos(0.0) / (double)n);
		outerCoef[i] = 0.5 / (cos(2.0 * acos(0.0) / (double)n) * cos(2.0 * acos(0.0) / (double)n));
	}
	ellipseReady = true;
}

static bool ellipseIterate(double x, double y, double c0x, double c0y, double c2x, double c2y, double rr)
{
	for (int i = 1; i <= 10; i++) {
		double n = (c0x + c2x) * innerCoef[i], n2 = (c0y + c2y) * innerCoef[i];
		double n3 = x - n, n4 = y - n2;
		if (n3 * n3 + n4 * n4 <= rr)
			return true;
		double n5 = c2x - n, n6 = c2y - n2;
		if (n3 * n5 + n4 * n6 >= 0.0 && n3 * n5 + n4 * n6 <= n5 * n5 + n6 * n6 &&
		    (n4 * n5 - n3 * n6 >= 0.0 || rr * (n5 * n5 + n6 * n6) >= (n4 * n5 - n3 * n6) * (n4 * n5 - n3 * n6)))
			return true;
		double n7 = c0x - n, n8 = c0y - n2;
		if (n3 * n7 + n4 * n8 >= 0.0 && n3 * n7 + n4 * n8 <= n7 * n7 + n8 * n8 &&
		    (n4 * n7 - n3 * n8 <= 0.0 || rr * (n7 * n7 + n8 * n8) >= (n4 * n7 - n3 * n8) * (n4 * n7 - n3 * n8)))
			return true;
		double n9 = (c0x + n) * outerCoef[i], n10 = (c0y + n2) * outerCoef[i];
		if ((n9 - x) * (n9 - x) + (n10 - y) * (n10 - y) < rr) {
			c2x = n;
			c2y = n2;
			continue;
		}
		double n11 = n - n9 + n, n12 = n2 - n10 + n2;
		if ((n11 - x) * (n11 - x) + (n12 - y) * (n12 - y) < rr) {
			c0x = n;
			c0y = n2;
			continue;
		}
		double n13 = n9 - n, n14 = n10 - n2;
		if (n4 * n13 - n3 * n14 <= 0.0 || rr * (n13 * n13 + n14 * n14) > (n4 * n13 - n3 * n14) * (n4 * n13 - n3 * n14)) {
			if (n3 * n13 + n4 * n14 > 0.0) {
				if (fabs(n3 * n13 + n4 * n14) <= n13 * n13 + n14 * n14 || (x - n9) * (c0x - n9) + (y - n10) * (c0y - n10) >= 0.0) {
					c2x = n;
					c2y = n2;
					continue;
				}
			} else if (0.0 - (n3 * n13 + n4 * n14) <= n13 * n13 + n14 * n14 ||
			           (x - n11) * (c2x - n11) + (y - n12) * (c2y - n12) >= 0.0) {
				c0x = n;
				c0y = n2;
				continue;
			}
		}
		return false;
	}
	return false;
}

bool ellipseCollide(double x0, double y0, double w0, double h0, double x1, double y1, double w1, double h1)
{
	if (!ellipseReady)
		ellipseInit();
	double n = fabs(x1 - x0) * h1, n2 = fabs(y1 - y0) * w1;
	w0 *= h1;
	h0 *= w1;
	double n3 = w1 * h1;
	if (n * n + (h0 - n2) * (h0 - n2) <= n3 * n3 || (w0 - n) * (w0 - n) + n2 * n2 <= n3 * n3 || n * h0 + n2 * w0 <= w0 * h0 ||
	    ((n * h0 + n2 * w0 - w0 * h0) * (n * h0 + n2 * w0 - w0 * h0) <= n3 * n3 * (w0 * w0 + h0 * h0) &&
	     n * w0 - n2 * h0 >= (0.0 - h0) * h0 && n * w0 - n2 * h0 <= w0 * w0))
		return true;
	if ((n - w0) * (n - w0) + (n2 - h0) * (n2 - h0) <= n3 * n3 || (n <= w0 && n2 - n3 <= h0) || (n2 <= h0 && n - n3 <= w0))
		return ellipseIterate(n, n2, w0, 0.0, 0.0, h0, n3 * n3);
	return false;
}
