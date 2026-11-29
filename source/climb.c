/* Climbing. Two kinds, both with A:
 *  - scalable walls (layout UPDNBOX_ boxes, romfs:/stage/area00_climb.bin): grab on, then a stroke per press (the Wii
 *    swings the left and right controller in turn), pull over at the top; on the top edge A climbs back down;
 *  - Aidan-height ledges anywhere (a ground step between LEDGE_MIN and LEDGE_MAX ahead of him): A climbs up onto it,
 *    or, standing on one, drops down off it.
 * Motions, Character/chr_mot_12.bin set 0 (clip = motion id + 1). FUN_8004e66c: player states 28-30 play motions
 * 0xb-0xd (clips 12-14: grab, strokes), state 25 plays 0xe (clip 15: pull over the vine top; it starts from the
 * stroke pose and its root stays level, so the code lifts him). Clip 3 (root rises 10, forward 8.5) is the
 * Aidan-height ledge climb; clip 6 drops down from a ledge.
 * shortcut: rise per stroke, the ledge heights, the 3DS one-press-per-stroke control and the reach distances are by eye;
 * the Wii climb state code (which sets those states) is not traced yet. */
#include "common.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BOX     8
#define REACH       14.0f /* wall: how close the prompt appears */
#define BACK_OFF    5.0f  /* wall: hanging distance from the wall line */
#define TOP_IN      10.0f /* how far onto the top Aidan stands after climbing */
#define WALL_DROP   10.0f /* ground drop that marks the wall inside a box */
#define STROKE_DY   6.0f  /* height gained per stroke */
#define HANG_REACH  18.0f /* hands above the feet while hanging: pull over once they clear the top */
#define CLIMB_SPEED 1.8f  /* user: quicker; a press during a stroke queues the next */
#define LEDGE_MIN   5.0f  /* up: = STEP_UP in main.c */
#define DROP_MIN    6.0f  /* down: = STEP_DOWN in main.c */
#define LEDGE_MAX   24.0f /* about Aidan's height */
#define LEDGE_PROBE 8.0f  /* how far ahead the ledge is looked for */

typedef struct { float min[3], max[3]; int axis; float wall, low_dir, top, bottom; } Box; /* low_dir: +1/-1 along axis */
static Box box[MAX_BOX];
static int nbox;
static Anim *a_grab, *a_stroke[2], *a_top, *a_drop, *a_ledge;
static float ledge_dy, ledge_dz; /* root travel of the pull-up (clip 3), posed model space */
enum { ST_NONE, ST_GRAB, ST_WALL, ST_STROKE, ST_TOP, ST_DROP, ST_LEDGE };
static struct {
	int st, b, side;
	float t, x, y, z, yaw, y0, y1, x1, z1; /* y0 -> y1 height and (x1, z1) end point of the current move */
	bool queued;
} c;

static float gy(float x, float z, float from) { float y = -1e9f; ground_height(x, z, from, &y); return y; }

/* Root (Bip01) travel of a clip from its first to its last frame, in the posed model's space. */
static void root_travel(Skel *s, const Anim *a, float out[3])
{
	float p0[3] = {0}, p1[3] = {0};
	skel_pose(s, a, 0.0f, false);
	skel_bone_pos(s, "Bip01", p0);
	skel_pose(s, a, anim_length(a) * 0.999f, false);
	skel_bone_pos(s, "Bip01", p1);
	for (int i = 0; i < 3; i++) out[i] = p1[i] - p0[i];
}

bool climb_load(Skel *player)
{
	if (!(a_grab = anim_load("romfs:/anim/climb_grab.canm")) || !(a_stroke[0] = anim_load("romfs:/anim/climb_l.canm"))
	    || !(a_stroke[1] = anim_load("romfs:/anim/climb_r.canm")) || !(a_top = anim_load("romfs:/anim/climb_top.canm"))
	    || !(a_drop = anim_load("romfs:/anim/climb_drop.canm")) || !(a_ledge = anim_load("romfs:/anim/ledge_up.canm")))
		return false;
	float d[3];
	root_travel(player, a_ledge, d);
	ledge_dy = d[1]; ledge_dz = d[2];
	size_t n;
	u8 *f = read_file("romfs:/stage/area00_climb.bin", &n);
	if (!f || n < 8 || memcmp(f, "CCLB", 4)) { free(f); return false; }
	u32 cnt;
	memcpy(&cnt, f + 4, 4);
	for (u32 i = 0; i < cnt && nbox < MAX_BOX && 8 + (i + 1) * 24 <= n; i++) {
		Box *b = &box[nbox];
		memcpy(b->min, f + 8 + i * 24, 24);
		b->axis = (b->max[0] - b->min[0]) < (b->max[2] - b->min[2]) ? 0 : 2; /* climb across the box's thin side */
		int o = 2 - b->axis;
		float mid = (b->min[o] + b->max[o]) / 2, from = b->max[1] + 50.0f, prev = 0;
		for (float t = b->min[b->axis]; t <= b->max[b->axis]; t += 1.0f) { /* the wall: where the ground drops */
			float y = gy(b->axis == 0 ? t : mid, b->axis == 2 ? t : mid, from);
			if (t > b->min[b->axis] && fabsf(y - prev) > WALL_DROP) {
				b->wall = t; b->low_dir = y < prev ? 1.0f : -1.0f;
				b->top = y < prev ? prev : y; b->bottom = y < prev ? y : prev;
				nbox++;
				break;
			}
			prev = y;
		}
	}
	free(f);
	return true;
}

static int find_box(float px, float py, float pz, bool want_bottom)
{
	for (int i = 0; i < nbox; i++) {
		const Box *b = &box[i];
		int o = 2 - b->axis;
		float p[3] = { px, py, pz };
		if (p[o] < b->min[o] || p[o] > b->max[o]) continue;
		float side = (p[b->axis] - b->wall) * b->low_dir; /* > 0 on the low side */
		bool bottom = py < (b->top + b->bottom) / 2;
		if (want_bottom && bottom && side > 0 && side < REACH) return i;
		if (!want_bottom && !bottom && side < 0 && side > -REACH) return i;
	}
	return -1;
}

/* Ledge ahead (in the facing direction): >0 = climb up to that height, <0 = drop down to it, 0 = none */
static float ledge_ahead(float px, float py, float pz, float yaw, float *tx, float *tz)
{
	*tx = px + sinf(yaw) * LEDGE_PROBE;
	*tz = pz + cosf(yaw) * LEDGE_PROBE;
	float up = gy(*tx, *tz, py + LEDGE_MAX + 2.0f) - py, down = gy(*tx, *tz, py + 2.0f) - py;
	if (up > LEDGE_MIN && up <= LEDGE_MAX) return up;
	if (down < -DROP_MIN && down >= -LEDGE_MAX) return down;
	return 0.0f;
}

int climb_action(float px, float py, float pz, float yaw)
{
	if (c.st != ST_NONE) return (c.st == ST_WALL || c.st == ST_STROKE) ? CLIMB_UP : CLIMB_NONE;
	if (find_box(px, py, pz, true) >= 0) return CLIMB_UP;
	if (find_box(px, py, pz, false) >= 0) return CLIMB_DOWN;
	float tx, tz, h = ledge_ahead(px, py, pz, yaw, &tx, &tz);
	return h > 0 ? CLIMB_UP : h < 0 ? CLIMB_DOWN : CLIMB_NONE;
}

bool climb_active(void) { return c.st != ST_NONE; }

static void face(const Box *b, float dir) /* dir: +1 = towards +axis */
{
	c.yaw = b->axis == 0 ? (dir > 0 ? (float)M_PI / 2 : -(float)M_PI / 2) : (dir > 0 ? 0.0f : (float)M_PI);
}

static void begin(int st, float y1, float x1, float z1)
{
	c.st = st; c.t = 0; c.y0 = c.y; c.y1 = y1; c.x1 = x1; c.z1 = z1;
}

/* A pressed. Returns the climb sound to play: 1 grab / stroke, 2 pull over, 3 drop, 0 none. */
int climb_press(float px, float py, float pz, float yaw)
{
	if (c.st == ST_STROKE || c.st == ST_GRAB) { c.queued = true; return 0; } /* next stroke right after this one */
	if (c.st == ST_WALL) {
		const Box *b = &box[c.b];
		/* the top where Aidan is, not the box's middle line: the cliff edge isn't level along the box */
		float in = (ledge_dz > TOP_IN ? ledge_dz : TOP_IN) + BACK_OFF;
		float tx = c.x - (b->axis == 0 ? b->low_dir * in : 0), tz = c.z - (b->axis == 2 ? b->low_dir * in : 0);
		float top = gy(tx, tz, b->max[1] + 50.0f);
		if (top < b->bottom) top = b->top;
		if (c.y + STROKE_DY + HANG_REACH >= top) { /* hands at the edge: pull up over it (clip 3's own lift) */
			begin(ST_TOP, top, tx, tz); /* clip 15 keeps its root level: the code lifts him (see climb_update) */
			return 2;
		}
		c.side ^= 1;
		begin(ST_STROKE, c.y + STROKE_DY, c.x, c.z);
		return 1;
	}
	if (c.st != ST_NONE) return 0;
	c.x = px; c.y = py; c.z = pz; c.yaw = yaw;
	int i = find_box(px, py, pz, true);
	if (i >= 0) { /* grab on at the foot of the wall, facing it */
		const Box *b = &box[i];
		c.b = i;
		float along = b->wall + b->low_dir * BACK_OFF;
		if (b->axis == 0) c.x = along; else c.z = along;
		c.y = b->bottom;
		face(b, -b->low_dir);
		begin(ST_GRAB, c.y, c.x, c.z);
		return 1;
	}
	if ((i = find_box(px, py, pz, false)) >= 0) { /* climb down the wall: drop over the edge */
		const Box *b = &box[i];
		float along = b->wall + b->low_dir * BACK_OFF * 2;
		face(b, b->low_dir);
		begin(ST_DROP, b->bottom, b->axis == 0 ? along : px, b->axis == 2 ? along : pz);
		return 3;
	}
	float tx, tz, h = ledge_ahead(px, py, pz, yaw, &tx, &tz);
	if (h > 0) { begin(ST_LEDGE, py + h - ledge_dy, tx, tz); return 1; } /* the motion lifts ledge_dy; the rest is eased in */
	if (h < 0) { begin(ST_DROP, py + h, tx, tz); return 3; }
	return 0;
}

/* One frame. Writes Aidan's position / facing and the motion to pose. Returns false when not climbing. */
bool climb_update(float *x, float *y, float *z, float *yaw, const Anim **anim, float *t)
{
	if (c.st == ST_NONE) return false;
	const Anim *a = c.st == ST_GRAB ? a_grab : c.st == ST_STROKE ? a_stroke[c.side] : c.st == ST_TOP ? a_top
	              : c.st == ST_DROP ? a_drop : c.st == ST_LEDGE ? a_ledge : a_stroke[c.side];
	if (c.st == ST_WALL) { *anim = a; *t = anim_length(a) * 0.999f; } /* hang in the last stroke's end pose */
	else {
		c.t += CLIMB_SPEED / 30.0f;
		float len = anim_length(a), k = c.t / len < 1.0f ? c.t / len : 1.0f;
		*anim = a; *t = c.t < len ? c.t : len * 0.999f;
		/* move along with the motion: height first half for drops (over the edge), whole clip otherwise */
		float kh = c.st == ST_DROP ? (k < 0.5f ? 0.0f : (k - 0.5f) * 2.0f) : c.st == ST_TOP ? (k < 0.6f ? k / 0.6f : 1.0f) : k;
		float py = c.y0 + (c.y1 - c.y0) * kh;
		/* the ledge climb (clip 3) carries him forward in its root; the vine pull-over (15) doesn't, so slide him over the edge */
		float slide = c.st == ST_DROP ? k : c.st == ST_TOP ? (k < 0.4f ? 0.0f : (k - 0.4f) / 0.6f) : c.st == ST_LEDGE && c.t >= len ? 1.0f : 0.0f;
		float px = c.x + (c.x1 - c.x) * slide;
		float pz = c.z + (c.z1 - c.z) * slide;
		if (c.t >= len) {
			c.x = px; c.y = py; c.z = pz;
			if (c.st == ST_GRAB || c.st == ST_STROKE) {
				c.st = ST_WALL;
				if (c.queued) { c.queued = false; climb_press(c.x, c.y, c.z, c.yaw); }
			} else {
				if (c.st == ST_LEDGE) c.y += ledge_dy; /* the clip ended standing ledge_dy higher */
				c.st = ST_NONE;
				ground_height(c.x, c.z, c.y + LEDGE_MAX, &c.y); /* land on the surface even if it rises past the edge */
				px = c.x; py = c.y; pz = c.z; /* hand back the landed spot, not this frame's mid-motion height */
			}
		}
		*x = px; *y = py; *z = pz; *yaw = c.yaw;
		return true;
	}
	*x = c.x; *y = c.y; *z = c.z; *yaw = c.yaw;
	return true;
}
