// Small value types shared by the game logic and the data formats (XNA Rectangle, Paris Range/Impulse).
#pragma once
#include <stdbool.h>

typedef struct {
	float speed, deceleration;
} Impulse;

static inline bool impulseIsEmpty(Impulse i) { return i.speed == 0 && i.deceleration == 0; }

typedef struct {
	float min, max;
} Range;

// Paris AnglePair: a direction around the vertical axis and a tilt from the ground plane (degrees in data,
// radians at runtime).
typedef struct {
	float direction, tilt;
} AnglePair;

static inline bool rangeIntersects(Range a, Range b) { return b.min < a.max && a.min < b.max; }
static inline bool rangeIsWithin(Range r, float v) { return v >= r.min && v <= r.max; }
static inline Range rangeOffset(Range r, float o) { return (Range){ r.min + o, r.max + o }; }

typedef struct {
	int x, y, w, h;
} Rect;

static inline bool rectIsEmpty(Rect r) { return r.w == 0 && r.h == 0 && r.x == 0 && r.y == 0; }
static inline bool rectIntersects(Rect a, Rect b)
{
	return b.x < a.x + a.w && a.x < b.x + b.w && b.y < a.y + a.h && a.y < b.y + b.h;
}
static inline bool rectContainsPoint(Rect r, float x, float y)
{
	return (float)r.x <= x && x < (float)(r.x + r.w) && (float)r.y <= y && y < (float)(r.y + r.h);
}
static inline bool rectContainsRect(Rect a, Rect b)
{
	return a.x <= b.x && b.x + b.w <= a.x + a.w && a.y <= b.y && b.y + b.h <= a.y + a.h;
}
Rect rectUnion(Rect a, Rect b);
Rect rectIntersect(Rect a, Rect b);
static inline Rect rectOffset(Rect r, int dx, int dy) { return (Rect){ r.x + dx, r.y + dy, r.w, r.h }; }
static inline Rect rectInflate(Rect r, int dx, int dy) { return (Rect){ r.x - dx, r.y - dy, r.w + dx * 2, r.h + dy * 2 }; }

