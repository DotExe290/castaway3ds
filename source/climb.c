/* Climbing the stage's scalable walls (layout UPDNBOX_ boxes, romfs:/stage/area00_climb.bin). As in the game's
 * tutorial: press A at the foot of the wall to grab on, then climb a step per press (the Wii swings both controllers);
 * at the top Aidan pulls himself over. Standing on the top edge, A drops him back down.
 * Motions: Aidan's own clips from Character/chr_mot_12.bin (climb_step / climb_over / climb_drop).
 * shortcut: clips picked by their root motion, the 3DS one-press-per-step control, the wall position (where the ground
 * drops across the box) and the reach distances are not traced from the Wii climb code; upgrade from the player state
 * machine's motion ids once found. */
#include "common.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BOX    8
#define REACH      14.0f  /* how close to the wall the prompt appears */
#define BACK_OFF   5.0f   /* hanging distance from the wall line */
#define TOP_IN     10.0f  /* how far onto the top Aidan stands after pulling over */
#define WALL_DROP  10.0f  /* ground drop that marks the wall inside a box */
#define CLIMB_SPEED 1.8f  /* user: quicker steps; a press during a step queues the next */

typedef struct { float min[3], max[3]; int axis; float wall, low_dir, top, bottom; } Box; /* low_dir: +1/-1 along axis */
static Box box[MAX_BOX];
static int nbox;
static Anim *a_step, *a_over, *a_drop;
static float step_dy, over_dy, over_fwd; /* root travel of the clips (model space, includes the model's scale) */
enum { ST_NONE, ST_WALL, ST_STEP, ST_OVER, ST_DROP };
static struct { int st, b; float t, x, y, z, yaw, y0; bool queued; } c;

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
	if (!(a_step = anim_load("romfs:/anim/climb_step.canm")) || !(a_over = anim_load("romfs:/anim/climb_over.canm"))
	    || !(a_drop = anim_load("romfs:/anim/climb_drop.canm"))) return false;
	float d[3];
	root_travel(player, a_step, d); step_dy = d[1];
	root_travel(player, a_over, d); over_dy = d[1]; over_fwd = d[2];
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
		float mid = (b->min[o] + b->max[o]) / 2, from = b->max[1] + 50.0f;
		/* walk across the box from one end; the wall is where the ground drops by WALL_DROP */
		float prev = 0, lo = b->min[b->axis], hi = b->max[b->axis];
		bool found = false;
		for (float t = lo; t <= hi; t += 1.0f) {
			float x = b->axis == 0 ? t : mid, z = b->axis == 2 ? t : mid, y = gy(x, z, from);
			if (t > lo && fabsf(y - prev) > WALL_DROP) {
				b->wall = t;
				b->low_dir = y < prev ? 1.0f : -1.0f;
				b->top = y < prev ? prev : y;
				b->bottom = y < prev ? y : prev;
				found = true;
				break;
			}
			prev = y;
		}
		if (found) nbox++;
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

int climb_action(float px, float py, float pz)
{
	if (c.st != ST_NONE) return c.st == ST_WALL ? CLIMB_UP : CLIMB_NONE;
	if (find_box(px, py, pz, true) >= 0) return CLIMB_UP;
	if (find_box(px, py, pz, false) >= 0) return CLIMB_DOWN;
	return CLIMB_NONE;
}

#ifdef DEBUG_CLIMB
#include <stdio.h>
void climb_debug(char *out, int n)
{
	snprintf(out, n, "nbox=%d axis=%d wall=%.1f low=%.0f top=%.1f bot=%.1f step=%.1f over=%.1f st=%d", nbox,
	         nbox ? box[0].axis : -1, nbox ? box[0].wall : 0, nbox ? box[0].low_dir : 0, nbox ? box[0].top : 0,
	         nbox ? box[0].bottom : 0, step_dy, over_dy, c.st);
}
#endif
bool climb_active(void) { return c.st != ST_NONE; }

static void place(const Box *b, float along, float y, float other)
{
	c.x = b->axis == 0 ? along : other;
	c.z = b->axis == 2 ? along : other;
	c.y = y;
	/* face the wall (towards the high side) when climbing up, away from it when dropping */
	float dir = -b->low_dir;
	c.yaw = b->axis == 0 ? (dir > 0 ? (float)M_PI / 2 : -(float)M_PI / 2) : (dir > 0 ? 0.0f : (float)M_PI);
}

/* A pressed. Returns the climb sound to play: 1 grab / step, 2 pull over, 3 drop, 0 none. */
int climb_press(float px, float py, float pz)
{
	if (c.st == ST_STEP) { c.queued = true; return 0; } /* next step starts as soon as this one ends */
	if (c.st == ST_WALL) {
		const Box *b = &box[c.b];
		c.t = 0;
		c.st = c.y + step_dy + over_dy >= b->top ? ST_OVER : ST_STEP;
		if (c.st == ST_OVER) c.y = b->top - over_dy; /* the pull-over ends level with the top edge */
		return c.st == ST_OVER ? 2 : 1;
	}
	if (c.st != ST_NONE) return 0;
	int i = find_box(px, py, pz, true);
	if (i >= 0) { /* grab on: hang at the foot of the wall, facing it */
		const Box *b = &box[i];
		c.b = i; c.st = ST_WALL; c.t = 0;
		place(b, b->wall + b->low_dir * BACK_OFF, b->bottom, b->axis == 0 ? pz : px);
		return 1;
	}
	if ((i = find_box(px, py, pz, false)) >= 0) { /* drop down the wall */
		const Box *b = &box[i];
		c.b = i; c.st = ST_DROP; c.t = 0; c.y0 = py;
		place(b, b->wall - b->low_dir * 2.0f, py, b->axis == 0 ? pz : px);
		c.yaw += (float)M_PI; /* back to the drop, as when lowering over an edge */
		return 3;
	}
	return 0;
}

/* One frame. Writes Aidan's position / facing and the motion to pose. Returns false when not climbing. */
bool climb_update(float *x, float *y, float *z, float *yaw, const Anim **anim, float *t)
{
	if (c.st == ST_NONE) return false;
	const Box *b = &box[c.b];
	float dt = 1.0f / 30.0f;
	if (c.st == ST_WALL) { *anim = a_step; *t = 0.0f; }
	else if (c.st == ST_STEP) {
		c.t += dt * CLIMB_SPEED;
		*anim = a_step; *t = c.t;
		if (c.t >= anim_length(a_step)) {
			c.y += step_dy; c.st = ST_WALL; *t = 0.0f;
			if (c.queued) { c.queued = false; climb_press(c.x, c.y, c.z); }
		}
	} else if (c.st == ST_OVER) {
		c.t += dt * CLIMB_SPEED;
		*anim = a_over; *t = c.t;
		if (c.t >= anim_length(a_over)) { /* stand on the top */
			c.st = ST_NONE;
			place(b, b->wall - b->low_dir * TOP_IN, b->top, b->axis == 0 ? c.z : c.x);
			ground_height(c.x, c.z, b->top + 5.0f, &c.y);
		}
	} else if (c.st == ST_DROP) {
		c.t += dt;
		float len = anim_length(a_drop), k = c.t / len;
		*anim = a_drop; *t = c.t;
		c.y = c.y0 + (b->bottom - c.y0) * (k < 0.5f ? 0.0f : (k - 0.5f) * 2.0f); /* lowers in the second half */
		if (c.t >= len) {
			c.st = ST_NONE;
			place(b, b->wall + b->low_dir * BACK_OFF * 2, b->bottom, b->axis == 0 ? c.z : c.x);
			c.yaw += (float)M_PI;
			ground_height(c.x, c.z, b->bottom + 5.0f, &c.y);
		}
	}
	*x = c.x; *y = c.y; *z = c.z; *yaw = c.yaw;
	return true;
}
