/* Climbing. Two kinds, both with A:
 *  - scalable walls (layout UPDNBOX_ boxes, romfs:/stage/area00_climb.bin): grab on, then a stroke per press (the Wii
 *    swings the left and right controller in turn), pull over at the top; on the top edge A climbs back down;
 *  - Aidan-height ledges anywhere (a ground step between LEDGE_MIN and LEDGE_MAX ahead of him): A climbs up onto it,
 *    or, standing on one, drops down off it.
 * Motions, Character/chr_mot_12.bin set 0 (clip = motion id + 1). FUN_8004e66c: player states 28-30 play motions
 * 0xb-0xd (clips 12-14: grab, strokes), state 25 plays 0xe (clip 15: pull over the vine top; it starts from the
 * stroke pose; its 'trans' node lifts him 20 and carries him 8 in). Clip 3 (root rises 10, forward 8.5) is the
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
#define CLIMB_SPEED 1.8f  /* user: quicker; a press during a stroke queues the next */
#define LEDGE_MIN   5.0f  /* up: = STEP_UP in main.c */
#define DROP_MIN    6.0f  /* down: = STEP_DOWN in main.c */
#define LEDGE_MAX   24.0f /* about Aidan's height */
#define LEDGE_PROBE 8.0f  /* how far ahead the ledge is looked for */
#define LAND_PAST   3.0f  /* shortcut: ledge climbs / drops land at least this far past the probed edge (by eye):
                           * short of it Aidan slid back down (far climbs) or stood inside the slope (drops) (user) */

typedef struct { float min[3], max[3]; int axis; float wall, low_dir, top, bottom; } Box; /* low_dir: +1/-1 along axis */
static Box box[MAX_BOX];
static int nbox;
/* A motion and its root travel. The model's 'trans' node (clip 3: Bip01 itself) carries the move, so the pose already
 * shows it: Aidan's position stays put during a clip and takes its travel when it ends. The clips come in two
 * heights, about 10 and 20 (trans keys): up 3 / 5, down 4 / 6; the wall pull-over 15 lifts 20 and carries 8 in. */
typedef struct { Anim *a; float d[3]; } Clip;
static Clip k_grab, k_stroke[2], k_top, k_up[2], k_down[2];
enum { ST_NONE, ST_GRAB, ST_WALL, ST_STROKE, ST_TOP, ST_DROP, ST_LEDGE };
static struct {
	int st, b, side;
	float t, x, y, z, yaw, r; /* r: height the clip's travel misses, eased in over the clip */
	float f;                  /* forward distance the clip's travel misses to land past the edge, eased in too */
	const Clip *m;
	bool queued;
} c;

/* Pushable logs (romfs:/stage/area00_noclimb.bin): the cliff under a log is reached by pushing it down, so no
 * climbing near one. shortcut: the 20-unit margin around the log is by eye. */
#define NOCLIMB_PAD 20.0f
static float nocl[4][6];
static int nnocl;
static bool no_climb(float x, float y, float z)
{
	if (log_is_down()) return false; /* pushed down: the way up is open */
	for (int i = 0; i < nnocl; i++)
		if (x > nocl[i][0] - NOCLIMB_PAD && x < nocl[i][3] + NOCLIMB_PAD && z > nocl[i][2] - NOCLIMB_PAD
		    && z < nocl[i][5] + NOCLIMB_PAD && y < nocl[i][4] + 10.0f) return true;
	return false;
}

static float gy(float x, float z, float from) { float y = -1e9f; ground_height(x, z, from, &y); return y; }

/* Root (Bip01, under 'trans') travel of a clip from its first to its last frame, in the posed model's space. */
static void root_travel(Skel *s, const Anim *a, float out[3])
{
	float p0[3] = {0}, p1[3] = {0};
	skel_pose(s, a, 0.0f, false);
	skel_bone_pos(s, "Bip01", p0);
	skel_pose(s, a, anim_length(a) * 0.999f, false);
	skel_bone_pos(s, "Bip01", p1);
	for (int i = 0; i < 3; i++) out[i] = p1[i] - p0[i];
}

static bool clip_load(Clip *k, Skel *player, const char *path)
{
	if (!(k->a = anim_load(path))) return false;
	root_travel(player, k->a, k->d);
	return true;
}

bool climb_load(Skel *player)
{
	if (!clip_load(&k_grab, player, "romfs:/anim/climb_grab.canm") || !clip_load(&k_stroke[0], player, "romfs:/anim/climb_l.canm")
	    || !clip_load(&k_stroke[1], player, "romfs:/anim/climb_r.canm") || !clip_load(&k_top, player, "romfs:/anim/climb_top.canm")
	    || !clip_load(&k_up[0], player, "romfs:/anim/ledge_up.canm") || !clip_load(&k_up[1], player, "romfs:/anim/ledge_up_high.canm")
	    || !clip_load(&k_down[0], player, "romfs:/anim/ledge_down.canm") || !clip_load(&k_down[1], player, "romfs:/anim/climb_drop.canm"))
		return false;
	return true;
}

/* The current area's scalable walls; needs its ground loaded */
void climb_boxes_load(void)
{
	nbox = nnocl = 0;
	size_t n;
	u8 *nf = read_file(area_file("_noclimb.bin"), &n); /* only Aidan's Island has one */
	if (nf && n >= 8 && !memcmp(nf, "CNCL", 4)) {
		u32 k; memcpy(&k, nf + 4, 4);
		for (u32 i = 0; i < k && nnocl < 4 && 8 + (i + 1) * 24 <= n; i++) memcpy(nocl[nnocl++], nf + 8 + i * 24, 24);
	}
	free(nf);
	u8 *f = read_file(area_file("_climb.bin"), &n);
	if (!f || n < 8 || memcmp(f, "CCLB", 4)) { free(f); return; }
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
static float ledge_ahead(float px, float py, float pz, float yaw, float *dist)
{
	/* a few distances ahead, nearest first, so the prompt still shows right up against (or over) the edge (user: it
	 * went missing very close in, so the first probe is a quarter step out) */
	static const float probe[4] = { LEDGE_PROBE * 0.25f, LEDGE_PROBE * 0.5f, LEDGE_PROBE, LEDGE_PROBE * 1.5f };
	for (int k = 0; k < 12; k++) { /* 4 distances x straight / 20 degrees either side, so an angled approach still finds it */
		float d = probe[k / 3], a = yaw + (k % 3 == 1 ? 0.35f : k % 3 == 2 ? -0.35f : 0.0f);
		float tx = px + sinf(a) * d, tz = pz + cosf(a) * d;
		float up = gy(tx, tz, py + LEDGE_MAX + 2.0f) - py, down = gy(tx, tz, py + 2.0f) - py;
		*dist = d;
		if (up > LEDGE_MIN && up <= LEDGE_MAX) return up;
		if (down < -DROP_MIN && down >= -LEDGE_MAX) return down;
	}
	return 0.0f;
}

int climb_action(float px, float py, float pz, float yaw)
{
	if (c.st != ST_NONE) return (c.st == ST_WALL || c.st == ST_STROKE) ? CLIMB_UP : CLIMB_NONE;
	if (no_climb(px, py, pz)) return CLIMB_NONE;
	if (find_box(px, py, pz, true) >= 0) return CLIMB_UP;
	if (find_box(px, py, pz, false) >= 0) return CLIMB_DOWN;
	float d, h = ledge_ahead(px, py, pz, yaw, &d);
	return h > 0 ? CLIMB_UP : h < 0 ? CLIMB_DOWN : CLIMB_NONE;
}

bool climb_active(void) { return c.st != ST_NONE; }
bool climb_dropping(void) { return c.st == ST_DROP; }
/* the wall climb and the high ledges: the camera swings round and stays (main.c). 1 = behind Aidan, -1 = in front
 * (high drops: from behind, the cliff top would block the view as he goes over) */
int climb_cam_lock(void)
{
	if (c.st == ST_DROP) return c.m == &k_down[1]; /* high / wall drops: behind him, looking out over the drop (he turns to face it) */
	return c.st == ST_GRAB || c.st == ST_WALL || c.st == ST_STROKE || c.st == ST_TOP || (c.st == ST_LEDGE && c.m == &k_up[1]);
}

/* How far the pose has carried him from his (still) position so far this clip, so the camera can follow the body. */
void climb_cam_offset(float o[3])
{
	o[0] = o[1] = o[2] = 0.0f;
	if (c.st == ST_NONE || c.st == ST_WALL || !c.m) return;
	float k = c.t / anim_length(c.m->a);
	k = k > 1.0f ? 1.0f : k;
	o[0] = sinf(c.yaw) * c.m->d[2] * k; o[1] = c.m->d[1] * k; o[2] = cosf(c.yaw) * c.m->d[2] * k;
}

static void face(const Box *b, float dir) /* dir: +1 = towards +axis */
{
	c.yaw = b->axis == 0 ? (dir > 0 ? (float)M_PI / 2 : -(float)M_PI / 2) : (dir > 0 ? 0.0f : (float)M_PI);
}

static void begin(int st, const Clip *m, float r) { c.st = st; c.m = m; c.t = 0; c.r = r; c.f = 0; }

/* the up / down clip nearer the height h (shortcut: split halfway between the clips' 10 and 20; the Wii's ledge
 * height test is not traced) */
static const Clip *pick(Clip k[2], float h) { return fabsf(h) <= 15.0f ? &k[0] : &k[1]; }

/* A pressed. Returns the climb sound to play: 1 grab / stroke, 2 pull over, 3 drop, 0 none. */
int climb_press(float px, float py, float pz, float yaw)
{
	if (c.st == ST_STROKE || c.st == ST_GRAB) { c.queued = true; return 0; } /* next stroke right after this one */
	if (c.st == ST_WALL) {
		const Box *b = &box[c.b];
		/* the top where Aidan is, not the box's middle line: the cliff edge isn't level along the box */
		float in = k_top.d[2] > TOP_IN ? k_top.d[2] : TOP_IN;
		float top = gy(c.x + sinf(c.yaw) * in, c.z + cosf(c.yaw) * in, b->max[1] + 50.0f);
		if (top < b->bottom) top = b->top;
		if (c.y + k_stroke[0].d[1] + k_top.d[1] >= top) { /* close enough that the pull-over reaches the top */
			begin(ST_TOP, &k_top, top - c.y - k_top.d[1]);
			return 2;
		}
		c.side ^= 1;
		begin(ST_STROKE, &k_stroke[c.side], 0.0f);
		return 1;
	}
	if (c.st != ST_NONE || no_climb(px, py, pz)) return 0;
	c.x = px; c.y = py; c.z = pz; c.yaw = yaw;
	int i = find_box(px, py, pz, true);
	if (i >= 0) { /* grab on at the foot of the wall, facing it */
		const Box *b = &box[i];
		c.b = i;
		float along = b->wall + b->low_dir * BACK_OFF;
		if (b->axis == 0) c.x = along; else c.z = along;
		c.y = b->bottom;
		c.side = 1; /* the grab ends in clip 13's first pose, so the first stroke is clip 13 */
		face(b, -b->low_dir);
		begin(ST_GRAB, &k_grab, 0.0f);
		return 1;
	}
	if ((i = find_box(px, py, pz, false)) >= 0) { /* down off the wall top: the high drop from just behind the edge */
		const Box *b = &box[i];
		float along = b->wall - b->low_dir * 2.0f;
		if (b->axis == 0) c.x = along; else c.z = along;
		face(b, b->low_dir);
		begin(ST_DROP, &k_down[1], b->bottom - c.y - k_down[1].d[1]);
		return 3;
	}
	float d, h = ledge_ahead(px, py, pz, yaw, &d);
	if (!h) return 0;
	const Clip *m = pick(h > 0 ? k_up : k_down, h);
	begin(h > 0 ? ST_LEDGE : ST_DROP, m, h - m->d[1]);
	c.f = d + LAND_PAST - m->d[2] > 0.0f ? d + LAND_PAST - m->d[2] : 0.0f;
	return h > 0 ? 1 : 3;
}

/* One frame. Writes Aidan's position / facing and the motion to pose. Returns false when not climbing. */
bool climb_update(float *x, float *y, float *z, float *yaw, const Anim **anim, float *t)
{
	if (c.st == ST_NONE) return false;
	*yaw = c.yaw;
	if (c.st == ST_WALL) { /* hang: the next stroke's first pose (no root travel yet) */
		*anim = k_stroke[c.side ^ 1].a; *t = 0.0f;
		*x = c.x; *y = c.y; *z = c.z;
		return true;
	}
	c.t += CLIMB_SPEED / 30.0f;
	float len = anim_length(c.m->a);
	if (c.t < len) {
		*anim = c.m->a; *t = c.t;
		float k = c.t / len;
		*x = c.x + sinf(c.yaw) * c.f * k; *y = c.y + c.r * k; *z = c.z + cosf(c.yaw) * c.f * k;
		return true;
	}
	/* clip done: take its travel (forward = facing), then show the next pose rather than the end one again */
	float fx = sinf(c.yaw), fz = cosf(c.yaw);
	c.x += fx * (c.m->d[2] + c.f); c.z += fz * (c.m->d[2] + c.f); c.y += c.m->d[1] + c.r;
	c.f = 0.0f;
	bool up = c.st != ST_DROP;
	if (c.st == ST_GRAB || c.st == ST_STROKE) {
		c.st = ST_WALL;
		if (c.queued) { c.queued = false; climb_press(c.x, c.y, c.z, c.yaw); }
	} else {
		c.st = ST_NONE;
		ground_height(c.x, c.z, c.y + (up ? LEDGE_MAX : DROP_MIN), &c.y); /* stand on the surface it landed on */
	}
	*x = c.x; *y = c.y; *z = c.z;
	if (c.st == ST_NONE) return false;
	*anim = c.st == ST_WALL ? k_stroke[c.side ^ 1].a : c.m->a; *t = 0.0f; /* a queued press may have started the next one */
	return true;
}
